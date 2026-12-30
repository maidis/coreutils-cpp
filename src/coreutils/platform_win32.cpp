// platform_win32.cpp — Windows (Win32 API) native system implementations.
#if defined(_WIN32)

#include "coreutils/platform.hpp"
#include "coreutils/io.hpp"

#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#include <lmcons.h>
#include <process.h>
#include <sys/stat.h>
#include <sys/utime.h>

#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <format>
#include <thread>

namespace coreutils::platform {

std::expected<FileStat, std::string> stat_file(const std::filesystem::path& path, bool follow_symlinks) {
    struct _stat64 st{};
    const auto wpath = path.wstring();
    const DWORD attrs = GetFileAttributesW(wpath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        return std::unexpected(std::format("cannot stat '{}': No such file or directory", path.string()));
    }
    const bool is_symlink = (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    if (_wstat64(wpath.c_str(), &st) != 0) {
        return std::unexpected(std::format("cannot stat '{}': {}", path.string(), io::errno_message(errno)));
    }
    FileStat out{};
    out.dev = static_cast<std::uint64_t>(st.st_dev);
    out.ino = static_cast<std::uint64_t>(st.st_ino);
    out.nlink = static_cast<std::uint64_t>(st.st_nlink);
    out.size = static_cast<std::uint64_t>(st.st_size);
    out.blocks = (out.size + 511) / 512;
    out.atime_sec = st.st_atime;
    out.mtime_sec = st.st_mtime;
    out.ctime_sec = st.st_ctime;
    std::uint32_t m = static_cast<std::uint32_t>(st.st_mode & 0777);
    if (!follow_symlinks && is_symlink) m |= kModeLnk;
    else if (attrs & FILE_ATTRIBUTE_DIRECTORY) m |= kModeDir;
    else m |= kModeReg;
    out.mode = m;
    return out;
}

std::expected<void, std::string>
set_permissions(const std::filesystem::path& path, std::uint32_t mode, bool follow_symlinks) {
    (void)follow_symlinks;
    const int pmode = ((mode & 0444U) ? _S_IREAD : 0) | ((mode & 0222U) ? _S_IWRITE : 0);
    if (_wchmod(path.wstring().c_str(), pmode) != 0) {
        return std::unexpected(std::format("changing permissions of '{}': {}", path.string(), io::errno_message(errno)));
    }
    return {};
}

std::expected<void, std::string>
set_file_times(const std::filesystem::path& path,
               std::optional<TimeSpec> atime,
               std::optional<TimeSpec> mtime,
               bool follow_symlinks) {
    (void)follow_symlinks;
    auto st = stat_file(path, true);
    if (!st) return std::unexpected(st.error());
    struct __utimbuf64 tb{};
    tb.actime = atime ? atime->sec : st->atime_sec;
    tb.modtime = mtime ? mtime->sec : st->mtime_sec;
    if (_wutime64(path.wstring().c_str(), &tb) != 0) {
        return std::unexpected(std::format("setting times of '{}': {}", path.string(), io::errno_message(errno)));
    }
    return {};
}

std::uint32_t get_umask() noexcept { return 0022; }

bool is_hidden(const std::filesystem::path& path) noexcept {
    const DWORD attrs = GetFileAttributesW(path.wstring().c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_HIDDEN)) return true;
    auto name = path.filename().string();
    return !name.empty() && name[0] == '.';
}

std::uint32_t current_uid() noexcept  { return 0; }
std::uint32_t current_euid() noexcept { return 0; }
std::uint32_t current_gid() noexcept  { return 0; }
std::uint32_t current_egid() noexcept { return 0; }

std::string current_username() {
    char buf[UNLEN + 1]{};
    DWORD len = UNLEN + 1;
    if (GetUserNameA(buf, &len)) return std::string(buf);
    if (auto env = get_env_var("USERNAME")) return *env;
    return "unknown";
}

std::optional<std::string> current_login_name() { return current_username(); }

std::optional<UserInfo> lookup_user_by_uid(std::uint32_t uid) {
    if (uid == 0) {
        UserInfo u;
        u.uid = 0; u.gid = 0;
        u.name = current_username();
        u.home = get_env_var("USERPROFILE").value_or("");
        u.shell = get_env_var("COMSPEC").value_or("cmd.exe");
        return u;
    }
    return std::nullopt;
}

std::optional<UserInfo> lookup_user_by_name(std::string_view name) {
    if (name == current_username()) return lookup_user_by_uid(0);
    return std::nullopt;
}

std::optional<GroupInfo> lookup_group_by_gid(std::uint32_t gid) {
    if (gid == 0) return GroupInfo{.gid = 0, .name = "Users", .members = {current_username()}};
    return std::nullopt;
}

std::optional<GroupInfo> lookup_group_by_name(std::string_view name) {
    if (name == "Users") return lookup_group_by_gid(0);
    return std::nullopt;
}

std::vector<std::uint32_t> user_groups(std::optional<std::string_view> username) {
    (void)username;
    return {0};
}

std::expected<void, std::string>
change_owner(const std::filesystem::path& path,
             std::optional<std::uint32_t> uid,
             std::optional<std::uint32_t> gid,
             bool follow_symlinks) {
    (void)path; (void)uid; (void)gid; (void)follow_symlinks;
    return std::unexpected("POSIX uid/gid ownership changes are not supported on Windows");
}

bool is_tty(int fd) noexcept {
    if (!_isatty(fd)) return false;
    const HANDLE h = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD mode = 0;
    return GetConsoleMode(h, &mode) != 0;
}

std::optional<std::string> tty_name(int fd) {
    if (is_tty(fd)) return "CON";
    return std::nullopt;
}

int terminal_width(int fallback) noexcept {
    if (auto cols = get_env_var("COLUMNS")) {
        int v = 0;
        auto [ptr, ec] = std::from_chars(cols->data(), cols->data() + cols->size(), v);
        if (ec == std::errc{} && ptr == cols->data() + cols->size() && v > 0) return v;
    }
    CONSOLE_SCREEN_BUFFER_INFO csbi{};
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi)) {
        const int w = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        if (w > 0) return w;
    }
    return fallback;
}

SystemInfo get_system_info() {
    SystemInfo info{};
    info.sysname = "Windows_NT";
    info.os_name = "Windows";
    info.nodename = get_hostname().value_or("localhost");
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    switch (si.wProcessorArchitecture) {
        case PROCESSOR_ARCHITECTURE_AMD64: info.machine = "x86_64"; break;
        case PROCESSOR_ARCHITECTURE_ARM64: info.machine = "arm64"; break;
        case PROCESSOR_ARCHITECTURE_INTEL: info.machine = "i686"; break;
        default: info.machine = "unknown"; break;
    }
    info.release = "10.0";
    info.version = "Windows";
    return info;
}

std::expected<std::string, std::string> get_hostname() {
    char buf[256]{};
    DWORD len = sizeof(buf);
    if (GetComputerNameExA(ComputerNameDnsHostname, buf, &len)) return std::string(buf, len);
    return std::unexpected("failed to determine hostname");
}

std::expected<void, std::string> set_hostname(std::string_view name) {
    if (get_env_var("COREUTILS_TEST_SANDBOX") == "1") {
        return std::unexpected("refused: modifying host system hostname is blocked under COREUTILS_TEST_SANDBOX");
    }
    std::string copy(name);
    if (!SetComputerNameExA(ComputerNamePhysicalDnsHostname, copy.c_str())) {
        return std::unexpected("failed to set hostname (requires Administrator privileges)");
    }
    return {};
}

std::uint32_t get_hostid() {
    DWORD serial = 0;
    GetVolumeInformationA("C:\\", nullptr, 0, &serial, nullptr, nullptr, nullptr, 0);
    return static_cast<std::uint32_t>(serial);
}

std::size_t available_processors(bool all_installed) {
    (void)all_installed;
    const unsigned hc = std::thread::hardware_concurrency();
    return hc > 0 ? static_cast<std::size_t>(hc) : 1;
}

std::expected<UptimeInfo, std::string> get_uptime_info() {
    UptimeInfo out{};
    out.uptime_seconds = static_cast<std::int64_t>(GetTickCount64() / 1000ULL);
    out.logged_in_users = 1;
    out.has_load_avg = false;
    return out;
}

std::vector<LoginSession> get_login_sessions() {
    LoginSession s;
    s.user = current_username();
    s.line = "console";
    s.login_time = std::time(nullptr);
    s.pid = static_cast<std::int64_t>(GetCurrentProcessId());
    s.is_user_process = true;
    return {std::move(s)};
}

std::expected<std::vector<MountInfo>, std::string> get_mounts() {
    std::vector<MountInfo> mounts;
    const DWORD drives = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(drives & (1U << i))) continue;
        std::string root = std::format("{}:\\", static_cast<char>('A' + i));
        ULARGE_INTEGER free_avail{}, total{}, total_free{};
        if (GetDiskFreeSpaceExA(root.c_str(), &free_avail, &total, &total_free)) {
            char fs_name[64]{};
            GetVolumeInformationA(root.c_str(), nullptr, 0, nullptr, nullptr, nullptr, fs_name, sizeof(fs_name));
            MountInfo m;
            m.filesystem = root;
            m.fs_type = fs_name[0] ? fs_name : "unknown";
            m.mount_point = root;
            m.total_bytes = total.QuadPart;
            m.available_bytes = free_avail.QuadPart;
            m.used_bytes = total.QuadPart - total_free.QuadPart;
            mounts.push_back(std::move(m));
        }
    }
    return mounts;
}

std::expected<MountInfo, std::string> get_mount_for_path(const std::filesystem::path& path) {
    if (GetFileAttributesW(path.wstring().c_str()) == INVALID_FILE_ATTRIBUTES) {
        return std::unexpected(std::format("{}: No such file or directory", path.string()));
    }
    std::error_code ec;
    auto abs = std::filesystem::absolute(path, ec);
    auto root = abs.root_path().string();
    if (root.empty()) root = "C:\\";
    ULARGE_INTEGER free_avail{}, total{}, total_free{};
    if (!GetDiskFreeSpaceExA(root.c_str(), &free_avail, &total, &total_free)) {
        return std::unexpected(std::format("cannot read space for '{}'", path.string()));
    }
    MountInfo m;
    m.filesystem = root;
    m.mount_point = root;
    m.total_bytes = total.QuadPart;
    m.available_bytes = free_avail.QuadPart;
    m.used_bytes = total.QuadPart - total_free.QuadPart;
    return m;
}

std::expected<void, std::string> send_signal(std::int64_t pid, int sig) {
    if (get_env_var("COREUTILS_TEST_SANDBOX") == "1" && pid <= 1) {
        return std::unexpected(std::format("refused: signaling PID {} is blocked under COREUTILS_TEST_SANDBOX", pid));
    }
    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid));
    if (!h) {
        return std::unexpected(std::format("sending signal to {} failed: Access denied or no such process", pid));
    }
    if (sig == 0) { CloseHandle(h); return {}; }
    const BOOL ok = TerminateProcess(h, static_cast<UINT>(128 + sig));
    CloseHandle(h);
    if (!ok) return std::unexpected(std::format("failed to terminate process {}", pid));
    return {};
}

std::expected<int, std::string>
exec_command(const std::vector<std::string>& argv,
             const std::optional<std::vector<std::string>>& custom_env) {
    if (argv.empty()) return std::unexpected("missing command");
    std::string cmdline;
    for (std::size_t i = 0; i < argv.size(); ++i) {
        if (i > 0) cmdline.push_back(' ');
        const bool need_quote = argv[i].empty() || argv[i].find_first_of(" \t\"") != std::string::npos;
        if (need_quote) {
            cmdline.push_back('"');
            for (char c : argv[i]) {
                if (c == '"') cmdline += "\\\"";
                else cmdline.push_back(c);
            }
            cmdline.push_back('"');
        } else {
            cmdline += argv[i];
        }
    }
    std::string env_block;
    void* env_ptr = nullptr;
    if (custom_env) {
        for (const auto& entry : *custom_env) { env_block += entry; env_block.push_back('\0'); }
        env_block.push_back('\0');
        env_ptr = env_block.data();
    }
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, cmdline.data(), nullptr, nullptr, TRUE, 0, env_ptr, nullptr, &si, &pi)) {
        const DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            return std::unexpected(std::format("'{}': No such file or directory", argv[0]));
        }
        return std::unexpected(std::format("'{}': Permission denied", argv[0]));
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return static_cast<int>(exit_code);
}

std::expected<SpawnResult, std::string>
run_with_timeout(const std::vector<std::string>& argv,
                 double timeout_seconds,
                 int term_signal,
                 double kill_after_seconds,
                 bool foreground) {
    (void)term_signal; (void)kill_after_seconds; (void)foreground;
    if (argv.empty()) return std::unexpected("missing command");
    std::string cmdline;
    for (std::size_t i = 0; i < argv.size(); ++i) {
        if (i > 0) cmdline.push_back(' ');
        cmdline += '"' + argv[i] + '"';
    }
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, cmdline.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
        return std::unexpected(std::format("failed to run command '{}'", argv[0]));
    }
    const DWORD wait_ms = (timeout_seconds <= 0.0) ? INFINITE : static_cast<DWORD>(timeout_seconds * 1000.0);
    const DWORD wr = WaitForSingleObject(pi.hProcess, wait_ms);
    SpawnResult res{};
    if (wr == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 124);
        res.timed_out = true;
        res.exit_code = 124;
    } else {
        DWORD ec = 0;
        GetExitCodeProcess(pi.hProcess, &ec);
        res.exit_code = static_cast<int>(ec);
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return res;
}

std::vector<std::pair<std::string, std::string>> get_environment() {
    std::vector<std::pair<std::string, std::string>> out;
    LPCH env = GetEnvironmentStringsA();
    if (!env) return out;
    for (const char* p = env; *p != '\0'; p += std::strlen(p) + 1) {
        std::string_view sv(p);
        auto eq = sv.find('=');
        if (eq != std::string_view::npos && eq > 0) {
            out.emplace_back(std::string(sv.substr(0, eq)), std::string(sv.substr(eq + 1)));
        }
    }
    FreeEnvironmentStringsA(env);
    return out;
}

bool set_env_var(std::string_view name, std::string_view value) {
    std::string k(name), v(value);
    return _putenv_s(k.c_str(), v.c_str()) == 0;
}

bool unset_env_var(std::string_view name) {
    std::string k(name);
    return _putenv_s(k.c_str(), "") == 0;
}

std::expected<void, std::string> create_fifo(const std::filesystem::path&, std::uint32_t) {
    return std::unexpected("POSIX named pipes (mkfifo) are not supported on Windows");
}

std::expected<void, std::string>
create_node(const std::filesystem::path&, char, std::uint32_t, std::uint32_t, std::uint32_t) {
    return std::unexpected("POSIX device nodes (mknod) are not supported on Windows");
}

std::expected<void, std::string> change_root(const std::filesystem::path&) {
    if (get_env_var("COREUTILS_TEST_SANDBOX") == "1") {
        return std::unexpected("refused: chroot is blocked under COREUTILS_TEST_SANDBOX");
    }
    return std::unexpected("chroot is not supported on Windows");
}

std::expected<std::string, std::string> get_security_context(const std::filesystem::path&, bool) {
    return std::unexpected("SELinux security contexts are only supported on Linux kernels with SELinux enabled");
}

std::expected<void, std::string> set_security_context(const std::filesystem::path&, std::string_view, bool) {
    return std::unexpected("SELinux security contexts are only supported on Linux kernels with SELinux enabled");
}

std::expected<std::string, std::string> get_current_process_context() {
    return std::unexpected("SELinux is not enabled on this system");
}

std::expected<int, std::string> adjust_niceness(int increment) {
    DWORD cls = NORMAL_PRIORITY_CLASS;
    if (increment <= -10) cls = HIGH_PRIORITY_CLASS;
    else if (increment < 0) cls = ABOVE_NORMAL_PRIORITY_CLASS;
    else if (increment > 10) cls = IDLE_PRIORITY_CLASS;
    else if (increment > 0) cls = BELOW_NORMAL_PRIORITY_CLASS;
    if (!SetPriorityClass(GetCurrentProcess(), cls)) return std::unexpected("cannot set process priority");
    return increment;
}

int get_niceness() noexcept {
    switch (GetPriorityClass(GetCurrentProcess())) {
        case IDLE_PRIORITY_CLASS: return 19;
        case BELOW_NORMAL_PRIORITY_CLASS: return 10;
        case ABOVE_NORMAL_PRIORITY_CLASS: return -10;
        case HIGH_PRIORITY_CLASS: return -15;
        case REALTIME_PRIORITY_CLASS: return -20;
        default: return 0;
    }
}

std::expected<void, std::string> ignore_sighup() noexcept { return {}; }

bool sync_file(std::FILE* fp) noexcept {
    if (!fp) return false;
    std::fflush(fp);
    return _commit(_fileno(fp)) == 0;
}

std::expected<void, std::string>
fast_copy_file(const std::filesystem::path& src, const std::filesystem::path& dst, bool overwrite) {
    if (!CopyFileExW(src.wstring().c_str(), dst.wstring().c_str(), nullptr, nullptr, nullptr,
                     overwrite ? 0 : COPY_FILE_FAIL_IF_EXISTS)) {
        return std::unexpected(std::format("cannot copy '{}' to '{}': error {}", src.string(), dst.string(), GetLastError()));
    }
    return {};
}

void sync_filesystems() noexcept {
    // No global sync(2) syscall on Windows without raw volume Administrator locks.
}

std::expected<void, std::string>
sync_path(const std::filesystem::path& path, bool data_only, bool file_system) {
    (void)data_only; (void)file_system;
    HANDLE h = CreateFileW(path.wstring().c_str(), GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return std::unexpected(std::format("error opening '{}': error {}", path.string(), GetLastError()));
    }
    const BOOL ok = FlushFileBuffers(h);
    const DWORD err = GetLastError();
    CloseHandle(h);
    if (!ok) {
        return std::unexpected(std::format("error syncing '{}': error {}", path.string(), err));
    }
    return {};
}

} // namespace coreutils::platform
#endif // defined(_WIN32)
