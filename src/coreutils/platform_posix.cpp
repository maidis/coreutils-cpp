// platform_posix.cpp — POSIX (Linux & macOS) native system implementations.
#if !defined(_WIN32)

#include "coreutils/platform.hpp"
#include "coreutils/io.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <format>
#include <fstream>
#include <grp.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#if defined(__APPLE__)
#  include <crt_externs.h>
#  include <sys/clonefile.h>
#  include <sys/mount.h>
#  include <sys/sysctl.h>
#  include <utmpx.h>
#elif defined(__linux__)
#  include <mntent.h>
#  include <sched.h>
#  include <sys/sysinfo.h>
#  include <sys/sysmacros.h>
#  include <sys/xattr.h>
#  include <utmpx.h>
   extern char** environ;
#else
   extern char** environ;
#endif

namespace coreutils::platform {

std::expected<FileStat, std::string> stat_file(const std::filesystem::path& path, bool follow_symlinks) {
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
}

std::expected<void, std::string>
set_permissions(const std::filesystem::path& path, std::uint32_t mode, bool follow_symlinks) {
    const int rc = follow_symlinks
        ? ::chmod(path.c_str(), static_cast<mode_t>(mode & 07777U))
        : ::fchmodat(AT_FDCWD, path.c_str(), static_cast<mode_t>(mode & 07777U), AT_SYMLINK_NOFOLLOW);
    if (rc != 0) {
        return std::unexpected(std::format("changing permissions of '{}': {}", path.string(), io::errno_message(errno)));
    }
    return {};
}

std::expected<void, std::string>
set_file_times(const std::filesystem::path& path,
               std::optional<TimeSpec> atime,
               std::optional<TimeSpec> mtime,
               bool follow_symlinks) {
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
}

std::uint32_t get_umask() noexcept {
    mode_t m = ::umask(0);
    ::umask(m);
    return static_cast<std::uint32_t>(m);
}

bool is_hidden(const std::filesystem::path& path) noexcept {
    auto name = path.filename().string();
    return !name.empty() && name[0] == '.';
}

std::uint32_t current_uid() noexcept  { return static_cast<std::uint32_t>(::getuid()); }
std::uint32_t current_euid() noexcept { return static_cast<std::uint32_t>(::geteuid()); }
std::uint32_t current_gid() noexcept  { return static_cast<std::uint32_t>(::getgid()); }
std::uint32_t current_egid() noexcept { return static_cast<std::uint32_t>(::getegid()); }

std::string current_username() {
    if (auto info = lookup_user_by_uid(current_euid())) return info->name;
    if (auto env = get_env_var("USER")) return *env;
    return std::to_string(current_euid());
}

std::optional<std::string> current_login_name() {
    if (const char* login = ::getlogin()) return std::string(login);
    if (auto env = get_env_var("LOGNAME")) return *env;
    return std::nullopt;
}

std::optional<UserInfo> lookup_user_by_uid(std::uint32_t uid) {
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
}

std::optional<UserInfo> lookup_user_by_name(std::string_view name) {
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
}

std::optional<GroupInfo> lookup_group_by_gid(std::uint32_t gid) {
    struct group* gr = ::getgrgid(static_cast<gid_t>(gid));
    if (!gr) return std::nullopt;
    GroupInfo out{.gid = static_cast<std::uint32_t>(gr->gr_gid), .name = gr->gr_name ? gr->gr_name : "", .members = {}};
    if (gr->gr_mem) {
        for (char** m = gr->gr_mem; *m; ++m) out.members.emplace_back(*m);
    }
    return out;
}

std::optional<GroupInfo> lookup_group_by_name(std::string_view name) {
    std::string copy(name);
    struct group* gr = ::getgrnam(copy.c_str());
    if (!gr) return std::nullopt;
    GroupInfo out{.gid = static_cast<std::uint32_t>(gr->gr_gid), .name = gr->gr_name ? gr->gr_name : "", .members = {}};
    if (gr->gr_mem) {
        for (char** m = gr->gr_mem; *m; ++m) out.members.emplace_back(*m);
    }
    return out;
}

std::vector<std::uint32_t> user_groups(std::optional<std::string_view> username) {
    std::vector<std::uint32_t> result;
    if (!username) {
        int ngroups = ::getgroups(0, nullptr);
        if (ngroups > 0) {
            std::vector<gid_t> gids(static_cast<std::size_t>(ngroups));
            ngroups = ::getgroups(ngroups, gids.data());
            for (int i = 0; i < ngroups; ++i) result.push_back(static_cast<std::uint32_t>(gids[static_cast<std::size_t>(i)]));
        }
        const std::uint32_t egid = current_egid();
        if (std::ranges::find(result, egid) == result.end()) result.insert(result.begin(), egid);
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
    for (int i = 0; i < ngroups; ++i) result.push_back(static_cast<std::uint32_t>(gids[static_cast<std::size_t>(i)]));
#else
    int ngroups = 64;
    std::vector<gid_t> gids(static_cast<std::size_t>(ngroups));
    if (::getgrouplist(u->name.c_str(), static_cast<gid_t>(u->gid), gids.data(), &ngroups) == -1) {
        gids.resize(static_cast<std::size_t>(ngroups));
        ::getgrouplist(u->name.c_str(), static_cast<gid_t>(u->gid), gids.data(), &ngroups);
    }
    for (int i = 0; i < ngroups; ++i) result.push_back(static_cast<std::uint32_t>(gids[static_cast<std::size_t>(i)]));
#endif
    return result;
}

std::expected<void, std::string>
change_owner(const std::filesystem::path& path,
             std::optional<std::uint32_t> uid,
             std::optional<std::uint32_t> gid,
             bool follow_symlinks) {
    const uid_t u = uid ? static_cast<uid_t>(*uid) : static_cast<uid_t>(-1);
    const gid_t g = gid ? static_cast<gid_t>(*gid) : static_cast<gid_t>(-1);
    const int rc = follow_symlinks ? ::chown(path.c_str(), u, g) : ::lchown(path.c_str(), u, g);
    if (rc != 0) {
        return std::unexpected(std::format("changing ownership of '{}': {}", path.string(), io::errno_message(errno)));
    }
    return {};
}

bool is_tty(int fd) noexcept { return ::isatty(fd) != 0; }

std::optional<std::string> tty_name(int fd) {
    const char* name = ::ttyname(fd);
    return name ? std::optional<std::string>(name) : std::nullopt;
}

int terminal_width(int fallback) noexcept {
    if (auto cols = get_env_var("COLUMNS")) {
        int v = 0;
        auto [ptr, ec] = std::from_chars(cols->data(), cols->data() + cols->size(), v);
        if (ec == std::errc{} && ptr == cols->data() + cols->size() && v > 0) return v;
    }
    struct winsize ws{};
    if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) {
        return static_cast<int>(ws.ws_col);
    }
    return fallback;
}

SystemInfo get_system_info() {
    SystemInfo info{};
    struct utsname u{};
    if (::uname(&u) == 0) {
        info.sysname = u.sysname;
        info.nodename = u.nodename;
        info.release = u.release;
        info.version = u.version;
        info.machine = u.machine;
    }
#if defined(__linux__)
    info.os_name = "GNU/Linux";
#elif defined(__APPLE__)
    info.os_name = "Darwin";
#else
    info.os_name = info.sysname;
#endif
    return info;
}

std::expected<std::string, std::string> get_hostname() {
    char buf[256]{};
    if (::gethostname(buf, sizeof(buf) - 1) != 0) {
        return std::unexpected(io::errno_message(errno));
    }
    buf[sizeof(buf) - 1] = '\0';
    return std::string(buf);
}

std::expected<void, std::string> set_hostname(std::string_view name) {
    if (get_env_var("COREUTILS_TEST_SANDBOX") == "1") {
        return std::unexpected("refused: modifying host system hostname is blocked under COREUTILS_TEST_SANDBOX");
    }
    if (::sethostname(name.data(), static_cast<int>(name.size())) != 0) {
        return std::unexpected(std::format("cannot set name to '{}': {}", name, io::errno_message(errno)));
    }
    return {};
}

std::uint32_t get_hostid() {
    return static_cast<std::uint32_t>(::gethostid() & 0xFFFFFFFFUL);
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
#endif
    long n = ::sysconf(all_installed ? _SC_NPROCESSORS_CONF : _SC_NPROCESSORS_ONLN);
    if (n > 0) return static_cast<std::size_t>(n);
    const unsigned hc = std::thread::hardware_concurrency();
    return hc > 0 ? static_cast<std::size_t>(hc) : 1;
}

std::expected<UptimeInfo, std::string> get_uptime_info() {
    UptimeInfo out{};
#if defined(__APPLE__)
    struct timeval boottime{};
    std::size_t sz = sizeof(boottime);
    int mib[2] = {CTL_KERN, KERN_BOOTTIME};
    if (::sysctl(mib, 2, &boottime, &sz, nullptr, 0) == 0) {
        out.uptime_seconds = static_cast<std::int64_t>(std::time(nullptr) - boottime.tv_sec);
    }
#elif defined(__linux__)
    struct sysinfo si{};
    if (::sysinfo(&si) == 0) out.uptime_seconds = static_cast<std::int64_t>(si.uptime);
#endif
    if (::getloadavg(out.load_avg, 3) == 3) out.has_load_avg = true;
    auto sessions = get_login_sessions();
    out.logged_in_users = static_cast<std::size_t>(std::ranges::count_if(sessions, [](const LoginSession& s) {
        return s.is_user_process;
    }));
    return out;
}

std::vector<LoginSession> get_login_sessions() {
    std::vector<LoginSession> sessions;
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
    return sessions;
}

std::expected<std::vector<MountInfo>, std::string> get_mounts() {
    std::vector<MountInfo> mounts;
#if defined(__APPLE__)
    struct statfs* buf = nullptr;
    const int count = ::getmntinfo(&buf, MNT_NOWAIT);
    if (count < 0) return std::unexpected(io::errno_message(errno));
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
#if defined(__APPLE__)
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

std::expected<void, std::string> send_signal(std::int64_t pid, int sig) {
    if (get_env_var("COREUTILS_TEST_SANDBOX") == "1" && pid <= 1) {
        return std::unexpected(std::format("refused: signaling PID {} is blocked under COREUTILS_TEST_SANDBOX", pid));
    }
    if (::kill(static_cast<pid_t>(pid), sig) != 0) {
        return std::unexpected(std::format("sending signal to {} failed: {}", pid, io::errno_message(errno)));
    }
    return {};
}

std::expected<int, std::string>
exec_command(const std::vector<std::string>& argv,
             const std::optional<std::vector<std::string>>& custom_env) {
    if (argv.empty()) return std::unexpected("missing command");
    std::vector<char*> c_argv;
    c_argv.reserve(argv.size() + 1);
    for (const auto& a : argv) c_argv.push_back(const_cast<char*>(a.c_str()));
    c_argv.push_back(nullptr);

    if (custom_env) {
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
}

std::expected<SpawnResult, std::string>
run_with_timeout(const std::vector<std::string>& argv,
                 double timeout_seconds,
                 int term_signal,
                 double kill_after_seconds,
                 bool foreground) {
    if (argv.empty()) return std::unexpected("missing command");
    pid_t pid = ::fork();
    if (pid < 0) return std::unexpected(std::format("fork failed: {}", io::errno_message(errno)));
    if (pid == 0) {
        if (!foreground) ::setpgid(0, 0);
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
            if (WIFEXITED(status)) res.exit_code = WEXITSTATUS(status);
            else if (WIFSIGNALED(status)) {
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
            if (std::chrono::duration<double>(now - term_time).count() >= kill_after_seconds) {
                sent_kill = true;
                if (!foreground) ::kill(-pid, SIGKILL);
                else ::kill(pid, SIGKILL);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

std::vector<std::pair<std::string, std::string>> get_environment() {
    std::vector<std::pair<std::string, std::string>> out;
#if defined(__APPLE__)
    char** envp = *_NSGetEnviron();
#else
    char** envp = environ;
#endif
    if (envp) {
        for (char** e = envp; *e; ++e) {
            std::string_view sv(*e);
            auto eq = sv.find('=');
            if (eq != std::string_view::npos) {
                out.emplace_back(std::string(sv.substr(0, eq)), std::string(sv.substr(eq + 1)));
            }
        }
    }
    return out;
}

bool set_env_var(std::string_view name, std::string_view value) {
    std::string k(name), v(value);
    return ::setenv(k.c_str(), v.c_str(), 1) == 0;
}

bool unset_env_var(std::string_view name) {
    std::string k(name);
    return ::unsetenv(k.c_str()) == 0;
}

std::expected<void, std::string> create_fifo(const std::filesystem::path& path, std::uint32_t mode) {
    if (::mkfifo(path.c_str(), static_cast<mode_t>(mode)) != 0) {
        return std::unexpected(std::format("cannot create fifo '{}': {}", path.string(), io::errno_message(errno)));
    }
    return {};
}

std::expected<void, std::string>
create_node(const std::filesystem::path& path, char type, std::uint32_t mode, std::uint32_t major_dev, std::uint32_t minor_dev) {
    if (type == 'p') return create_fifo(path, mode);
    mode_t m = static_cast<mode_t>(mode);
    if (type == 'b') m |= S_IFBLK;
    else if (type == 'c' || type == 'u') m |= S_IFCHR;
    else return std::unexpected(std::format("invalid node type '{}'", type));

    const dev_t dev = makedev(major_dev, minor_dev);
    if (::mknod(path.c_str(), m, dev) != 0) {
        return std::unexpected(std::format("cannot create special file '{}': {}", path.string(), io::errno_message(errno)));
    }
    return {};
}

std::expected<void, std::string> change_root(const std::filesystem::path& new_root) {
    if (get_env_var("COREUTILS_TEST_SANDBOX") == "1") {
        return std::unexpected("refused: chroot is blocked under COREUTILS_TEST_SANDBOX");
    }
    if (::chroot(new_root.c_str()) != 0) {
        return std::unexpected(std::format("cannot change root directory to '{}': {}", new_root.string(), io::errno_message(errno)));
    }
    if (::chdir("/") != 0) {
        return std::unexpected(std::format("cannot chdir to root directory: {}", io::errno_message(errno)));
    }
    return {};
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
    if (!f) return std::unexpected("SELinux is not enabled on this system");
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
    errno = 0;
    const int cur = ::getpriority(PRIO_PROCESS, 0);
    if (cur == -1 && errno != 0) return std::unexpected(io::errno_message(errno));
    const int target = std::clamp(cur + increment, -20, 19);
    if (::setpriority(PRIO_PROCESS, 0, target) != 0) {
        return std::unexpected(std::format("cannot set niceness: {}", io::errno_message(errno)));
    }
    return target;
}

int get_niceness() noexcept {
    errno = 0;
    const int cur = ::getpriority(PRIO_PROCESS, 0);
    return (cur == -1 && errno != 0) ? 0 : cur;
}

std::expected<void, std::string> ignore_sighup() noexcept {
    if (std::signal(SIGHUP, SIG_IGN) == SIG_ERR) {
        return std::unexpected("failed to ignore SIGHUP");
    }
    return {};
}

bool sync_file(std::FILE* fp) noexcept {
    if (!fp) return false;
    std::fflush(fp);
    return ::fsync(fileno(fp)) == 0;
}

std::expected<void, std::string>
fast_copy_file(const std::filesystem::path& src, const std::filesystem::path& dst, bool overwrite) {
#if defined(__APPLE__)
    // APFS copy-on-write zero-copy clone when destination does not yet exist
    if (!overwrite) {
        if (::clonefile(src.c_str(), dst.c_str(), 0) == 0) {
            (void)::utimensat(AT_FDCWD, dst.c_str(), nullptr, 0);
            return {};
        }
    } else {
        std::error_code ec;
        if (!std::filesystem::exists(dst, ec) && ::clonefile(src.c_str(), dst.c_str(), 0) == 0) {
            (void)::utimensat(AT_FDCWD, dst.c_str(), nullptr, 0);
            return {};
        }
    }
#endif
    const int in_fd = ::open(src.c_str(), O_RDONLY);
    if (in_fd < 0) return std::unexpected(std::format("cannot open '{}' for reading: {}", src.string(), io::errno_message(errno)));

    struct stat st{};
    mode_t mode = 0666;
    if (::fstat(in_fd, &st) == 0) mode = st.st_mode & 0777;

    const int flags = O_WRONLY | O_CREAT | (overwrite ? O_TRUNC : O_EXCL);
    const int out_fd = ::open(dst.c_str(), flags, mode);
    if (out_fd < 0) {
        const int err = errno;
        ::close(in_fd);
        return std::unexpected(std::format("cannot create regular file '{}': {}", dst.string(), io::errno_message(err)));
    }

#if defined(__linux__)
    // Try Linux kernel zero-copy copy_file_range first
    bool fallback_needed = false;
    while (true) {
        const ssize_t copied = ::copy_file_range(in_fd, nullptr, out_fd, nullptr, 1024 * 1024, 0);
        if (copied == 0) {
            ::close(in_fd);
            ::close(out_fd);
            return {};
        }
        if (copied < 0) {
            if (errno == EINTR) continue;
            if (errno == EXDEV || errno == ENOSYS || errno == EINVAL || errno == EOPNOTSUPP) {
                fallback_needed = true;
                break;
            }
            const int err = errno;
            ::close(in_fd);
            ::close(out_fd);
            return std::unexpected(std::format("copying '{}' to '{}': {}", src.string(), dst.string(), io::errno_message(err)));
        }
    }
    if (!fallback_needed) {
        ::close(in_fd);
        ::close(out_fd);
        return {};
    }
#endif

    // Portable 64 KiB buffered fallback
    std::array<char, io::kBufferSize> buf{};
    while (true) {
        const ssize_t n = ::read(in_fd, buf.data(), buf.size());
        if (n == 0) break;
        if (n < 0) {
            if (errno == EINTR) continue;
            const int err = errno;
            ::close(in_fd);
            ::close(out_fd);
            return std::unexpected(std::format("error reading '{}': {}", src.string(), io::errno_message(err)));
        }
        ssize_t off = 0;
        while (off < n) {
            const ssize_t w = ::write(out_fd, buf.data() + off, static_cast<std::size_t>(n - off));
            if (w < 0) {
                if (errno == EINTR) continue;
                const int err = errno;
                ::close(in_fd);
                ::close(out_fd);
                return std::unexpected(std::format("error writing '{}': {}", dst.string(), io::errno_message(err)));
            }
            off += w;
        }
    }

    ::close(in_fd);
    if (::close(out_fd) != 0) {
        return std::unexpected(std::format("error closing '{}': {}", dst.string(), io::errno_message(errno)));
    }
    return {};
}

void sync_filesystems() noexcept {
    if (get_env_var("COREUTILS_TEST_SANDBOX") == "1") return;
    ::sync();
}

std::expected<void, std::string>
sync_path(const std::filesystem::path& path, bool data_only, bool file_system) {
    int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
    if (fd < 0 && errno == EACCES) {
        fd = ::open(path.c_str(), O_WRONLY | O_NONBLOCK);
    }
    if (fd < 0) {
        return std::unexpected(std::format("error opening '{}': {}", path.string(), io::errno_message(errno)));
    }
    int rc = 0;
#if defined(__linux__)
    if (file_system) {
        rc = ::syncfs(fd);
    } else if (data_only) {
        rc = ::fdatasync(fd);
    } else {
        rc = ::fsync(fd);
    }
#else
    (void)data_only;
    (void)file_system;
    rc = ::fsync(fd);
#endif
    const int err = errno;
    ::close(fd);
    if (rc != 0) {
        return std::unexpected(std::format("error syncing '{}': {}", path.string(), io::errno_message(err)));
    }
    return {};
}

} // namespace coreutils::platform
#endif // !defined(_WIN32)
