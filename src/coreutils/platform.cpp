#include "coreutils/platform.hpp"
#include "coreutils/io.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <thread>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <io.h>
#  include <lmcons.h>
#  include <process.h>
#  include <sys/stat.h>
#  include <sys/utime.h>
#else
#  include <fcntl.h>
#  include <grp.h>
#  include <pwd.h>
#  include <sys/ioctl.h>
#  include <sys/resource.h>
#  include <sys/stat.h>
#  include <sys/statvfs.h>
#  include <sys/time.h>
#  include <sys/types.h>
#  include <sys/utsname.h>
#  include <sys/wait.h>
#  include <unistd.h>
#  if defined(__APPLE__)
#    include <sys/mount.h>
#    include <sys/sysctl.h>
#    include <utmpx.h>
#  elif defined(__linux__)
#    include <mntent.h>
#    include <sched.h>
#    include <sys/sysinfo.h>
#    include <sys/sysmacros.h>
#    include <sys/xattr.h>
#    include <utmpx.h>
#  endif
#  if defined(__APPLE__)
#    include <crt_externs.h>
#  else
     extern char** environ;
#  endif
#endif

namespace coreutils::platform {

bool FileStat::is_reg() const noexcept  { return (mode & kModeTypeMask) == kModeReg; }
bool FileStat::is_dir() const noexcept  { return (mode & kModeTypeMask) == kModeDir; }
bool FileStat::is_lnk() const noexcept  { return (mode & kModeTypeMask) == kModeLnk; }
bool FileStat::is_chr() const noexcept  { return (mode & kModeTypeMask) == kModeChr; }
bool FileStat::is_blk() const noexcept  { return (mode & kModeTypeMask) == kModeBlk; }
bool FileStat::is_fifo() const noexcept { return (mode & kModeTypeMask) == kModeFifo; }
bool FileStat::is_sock() const noexcept { return (mode & kModeTypeMask) == kModeSock; }

std::expected<FileStat, std::string> stat_file(const std::filesystem::path& path, bool follow_symlinks) {
#if defined(_WIN32)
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
#else
    struct stat st{};
    const int rc = follow_symlinks ? ::stat(path.c_str(), &st) : ::lstat(path.c_str(), &st);
    if (rc != 0) {
        return std::unexpected(std::format("cannot stat '{}': {}", path.string(), io::errno_message(errno)));
    }
    FileStat out{};
    out.dev = static_cast<std::uint64_t>(st.st_dev);
    out.ino = static_cast<std::uint64_t>(st.st_ino);
    out.mode = static_cast<std::uint32_t>(st.st_mode);
    out.nlink = static_cast<std::uint64_t>(st.st_nlink);
    out.uid = static_cast<std::uint32_t>(st.st_uid);
    out.gid = static_cast<std::uint32_t>(st.st_gid);
    out.rdev = static_cast<std::uint64_t>(st.st_rdev);
    out.size = static_cast<std::uint64_t>(st.st_size);
    out.blksize = static_cast<std::uint64_t>(st.st_blksize);
    out.blocks = static_cast<std::uint64_t>(st.st_blocks);
#if defined(__APPLE__)
    out.atime_sec = st.st_atimespec.tv_sec;
    out.atime_nsec = static_cast<std::int32_t>(st.st_atimespec.tv_nsec);
    out.mtime_sec = st.st_mtimespec.tv_sec;
    out.mtime_nsec = static_cast<std::int32_t>(st.st_mtimespec.tv_nsec);
    out.ctime_sec = st.st_ctimespec.tv_sec;
    out.ctime_nsec = static_cast<std::int32_t>(st.st_ctimespec.tv_nsec);
    out.btime_sec = st.st_birthtimespec.tv_sec;
    out.btime_nsec = static_cast<std::int32_t>(st.st_birthtimespec.tv_nsec);
#else
    out.atime_sec = st.st_atim.tv_sec;
    out.atime_nsec = static_cast<std::int32_t>(st.st_atim.tv_nsec);
    out.mtime_sec = st.st_mtim.tv_sec;
    out.mtime_nsec = static_cast<std::int32_t>(st.st_mtim.tv_nsec);
    out.ctime_sec = st.st_ctim.tv_sec;
    out.ctime_nsec = static_cast<std::int32_t>(st.st_ctim.tv_nsec);
#endif
    return out;
#endif
}

std::string format_mode_string(std::uint32_t mode) {
    std::string s(10, '-');
    switch (mode & kModeTypeMask) {
        case kModeDir:  s[0] = 'd'; break;
        case kModeLnk:  s[0] = 'l'; break;
        case kModeChr:  s[0] = 'c'; break;
        case kModeBlk:  s[0] = 'b'; break;
        case kModeFifo: s[0] = 'p'; break;
        case kModeSock: s[0] = 's'; break;
        default:        s[0] = '-'; break;
    }
    s[1] = (mode & 0400U) ? 'r' : '-';
    s[2] = (mode & 0200U) ? 'w' : '-';
    s[3] = (mode & 0100U) ? ((mode & kModeSetUid) ? 's' : 'x') : ((mode & kModeSetUid) ? 'S' : '-');
    s[4] = (mode & 0040U) ? 'r' : '-';
    s[5] = (mode & 0020U) ? 'w' : '-';
    s[6] = (mode & 0010U) ? ((mode & kModeSetGid) ? 's' : 'x') : ((mode & kModeSetGid) ? 'S' : '-');
    s[7] = (mode & 0004U) ? 'r' : '-';
    s[8] = (mode & 0002U) ? 'w' : '-';
    s[9] = (mode & 0001U) ? ((mode & kModeSticky) ? 't' : 'x') : ((mode & kModeSticky) ? 'T' : '-');
    return s;
}

std::expected<void, std::string>
set_permissions(const std::filesystem::path& path, std::uint32_t mode, bool follow_symlinks) {
#if defined(_WIN32)
    (void)follow_symlinks;
    const int pmode = ((mode & 0444U) ? _S_IREAD : 0) | ((mode & 0222U) ? _S_IWRITE : 0);
    if (_wchmod(path.wstring().c_str(), pmode) != 0) {
        return std::unexpected(std::format("changing permissions of '{}': {}", path.string(), io::errno_message(errno)));
    }
    return {};
#else
    int rc = 0;
    if (follow_symlinks) {
        rc = ::chmod(path.c_str(), static_cast<mode_t>(mode & 07777U));
    } else {
        rc = ::fchmodat(AT_FDCWD, path.c_str(), static_cast<mode_t>(mode & 07777U), AT_SYMLINK_NOFOLLOW);
    }
    if (rc != 0) {
        return std::unexpected(std::format("changing permissions of '{}': {}", path.string(), io::errno_message(errno)));
    }
    return {};
#endif
}

std::expected<void, std::string>
set_file_times(const std::filesystem::path& path,
               std::optional<TimeSpec> atime,
               std::optional<TimeSpec> mtime,
               bool follow_symlinks) {
#if defined(_WIN32)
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
#else
    struct timespec ts[2]{};
    if (atime) {
        ts[0].tv_sec = static_cast<time_t>(atime->sec);
        ts[0].tv_nsec = static_cast<long>(atime->nsec);
    } else {
        ts[0].tv_nsec = UTIME_OMIT;
    }
    if (mtime) {
        ts[1].tv_sec = static_cast<time_t>(mtime->sec);
        ts[1].tv_nsec = static_cast<long>(mtime->nsec);
    } else {
        ts[1].tv_nsec = UTIME_OMIT;
    }
    const int flags = follow_symlinks ? 0 : AT_SYMLINK_NOFOLLOW;
    if (::utimensat(AT_FDCWD, path.c_str(), ts, flags) != 0) {
        return std::unexpected(std::format("setting times of '{}': {}", path.string(), io::errno_message(errno)));
    }
    return {};
#endif
}

std::uint32_t get_umask() noexcept {
#if defined(_WIN32)
    return 0022;
#else
    mode_t m = ::umask(0);
    ::umask(m);
    return static_cast<std::uint32_t>(m);
#endif
}

bool is_hidden(const std::filesystem::path& path) noexcept {
#if defined(_WIN32)
    const DWORD attrs = GetFileAttributesW(path.wstring().c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_HIDDEN)) {
        return true;
    }
    auto name = path.filename().string();
    return !name.empty() && name[0] == '.';
#else
    auto name = path.filename().string();
    return !name.empty() && name[0] == '.';
#endif
}

std::uint32_t current_uid() noexcept {
#if defined(_WIN32)
    return 0;
#else
    return static_cast<std::uint32_t>(::getuid());
#endif
}

std::uint32_t current_euid() noexcept {
#if defined(_WIN32)
    return 0;
#else
    return static_cast<std::uint32_t>(::geteuid());
#endif
}

std::uint32_t current_gid() noexcept {
#if defined(_WIN32)
    return 0;
#else
    return static_cast<std::uint32_t>(::getgid());
#endif
}

std::uint32_t current_egid() noexcept {
#if defined(_WIN32)
    return 0;
#else
    return static_cast<std::uint32_t>(::getegid());
#endif
}

std::string current_username() {
#if defined(_WIN32)
    char buf[UNLEN + 1]{};
    DWORD len = UNLEN + 1;
    if (GetUserNameA(buf, &len)) return std::string(buf);
    if (auto env = get_env_var("USERNAME")) return *env;
    return "unknown";
#else
    if (auto info = lookup_user_by_uid(current_euid())) {
        return info->name;
    }
    if (auto env = get_env_var("USER")) return *env;
    return std::to_string(current_euid());
#endif
}

std::optional<std::string> current_login_name() {
#if defined(_WIN32)
    return current_username();
#else
    if (const char* login = ::getlogin()) {
        return std::string(login);
    }
    if (auto env = get_env_var("LOGNAME")) return *env;
    return std::nullopt;
#endif
}

std::optional<UserInfo> lookup_user_by_uid(std::uint32_t uid) {
#if defined(_WIN32)
    if (uid == 0) {
        UserInfo u;
        u.uid = 0; u.gid = 0;
        u.name = current_username();
        u.home = get_env_var("USERPROFILE").value_or("");
        u.shell = get_env_var("COMSPEC").value_or("cmd.exe");
        return u;
    }
    return std::nullopt;
#else
    struct passwd* pw = ::getpwuid(static_cast<uid_t>(uid));
    if (!pw) return std::nullopt;
    return UserInfo{
        .uid = static_cast<std::uint32_t>(pw->pw_uid),
        .gid = static_cast<std::uint32_t>(pw->pw_gid),
        .name = pw->pw_name ? pw->pw_name : "",
        .gecos = pw->pw_gecos ? pw->pw_gecos : "",
        .home = pw->pw_dir ? pw->pw_dir : "",
        .shell = pw->pw_shell ? pw->pw_shell : "",
    };
#endif
}

std::optional<UserInfo> lookup_user_by_name(std::string_view name) {
#if defined(_WIN32)
    if (name == current_username()) return lookup_user_by_uid(0);
    return std::nullopt;
#else
    std::string copy(name);
    struct passwd* pw = ::getpwnam(copy.c_str());
    if (!pw) return std::nullopt;
    return UserInfo{
        .uid = static_cast<std::uint32_t>(pw->pw_uid),
        .gid = static_cast<std::uint32_t>(pw->pw_gid),
        .name = pw->pw_name ? pw->pw_name : "",
        .gecos = pw->pw_gecos ? pw->pw_gecos : "",
        .home = pw->pw_dir ? pw->pw_dir : "",
        .shell = pw->pw_shell ? pw->pw_shell : "",
    };
#endif
}

std::optional<GroupInfo> lookup_group_by_gid(std::uint32_t gid) {
#if defined(_WIN32)
    if (gid == 0) {
        return GroupInfo{.gid = 0, .name = "Users", .members = {current_username()}};
    }
    return std::nullopt;
#else
    struct group* gr = ::getgrgid(static_cast<gid_t>(gid));
    if (!gr) return std::nullopt;
    GroupInfo out{
        .gid = static_cast<std::uint32_t>(gr->gr_gid),
        .name = gr->gr_name ? gr->gr_name : "",
        .members = {},
    };
    if (gr->gr_mem) {
        for (char** m = gr->gr_mem; *m; ++m) {
            out.members.emplace_back(*m);
        }
    }
    return out;
#endif
}

std::optional<GroupInfo> lookup_group_by_name(std::string_view name) {
#if defined(_WIN32)
    if (name == "Users") return lookup_group_by_gid(0);
    return std::nullopt;
#else
    std::string copy(name);
    struct group* gr = ::getgrnam(copy.c_str());
    if (!gr) return std::nullopt;
    GroupInfo out{
        .gid = static_cast<std::uint32_t>(gr->gr_gid),
        .name = gr->gr_name ? gr->gr_name : "",
        .members = {},
    };
    if (gr->gr_mem) {
        for (char** m = gr->gr_mem; *m; ++m) {
            out.members.emplace_back(*m);
        }
    }
    return out;
#endif
}

std::vector<std::uint32_t> user_groups(std::optional<std::string_view> username) {
#if defined(_WIN32)
    (void)username;
    return {0};
#else
    std::vector<std::uint32_t> result;
    if (!username) {
        int ngroups = ::getgroups(0, nullptr);
        if (ngroups > 0) {
            std::vector<gid_t> gids(static_cast<std::size_t>(ngroups));
            ngroups = ::getgroups(ngroups, gids.data());
            for (int i = 0; i < ngroups; ++i) {
                result.push_back(static_cast<std::uint32_t>(gids[static_cast<std::size_t>(i)]));
            }
        }
        const std::uint32_t egid = current_egid();
        if (std::ranges::find(result, egid) == result.end()) {
            result.insert(result.begin(), egid);
        }
        return result;
    }

    auto u = lookup_user_by_name(*username);
    if (!u) return {};
#if defined(__APPLE__)
    int ngroups = 64;
    std::vector<int> gids(static_cast<std::size_t>(ngroups));
    if (::getgrouplist(u->name.c_str(), static_cast<int>(u->gid), gids.data(), &ngroups) == -1) {
        gids.resize(static_cast<std::size_t>(ngroups));
        ::getgrouplist(u->name.c_str(), static_cast<int>(u->gid), gids.data(), &ngroups);
    }
    for (int i = 0; i < ngroups; ++i) {
        result.push_back(static_cast<std::uint32_t>(gids[static_cast<std::size_t>(i)]));
    }
#else
    int ngroups = 64;
    std::vector<gid_t> gids(static_cast<std::size_t>(ngroups));
    if (::getgrouplist(u->name.c_str(), static_cast<gid_t>(u->gid), gids.data(), &ngroups) == -1) {
        gids.resize(static_cast<std::size_t>(ngroups));
        ::getgrouplist(u->name.c_str(), static_cast<gid_t>(u->gid), gids.data(), &ngroups);
    }
    for (int i = 0; i < ngroups; ++i) {
        result.push_back(static_cast<std::uint32_t>(gids[static_cast<std::size_t>(i)]));
    }
#endif
    return result;
#endif
}

std::expected<void, std::string>
change_owner(const std::filesystem::path& path,
             std::optional<std::uint32_t> uid,
             std::optional<std::uint32_t> gid,
             bool follow_symlinks) {
#if defined(_WIN32)
    (void)path; (void)uid; (void)gid; (void)follow_symlinks;
    return std::unexpected("POSIX uid/gid ownership changes are not supported on Windows");
#else
    const uid_t u = uid ? static_cast<uid_t>(*uid) : static_cast<uid_t>(-1);
    const gid_t g = gid ? static_cast<gid_t>(*gid) : static_cast<gid_t>(-1);
    const int rc = follow_symlinks ? ::chown(path.c_str(), u, g) : ::lchown(path.c_str(), u, g);
    if (rc != 0) {
        return std::unexpected(std::format("changing ownership of '{}': {}", path.string(), io::errno_message(errno)));
    }
    return {};
#endif
}

bool is_tty(int fd) noexcept {
#if defined(_WIN32)
    // MSVCRT _isatty() returns true for the NUL device; verify an actual console handle.
    if (!_isatty(fd)) return false;
    const HANDLE h = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD mode = 0;
    return GetConsoleMode(h, &mode) != 0;
#else
    return ::isatty(fd) != 0;
#endif
}

std::optional<std::string> tty_name(int fd) {
#if defined(_WIN32)
    if (is_tty(fd)) return "CON";
    return std::nullopt;
#else
    const char* name = ::ttyname(fd);
    if (!name) return std::nullopt;
    return std::string(name);
#endif
}

int terminal_width(int fallback) noexcept {
    if (auto cols = get_env_var("COLUMNS")) {
        int v = 0;
        auto [ptr, ec] = std::from_chars(cols->data(), cols->data() + cols->size(), v);
        if (ec == std::errc{} && ptr == cols->data() + cols->size() && v > 0) return v;
    }
#if defined(_WIN32)
    CONSOLE_SCREEN_BUFFER_INFO csbi{};
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi)) {
        int w = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        if (w > 0) return w;
    }
#else
    struct winsize ws{};
    if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) {
        return static_cast<int>(ws.ws_col);
    }
#endif
    return fallback;
}

SystemInfo get_system_info() {
    SystemInfo info{};
#if defined(_WIN32)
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
#else
    struct utsname u{};
    if (::uname(&u) == 0) {
        info.sysname = u.sysname;
        info.nodename = u.nodename;
        info.release = u.release;
        info.version = u.version;
        info.machine = u.machine;
    }
#  if defined(__linux__)
    info.os_name = "GNU/Linux";
#  elif defined(__APPLE__)
    info.os_name = "Darwin";
#  else
    info.os_name = info.sysname;
#  endif
#endif
    return info;
}

std::expected<std::string, std::string> get_hostname() {
#if defined(_WIN32)
    char buf[256]{};
    DWORD len = sizeof(buf);
    if (GetComputerNameExA(ComputerNameDnsHostname, buf, &len)) {
        return std::string(buf, len);
    }
    return std::unexpected("failed to determine hostname");
#else
    char buf[256]{};
    if (::gethostname(buf, sizeof(buf) - 1) != 0) {
        return std::unexpected(io::errno_message(errno));
    }
    buf[sizeof(buf) - 1] = '\0';
    return std::string(buf);
#endif
}

std::expected<void, std::string> set_hostname(std::string_view name) {
    if (get_env_var("COREUTILS_TEST_SANDBOX") == "1") {
        return std::unexpected("refused: modifying host system hostname is blocked under COREUTILS_TEST_SANDBOX");
    }
#if defined(_WIN32)
    std::string copy(name);
    if (!SetComputerNameExA(ComputerNamePhysicalDnsHostname, copy.c_str())) {
        return std::unexpected("failed to set hostname (requires Administrator privileges)");
    }
    return {};
#else
    if (::sethostname(name.data(), static_cast<int>(name.size())) != 0) {
        return std::unexpected(std::format("cannot set name to '{}': {}", name, io::errno_message(errno)));
    }
    return {};
#endif
}

std::uint32_t get_hostid() {
#if defined(_WIN32)
    DWORD serial = 0;
    GetVolumeInformationA("C:\\", nullptr, 0, &serial, nullptr, nullptr, nullptr, 0);
    return static_cast<std::uint32_t>(serial);
#else
    return static_cast<std::uint32_t>(::gethostid() & 0xFFFFFFFFUL);
#endif
}

std::size_t available_processors(bool all_installed) {
#if defined(__linux__)
    if (!all_installed) {
        cpu_set_t set;
        CPU_ZERO(&set);
        if (::sched_getaffinity(0, sizeof(set), &set) == 0) {
            const int cnt = CPU_COUNT(&set);
            if (cnt > 0) return static_cast<std::size_t>(cnt);
        }
    }
    long n = ::sysconf(all_installed ? _SC_NPROCESSORS_CONF : _SC_NPROCESSORS_ONLN);
    if (n > 0) return static_cast<std::size_t>(n);
#elif !defined(_WIN32)
    long n = ::sysconf(all_installed ? _SC_NPROCESSORS_CONF : _SC_NPROCESSORS_ONLN);
    if (n > 0) return static_cast<std::size_t>(n);
#else
    (void)all_installed;
#endif
    const unsigned hc = std::thread::hardware_concurrency();
    return hc > 0 ? static_cast<std::size_t>(hc) : 1;
}

std::expected<UptimeInfo, std::string> get_uptime_info() {
    UptimeInfo out{};
#if defined(_WIN32)
    out.uptime_seconds = static_cast<std::int64_t>(GetTickCount64() / 1000ULL);
    out.logged_in_users = 1;
    out.has_load_avg = false;
#elif defined(__APPLE__)
    struct timeval boottime{};
    std::size_t sz = sizeof(boottime);
    int mib[2] = {CTL_KERN, KERN_BOOTTIME};
    if (::sysctl(mib, 2, &boottime, &sz, nullptr, 0) == 0) {
        const auto now = std::time(nullptr);
        out.uptime_seconds = static_cast<std::int64_t>(now - boottime.tv_sec);
    }
    if (::getloadavg(out.load_avg, 3) == 3) {
        out.has_load_avg = true;
    }
    auto sessions = get_login_sessions();
    out.logged_in_users = static_cast<std::size_t>(std::ranges::count_if(sessions, [](const LoginSession& s) {
        return s.is_user_process;
    }));
#elif defined(__linux__)
    struct sysinfo si{};
    if (::sysinfo(&si) == 0) {
        out.uptime_seconds = static_cast<std::int64_t>(si.uptime);
    }
    if (::getloadavg(out.load_avg, 3) == 3) {
        out.has_load_avg = true;
    }
    auto sessions = get_login_sessions();
    out.logged_in_users = static_cast<std::size_t>(std::ranges::count_if(sessions, [](const LoginSession& s) {
        return s.is_user_process;
    }));
#endif
    return out;
}

std::vector<LoginSession> get_login_sessions() {
    std::vector<LoginSession> sessions;
#if defined(_WIN32)
    LoginSession s;
    s.user = current_username();
    s.line = "console";
    s.login_time = std::time(nullptr);
    s.pid = static_cast<std::int64_t>(GetCurrentProcessId());
    s.is_user_process = true;
    sessions.push_back(std::move(s));
#else
    ::setutxent();
    while (struct utmpx* u = ::getutxent()) {
        if (u->ut_type == USER_PROCESS || u->ut_type == BOOT_TIME) {
            LoginSession s;
            s.user = std::string(u->ut_user, strnlen(u->ut_user, sizeof(u->ut_user)));
            s.line = std::string(u->ut_line, strnlen(u->ut_line, sizeof(u->ut_line)));
            s.host = std::string(u->ut_host, strnlen(u->ut_host, sizeof(u->ut_host)));
            s.login_time = static_cast<std::int64_t>(u->ut_tv.tv_sec);
            s.pid = static_cast<std::int64_t>(u->ut_pid);
            s.is_user_process = (u->ut_type == USER_PROCESS);
            s.is_boot = (u->ut_type == BOOT_TIME);
            sessions.push_back(std::move(s));
        }
    }
    ::endutxent();
#endif
    return sessions;
}

std::expected<std::vector<MountInfo>, std::string> get_mounts() {
    std::vector<MountInfo> mounts;
#if defined(_WIN32)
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
#elif defined(__APPLE__)
    struct statfs* buf = nullptr;
    const int count = ::getmntinfo(&buf, MNT_NOWAIT);
    if (count < 0) {
        return std::unexpected(io::errno_message(errno));
    }
    for (int i = 0; i < count; ++i) {
        MountInfo m;
        m.filesystem = buf[i].f_mntfromname;
        m.fs_type = buf[i].f_fstypename;
        m.mount_point = buf[i].f_mntonname;
        const std::uint64_t bsize = static_cast<std::uint64_t>(buf[i].f_bsize);
        m.total_bytes = static_cast<std::uint64_t>(buf[i].f_blocks) * bsize;
        m.available_bytes = static_cast<std::uint64_t>(buf[i].f_bavail) * bsize;
        m.used_bytes = (static_cast<std::uint64_t>(buf[i].f_blocks) - static_cast<std::uint64_t>(buf[i].f_bfree)) * bsize;
        m.total_inodes = static_cast<std::uint64_t>(buf[i].f_files);
        m.free_inodes = static_cast<std::uint64_t>(buf[i].f_ffree);
        m.used_inodes = m.total_inodes >= m.free_inodes ? (m.total_inodes - m.free_inodes) : 0;
        mounts.push_back(std::move(m));
    }
#elif defined(__linux__)
    std::FILE* fp = ::setmntent("/proc/mounts", "r");
    if (!fp) fp = ::setmntent("/etc/mtab", "r");
    if (!fp) return std::unexpected(io::errno_message(errno));
    while (struct mntent* ent = ::getmntent(fp)) {
        struct statvfs vfs{};
        if (::statvfs(ent->mnt_dir, &vfs) != 0) continue;
        MountInfo m;
        m.filesystem = ent->mnt_fsname;
        m.fs_type = ent->mnt_type;
        m.mount_point = ent->mnt_dir;
        const std::uint64_t frsize = vfs.f_frsize ? static_cast<std::uint64_t>(vfs.f_frsize) : static_cast<std::uint64_t>(vfs.f_bsize);
        m.total_bytes = static_cast<std::uint64_t>(vfs.f_blocks) * frsize;
        m.available_bytes = static_cast<std::uint64_t>(vfs.f_bavail) * frsize;
        m.used_bytes = (static_cast<std::uint64_t>(vfs.f_blocks) - static_cast<std::uint64_t>(vfs.f_bfree)) * frsize;
        m.total_inodes = static_cast<std::uint64_t>(vfs.f_files);
        m.free_inodes = static_cast<std::uint64_t>(vfs.f_ffree);
        m.used_inodes = m.total_inodes >= m.free_inodes ? (m.total_inodes - m.free_inodes) : 0;
        mounts.push_back(std::move(m));
    }
    ::endmntent(fp);
#endif
    return mounts;
}

std::expected<MountInfo, std::string> get_mount_for_path(const std::filesystem::path& path) {
#if defined(_WIN32)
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
#elif defined(__APPLE__)
    struct statfs sf{};
    if (::statfs(path.c_str(), &sf) != 0) {
        return std::unexpected(std::format("{}: {}", path.string(), io::errno_message(errno)));
    }
    MountInfo m;
    m.filesystem = sf.f_mntfromname;
    m.fs_type = sf.f_fstypename;
    m.mount_point = sf.f_mntonname;
    const std::uint64_t bsize = static_cast<std::uint64_t>(sf.f_bsize);
    m.total_bytes = static_cast<std::uint64_t>(sf.f_blocks) * bsize;
    m.available_bytes = static_cast<std::uint64_t>(sf.f_bavail) * bsize;
    m.used_bytes = (static_cast<std::uint64_t>(sf.f_blocks) - static_cast<std::uint64_t>(sf.f_bfree)) * bsize;
    m.total_inodes = static_cast<std::uint64_t>(sf.f_files);
    m.free_inodes = static_cast<std::uint64_t>(sf.f_ffree);
    m.used_inodes = m.total_inodes >= m.free_inodes ? (m.total_inodes - m.free_inodes) : 0;
    return m;
#else
    struct statvfs vfs{};
    if (::statvfs(path.c_str(), &vfs) != 0) {
        return std::unexpected(std::format("{}: {}", path.string(), io::errno_message(errno)));
    }
    // Try matching against mount table for filesystem name & mount point
    std::string best_mp;
    MountInfo m;
    if (auto all = get_mounts()) {
        std::error_code ec;
        std::string abs = std::filesystem::weakly_canonical(path, ec).string();
        for (const auto& entry : *all) {
            if (abs.starts_with(entry.mount_point) && entry.mount_point.size() > best_mp.size()) {
                best_mp = entry.mount_point;
                m = entry;
            }
        }
    }
    if (best_mp.empty()) {
        const std::uint64_t frsize = vfs.f_frsize ? static_cast<std::uint64_t>(vfs.f_frsize) : static_cast<std::uint64_t>(vfs.f_bsize);
        m.filesystem = "-";
        m.mount_point = path.string();
        m.total_bytes = static_cast<std::uint64_t>(vfs.f_blocks) * frsize;
        m.available_bytes = static_cast<std::uint64_t>(vfs.f_bavail) * frsize;
        m.used_bytes = (static_cast<std::uint64_t>(vfs.f_blocks) - static_cast<std::uint64_t>(vfs.f_bfree)) * frsize;
        m.total_inodes = static_cast<std::uint64_t>(vfs.f_files);
        m.free_inodes = static_cast<std::uint64_t>(vfs.f_ffree);
        m.used_inodes = m.total_inodes >= m.free_inodes ? (m.total_inodes - m.free_inodes) : 0;
    }
    return m;
#endif
}

namespace {

constexpr std::pair<int, std::string_view> kSignalTable[] = {
#if defined(SIGHUP)
    {SIGHUP, "HUP"},
#endif
    {SIGINT, "INT"},
#if defined(SIGQUIT)
    {SIGQUIT, "QUIT"},
#endif
    {SIGILL, "ILL"},
#if defined(SIGTRAP)
    {SIGTRAP, "TRAP"},
#endif
    {SIGABRT, "ABRT"},
#if defined(SIGBUS)
    {SIGBUS, "BUS"},
#endif
    {SIGFPE, "FPE"},
#if defined(SIGKILL)
    {SIGKILL, "KILL"},
#endif
#if defined(SIGUSR1)
    {SIGUSR1, "USR1"},
#endif
    {SIGSEGV, "SEGV"},
#if defined(SIGUSR2)
    {SIGUSR2, "USR2"},
#endif
#if defined(SIGPIPE)
    {SIGPIPE, "PIPE"},
#endif
#if defined(SIGALRM)
    {SIGALRM, "ALRM"},
#endif
    {SIGTERM, "TERM"},
#if defined(SIGCHLD)
    {SIGCHLD, "CHLD"},
#endif
#if defined(SIGCONT)
    {SIGCONT, "CONT"},
#endif
#if defined(SIGSTOP)
    {SIGSTOP, "STOP"},
#endif
#if defined(SIGTSTP)
    {SIGTSTP, "TSTP"},
#endif
#if defined(SIGTTIN)
    {SIGTTIN, "TTIN"},
#endif
#if defined(SIGTTOU)
    {SIGTTOU, "TTOU"},
#endif
#if defined(SIGURG)
    {SIGURG, "URG"},
#endif
#if defined(SIGXCPU)
    {SIGXCPU, "XCPU"},
#endif
#if defined(SIGXFSZ)
    {SIGXFSZ, "XFSZ"},
#endif
#if defined(SIGVTALRM)
    {SIGVTALRM, "VTALRM"},
#endif
#if defined(SIGPROF)
    {SIGPROF, "PROF"},
#endif
#if defined(SIGWINCH)
    {SIGWINCH, "WINCH"},
#endif
#if defined(SIGIO)
    {SIGIO, "IO"},
#endif
#if defined(SIGSYS)
    {SIGSYS, "SYS"},
#endif
};

} // namespace

std::vector<std::pair<int, std::string_view>> all_signals() {
    std::vector<std::pair<int, std::string_view>> out(std::begin(kSignalTable), std::end(kSignalTable));
    std::ranges::sort(out, [](const auto& a, const auto& b) { return a.first < b.first; });
    return out;
}

std::optional<int> signal_from_name(std::string_view name) {
    if (name.empty()) return std::nullopt;
    // Numeric signal?
    int numeric_sig = 0;
    auto [ptr, ec] = std::from_chars(name.data(), name.data() + name.size(), numeric_sig);
    if (ec == std::errc{} && ptr == name.data() + name.size() && numeric_sig >= 0) {
        return numeric_sig;
    }
    std::string up(name);
    std::ranges::transform(up, up.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (up.starts_with("SIG")) up.erase(0, 3);
    if (up == "EXIT") return 0;
    for (const auto& [num, sname] : kSignalTable) {
        if (sname == up) return num;
    }
    return std::nullopt;
}

std::optional<std::string_view> signal_to_name(int sig) {
    if (sig == 0) return "EXIT";
    for (const auto& [num, sname] : kSignalTable) {
        if (num == sig) return sname;
    }
    return std::nullopt;
}

std::expected<void, std::string> send_signal(std::int64_t pid, int sig) {
    if (get_env_var("COREUTILS_TEST_SANDBOX") == "1" && pid <= 1) {
        return std::unexpected(std::format(
            "refused: signaling PID {} is blocked under COREUTILS_TEST_SANDBOX", pid));
    }
#if defined(_WIN32)
    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid));
    if (!h) {
        return std::unexpected(std::format("sending signal to {} failed: Access denied or no such process", pid));
    }
    if (sig == 0) {
        CloseHandle(h);
        return {};
    }
    const BOOL ok = TerminateProcess(h, static_cast<UINT>(128 + sig));
    CloseHandle(h);
    if (!ok) {
        return std::unexpected(std::format("failed to terminate process {}", pid));
    }
    return {};
#else
    if (::kill(static_cast<pid_t>(pid), sig) != 0) {
        return std::unexpected(std::format("sending signal to {} failed: {}", pid, io::errno_message(errno)));
    }
    return {};
#endif
}

std::expected<int, std::string>
exec_command(const std::vector<std::string>& argv,
             const std::optional<std::vector<std::string>>& custom_env) {
    if (argv.empty()) return std::unexpected("missing command");
#if defined(_WIN32)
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
        for (const auto& entry : *custom_env) {
            env_block += entry;
            env_block.push_back('\0');
        }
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
#else
    std::vector<char*> c_argv;
    c_argv.reserve(argv.size() + 1);
    for (const auto& a : argv) c_argv.push_back(const_cast<char*>(a.c_str()));
    c_argv.push_back(nullptr);

    if (custom_env) {
        // Clear current environment and populate with custom_env, then execvp so PATH lookup works
        std::vector<std::string> copy = *custom_env;
#if defined(__APPLE__)
        char*** envp_ptr = _NSGetEnviron();
        if (envp_ptr && *envp_ptr) {
            std::vector<std::string> existing_names;
            for (char** e = *envp_ptr; *e; ++e) {
                std::string_view sv(*e);
                auto eq = sv.find('=');
                if (eq != std::string_view::npos) existing_names.emplace_back(sv.substr(0, eq));
            }
            for (const auto& n : existing_names) ::unsetenv(n.c_str());
        }
#else
        ::clearenv();
#endif
        for (const auto& entry : copy) {
            auto eq = entry.find('=');
            if (eq != std::string::npos) {
                ::setenv(entry.substr(0, eq).c_str(), entry.substr(eq + 1).c_str(), 1);
            }
        }
    }

    ::execvp(c_argv[0], c_argv.data());
    const int err = errno;
    return std::unexpected(std::format("'{}': {}", argv[0], io::errno_message(err)));
#endif
}

std::expected<SpawnResult, std::string>
run_with_timeout(const std::vector<std::string>& argv,
                 double timeout_seconds,
                 int term_signal,
                 double kill_after_seconds,
                 bool foreground) {
    if (argv.empty()) return std::unexpected("missing command");
#if defined(_WIN32)
    (void)term_signal; (void)kill_after_seconds; (void)foreground;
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
#else
    pid_t pid = ::fork();
    if (pid < 0) {
        return std::unexpected(std::format("fork failed: {}", io::errno_message(errno)));
    }
    if (pid == 0) {
        if (!foreground) {
            ::setpgid(0, 0);
        }
        std::vector<char*> c_argv;
        c_argv.reserve(argv.size() + 1);
        for (const auto& a : argv) c_argv.push_back(const_cast<char*>(a.c_str()));
        c_argv.push_back(nullptr);
        ::execvp(c_argv[0], c_argv.data());
        _exit(errno == ENOENT ? 127 : 126);
    }

    const auto start = std::chrono::steady_clock::now();
    const bool has_timeout = timeout_seconds > 0.0;
    bool sent_term = false;
    bool sent_kill = false;
    auto term_time = start;

    SpawnResult res{};
    while (true) {
        int status = 0;
        pid_t w = ::waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            if (WIFEXITED(status)) {
                res.exit_code = WEXITSTATUS(status);
            } else if (WIFSIGNALED(status)) {
                res.terminating_signal = WTERMSIG(status);
                res.exit_code = 128 + res.terminating_signal;
            }
            return res;
        }
        if (w < 0 && errno != EINTR) {
            return std::unexpected(std::format("waitpid failed: {}", io::errno_message(errno)));
        }

        const auto now = std::chrono::steady_clock::now();
        const double elapsed = std::chrono::duration<double>(now - start).count();

        if (has_timeout && !sent_term && elapsed >= timeout_seconds) {
            res.timed_out = true;
            sent_term = true;
            term_time = now;
            if (!foreground) ::kill(-pid, term_signal);
            else ::kill(pid, term_signal);
        } else if (sent_term && !sent_kill && kill_after_seconds > 0.0) {
            const double since_term = std::chrono::duration<double>(now - term_time).count();
            if (since_term >= kill_after_seconds) {
                sent_kill = true;
                if (!foreground) ::kill(-pid, SIGKILL);
                else ::kill(pid, SIGKILL);
            }
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
#endif
}

std::vector<std::pair<std::string, std::string>> get_environment() {
    std::vector<std::pair<std::string, std::string>> out;
#if defined(_WIN32)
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
#else
#  if defined(__APPLE__)
    char** envp = *_NSGetEnviron();
#  else
    char** envp = environ;
#  endif
    if (envp) {
        for (char** e = envp; *e; ++e) {
            std::string_view sv(*e);
            auto eq = sv.find('=');
            if (eq != std::string_view::npos) {
                out.emplace_back(std::string(sv.substr(0, eq)), std::string(sv.substr(eq + 1)));
            }
        }
    }
#endif
    return out;
}

std::optional<std::string> get_env_var(std::string_view name) {
    std::string key(name);
    const char* val = std::getenv(key.c_str());
    if (!val) return std::nullopt;
    return std::string(val);
}

bool set_env_var(std::string_view name, std::string_view value) {
    std::string k(name), v(value);
#if defined(_WIN32)
    return _putenv_s(k.c_str(), v.c_str()) == 0;
#else
    return ::setenv(k.c_str(), v.c_str(), 1) == 0;
#endif
}

bool unset_env_var(std::string_view name) {
    std::string k(name);
#if defined(_WIN32)
    return _putenv_s(k.c_str(), "") == 0;
#else
    return ::unsetenv(k.c_str()) == 0;
#endif
}

std::expected<void, std::string> create_fifo(const std::filesystem::path& path, std::uint32_t mode) {
#if defined(_WIN32)
    (void)path; (void)mode;
    return std::unexpected("POSIX named pipes (mkfifo) are not supported on Windows");
#else
    if (::mkfifo(path.c_str(), static_cast<mode_t>(mode)) != 0) {
        return std::unexpected(std::format("cannot create fifo '{}': {}", path.string(), io::errno_message(errno)));
    }
    return {};
#endif
}

std::expected<void, std::string>
create_node(const std::filesystem::path& path, char type, std::uint32_t mode, std::uint32_t major_dev, std::uint32_t minor_dev) {
#if defined(_WIN32)
    (void)path; (void)type; (void)mode; (void)major_dev; (void)minor_dev;
    return std::unexpected("POSIX device nodes (mknod) are not supported on Windows");
#else
    if (type == 'p') {
        return create_fifo(path, mode);
    }
    mode_t m = static_cast<mode_t>(mode);
    if (type == 'b') m |= S_IFBLK;
    else if (type == 'c' || type == 'u') m |= S_IFCHR;
    else return std::unexpected(std::format("invalid node type '{}'", type));

    const dev_t dev = makedev(major_dev, minor_dev);
    if (::mknod(path.c_str(), m, dev) != 0) {
        return std::unexpected(std::format("cannot create special file '{}': {}", path.string(), io::errno_message(errno)));
    }
    return {};
#endif
}

std::expected<void, std::string>
create_hard_link(const std::filesystem::path& target, const std::filesystem::path& link_path) {
    std::error_code ec;
    std::filesystem::create_hard_link(target, link_path, ec);
    if (ec) {
        return std::unexpected(std::format("cannot create link '{}' to '{}': {}", link_path.string(), target.string(), ec.message()));
    }
    return {};
}

std::expected<void, std::string>
create_sym_link(const std::filesystem::path& target, const std::filesystem::path& link_path) {
    std::error_code ec;
    if (std::filesystem::is_directory(target, ec)) {
        std::filesystem::create_directory_symlink(target, link_path, ec);
    } else {
        ec.clear();
        std::filesystem::create_symlink(target, link_path, ec);
    }
    if (ec) {
        return std::unexpected(std::format("failed to create symbolic link '{}' -> '{}': {}", link_path.string(), target.string(), ec.message()));
    }
    return {};
}

std::expected<void, std::string> change_root(const std::filesystem::path& new_root) {
    if (get_env_var("COREUTILS_TEST_SANDBOX") == "1") {
        return std::unexpected("refused: chroot is blocked under COREUTILS_TEST_SANDBOX");
    }
#if defined(_WIN32)
    (void)new_root;
    return std::unexpected("chroot is not supported on Windows");
#else
    if (::chroot(new_root.c_str()) != 0) {
        return std::unexpected(std::format("cannot change root directory to '{}': {}", new_root.string(), io::errno_message(errno)));
    }
    if (::chdir("/") != 0) {
        return std::unexpected(std::format("cannot chdir to root directory: {}", io::errno_message(errno)));
    }
    return {};
#endif
}

std::expected<std::string, std::string>
get_security_context(const std::filesystem::path& path, bool follow_symlinks) {
#if defined(__linux__)
    char buf[4096]{};
    const ssize_t n = follow_symlinks
        ? ::getxattr(path.c_str(), "security.selinux", buf, sizeof(buf) - 1)
        : ::lgetxattr(path.c_str(), "security.selinux", buf, sizeof(buf) - 1);
    if (n < 0) {
        return std::unexpected(std::format("failed to get security context of '{}': {}", path.string(), io::errno_message(errno)));
    }
    std::string ctx(buf, static_cast<std::size_t>(n));
    while (!ctx.empty() && ctx.back() == '\0') ctx.pop_back();
    return ctx;
#else
    (void)path; (void)follow_symlinks;
    return std::unexpected("SELinux security contexts are only supported on Linux kernels with SELinux enabled");
#endif
}

std::expected<void, std::string>
set_security_context(const std::filesystem::path& path, std::string_view context, bool follow_symlinks) {
#if defined(__linux__)
    const int rc = follow_symlinks
        ? ::setxattr(path.c_str(), "security.selinux", context.data(), context.size() + 1, 0)
        : ::lsetxattr(path.c_str(), "security.selinux", context.data(), context.size() + 1, 0);
    if (rc != 0) {
        return std::unexpected(std::format("failed to change context of '{}' to '{}': {}", path.string(), context, io::errno_message(errno)));
    }
    return {};
#else
    (void)path; (void)context; (void)follow_symlinks;
    return std::unexpected("SELinux security contexts are only supported on Linux kernels with SELinux enabled");
#endif
}

std::expected<std::string, std::string> get_current_process_context() {
#if defined(__linux__)
    std::ifstream f("/proc/self/attr/current");
    if (!f) {
        return std::unexpected("SELinux is not enabled on this system");
    }
    std::string ctx;
    std::getline(f, ctx);
    while (!ctx.empty() && ctx.back() == '\0') ctx.pop_back();
    if (ctx.empty()) return std::unexpected("SELinux context unavailable");
    return ctx;
#else
    return std::unexpected("SELinux is not enabled on this system");
#endif
}

std::expected<int, std::string> adjust_niceness(int increment) {
#if defined(_WIN32)
    DWORD cls = NORMAL_PRIORITY_CLASS;
    if (increment <= -10) cls = HIGH_PRIORITY_CLASS;
    else if (increment < 0) cls = ABOVE_NORMAL_PRIORITY_CLASS;
    else if (increment > 10) cls = IDLE_PRIORITY_CLASS;
    else if (increment > 0) cls = BELOW_NORMAL_PRIORITY_CLASS;
    if (!SetPriorityClass(GetCurrentProcess(), cls)) {
        return std::unexpected("cannot set process priority");
    }
    return increment;
#else
    errno = 0;
    const int cur = ::getpriority(PRIO_PROCESS, 0);
    if (cur == -1 && errno != 0) {
        return std::unexpected(io::errno_message(errno));
    }
    const int target = std::clamp(cur + increment, -20, 19);
    if (::setpriority(PRIO_PROCESS, 0, target) != 0) {
        return std::unexpected(std::format("cannot set niceness: {}", io::errno_message(errno)));
    }
    return target;
#endif
}

int get_niceness() noexcept {
#if defined(_WIN32)
    switch (GetPriorityClass(GetCurrentProcess())) {
        case IDLE_PRIORITY_CLASS: return 19;
        case BELOW_NORMAL_PRIORITY_CLASS: return 10;
        case ABOVE_NORMAL_PRIORITY_CLASS: return -10;
        case HIGH_PRIORITY_CLASS: return -15;
        case REALTIME_PRIORITY_CLASS: return -20;
        default: return 0;
    }
#else
    errno = 0;
    const int cur = ::getpriority(PRIO_PROCESS, 0);
    return (cur == -1 && errno != 0) ? 0 : cur;
#endif
}

std::expected<void, std::string> ignore_sighup() noexcept {
#if defined(_WIN32)
    return {};
#else
    if (std::signal(SIGHUP, SIG_IGN) == SIG_ERR) {
        return std::unexpected("failed to ignore SIGHUP");
    }
    return {};
#endif
}

bool sync_file(std::FILE* fp) noexcept {
    if (!fp) return false;
    std::fflush(fp);
#if defined(_WIN32)
    return _commit(_fileno(fp)) == 0;
#else
    return ::fsync(fileno(fp)) == 0;
#endif
}

std::expected<void, std::string> truncate_file(const std::filesystem::path& path, std::uint64_t size) {
    std::error_code ec;
    std::filesystem::resize_file(path, size, ec);
    if (ec) {
        return std::unexpected(std::format("cannot truncate '{}' to {} bytes: {}", path.string(), size, ec.message()));
    }
    return {};
}

} // namespace coreutils::platform
