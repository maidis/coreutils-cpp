#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace coreutils::platform {

/// Portable file metadata mirroring POSIX struct stat with Win32 fallbacks.
struct FileStat {
    std::uint64_t dev = 0;
    std::uint64_t ino = 0;
    std::uint32_t mode = 0;      ///< File type bits + 12 permission bits (POSIX layout)
    std::uint64_t nlink = 1;
    std::uint32_t uid = 0;
    std::uint32_t gid = 0;
    std::uint64_t rdev = 0;
    std::uint64_t size = 0;
    std::uint64_t blksize = 4096;
    std::uint64_t blocks = 0;    ///< 512-byte blocks allocated
    std::int64_t atime_sec = 0;
    std::int32_t atime_nsec = 0;
    std::int64_t mtime_sec = 0;
    std::int32_t mtime_nsec = 0;
    std::int64_t ctime_sec = 0;
    std::int32_t ctime_nsec = 0;
    std::int64_t btime_sec = 0;  ///< Birth/creation time (0 if unavailable)
    std::int32_t btime_nsec = 0;

    [[nodiscard]] bool is_reg() const noexcept;
    [[nodiscard]] bool is_dir() const noexcept;
    [[nodiscard]] bool is_lnk() const noexcept;
    [[nodiscard]] bool is_chr() const noexcept;
    [[nodiscard]] bool is_blk() const noexcept;
    [[nodiscard]] bool is_fifo() const noexcept;
    [[nodiscard]] bool is_sock() const noexcept;
};

/// POSIX-compatible file type & permission bit constants (available on Windows too).
inline constexpr std::uint32_t kModeTypeMask = 0170000;
inline constexpr std::uint32_t kModeFifo     = 0010000;
inline constexpr std::uint32_t kModeChr      = 0020000;
inline constexpr std::uint32_t kModeDir      = 0040000;
inline constexpr std::uint32_t kModeBlk      = 0060000;
inline constexpr std::uint32_t kModeReg      = 0100000;
inline constexpr std::uint32_t kModeLnk      = 0120000;
inline constexpr std::uint32_t kModeSock     = 0140000;

inline constexpr std::uint32_t kModeSetUid   = 04000;
inline constexpr std::uint32_t kModeSetGid   = 02000;
inline constexpr std::uint32_t kModeSticky   = 01000;

/// Portable stat / lstat.
[[nodiscard]] std::expected<FileStat, std::string>
stat_file(const std::filesystem::path& path, bool follow_symlinks = true);

/// Format POSIX permission bits as 10-char string (e.g. "-rwxr-xr-x", "drwxrwxrwt").
[[nodiscard]] std::string format_mode_string(std::uint32_t mode);

/// Set file permissions (chmod).
[[nodiscard]] std::expected<void, std::string>
set_permissions(const std::filesystem::path& path, std::uint32_t mode, bool follow_symlinks = true);

/// Set file timestamps (atime & mtime in seconds + nanoseconds). Pass nullopt to leave unchanged.
struct TimeSpec {
    std::int64_t sec = 0;
    std::int32_t nsec = 0;
};

[[nodiscard]] std::expected<void, std::string>
set_file_times(const std::filesystem::path& path,
               std::optional<TimeSpec> atime,
               std::optional<TimeSpec> mtime,
               bool follow_symlinks = true);

/// Get current umask safely without permanently altering it.
[[nodiscard]] std::uint32_t get_umask() noexcept;

/// Check whether a file is hidden (dotfile on POSIX, FILE_ATTRIBUTE_HIDDEN on Windows).
[[nodiscard]] bool is_hidden(const std::filesystem::path& path) noexcept;

/// User & Group identity information.
struct UserInfo {
    std::uint32_t uid = 0;
    std::uint32_t gid = 0;
    std::string name;
    std::string gecos;
    std::string home;
    std::string shell;
};

struct GroupInfo {
    std::uint32_t gid = 0;
    std::string name;
    std::vector<std::string> members;
};

[[nodiscard]] std::uint32_t current_uid() noexcept;
[[nodiscard]] std::uint32_t current_euid() noexcept;
[[nodiscard]] std::uint32_t current_gid() noexcept;
[[nodiscard]] std::uint32_t current_egid() noexcept;
[[nodiscard]] std::string current_username();
[[nodiscard]] std::optional<std::string> current_login_name();
[[nodiscard]] std::optional<UserInfo> lookup_user_by_uid(std::uint32_t uid);
[[nodiscard]] std::optional<UserInfo> lookup_user_by_name(std::string_view name);
[[nodiscard]] std::optional<GroupInfo> lookup_group_by_gid(std::uint32_t gid);
[[nodiscard]] std::optional<GroupInfo> lookup_group_by_name(std::string_view name);
[[nodiscard]] std::vector<std::uint32_t> user_groups(std::optional<std::string_view> username = std::nullopt);

/// Change file owner and/or group (chown / chgrp). Pass nullopt to keep unchanged.
[[nodiscard]] std::expected<void, std::string>
change_owner(const std::filesystem::path& path,
             std::optional<std::uint32_t> uid,
             std::optional<std::uint32_t> gid,
             bool follow_symlinks = true);

/// Terminal helpers.
[[nodiscard]] bool is_tty(int fd) noexcept;
[[nodiscard]] std::optional<std::string> tty_name(int fd);
[[nodiscard]] int terminal_width(int fallback = 80) noexcept;

/// System information (uname, hostname, hostid, nproc, uptime).
struct SystemInfo {
    std::string sysname;   ///< Kernel name (e.g., Linux, Darwin, Windows)
    std::string nodename;  ///< Network node hostname
    std::string release;   ///< Kernel release
    std::string version;   ///< Kernel version
    std::string machine;   ///< Hardware architecture (e.g., x86_64, arm64)
    std::string os_name;   ///< Operating system (e.g., GNU/Linux, macOS, Windows)
};

[[nodiscard]] SystemInfo get_system_info();
[[nodiscard]] std::expected<std::string, std::string> get_hostname();
[[nodiscard]] std::expected<void, std::string> set_hostname(std::string_view name);
[[nodiscard]] std::uint32_t get_hostid();
[[nodiscard]] std::size_t available_processors(bool all_installed = false);

struct UptimeInfo {
    std::int64_t uptime_seconds = 0;
    std::size_t logged_in_users = 0;
    double load_avg[3] = {0.0, 0.0, 0.0};
    bool has_load_avg = false;
};

[[nodiscard]] std::expected<UptimeInfo, std::string> get_uptime_info();

/// Logged-in user session record (used by who / pinky / uptime).
struct LoginSession {
    std::string user;
    std::string line;       ///< Terminal line (e.g., pts/0, console)
    std::string host;       ///< Remote host
    std::int64_t login_time = 0;
    std::int64_t pid = 0;
    bool is_user_process = true;
    bool is_boot = false;
    std::string runlevel;
};

[[nodiscard]] std::vector<LoginSession> get_login_sessions();

/// Filesystem mount & space usage info (used by df).
struct MountInfo {
    std::string filesystem;
    std::string fs_type;
    std::string mount_point;
    std::uint64_t total_bytes = 0;
    std::uint64_t used_bytes = 0;
    std::uint64_t available_bytes = 0;
    std::uint64_t total_inodes = 0;
    std::uint64_t used_inodes = 0;
    std::uint64_t free_inodes = 0;
};

[[nodiscard]] std::expected<std::vector<MountInfo>, std::string> get_mounts();
[[nodiscard]] std::expected<MountInfo, std::string> get_mount_for_path(const std::filesystem::path& path);

/// Signal handling & process helpers (used by kill, timeout, nice, nohup, env, chroot).
[[nodiscard]] std::optional<int> signal_from_name(std::string_view name);
[[nodiscard]] std::optional<std::string_view> signal_to_name(int sig);
[[nodiscard]] std::vector<std::pair<int, std::string_view>> all_signals();
[[nodiscard]] std::expected<void, std::string> send_signal(std::int64_t pid, int sig);

/// Execute a command replacing the current process on POSIX (or spawning + waiting on Windows).
/// Returns exit code on Windows or error message if exec fails.
[[nodiscard]] std::expected<int, std::string>
exec_command(const std::vector<std::string>& argv,
             const std::optional<std::vector<std::string>>& custom_env = std::nullopt);

/// Spawn a child process, optionally wait with timeout in seconds, and return its exit code.
struct SpawnResult {
    int exit_code = 0;
    bool timed_out = false;
    int terminating_signal = 0;
};

[[nodiscard]] std::expected<SpawnResult, std::string>
run_with_timeout(const std::vector<std::string>& argv,
                 double timeout_seconds,
                 int term_signal,
                 double kill_after_seconds,
                 bool foreground);

/// Environment variables snapshot.
[[nodiscard]] std::vector<std::pair<std::string, std::string>> get_environment();
[[nodiscard]] std::optional<std::string> get_env_var(std::string_view name);
[[nodiscard]] bool set_env_var(std::string_view name, std::string_view value);
[[nodiscard]] bool unset_env_var(std::string_view name);

/// Special filesystem node creation (mkfifo / mknod / link / symlink / chroot).
[[nodiscard]] std::expected<void, std::string> create_fifo(const std::filesystem::path& path, std::uint32_t mode);
[[nodiscard]] std::expected<void, std::string> create_node(const std::filesystem::path& path, char type, std::uint32_t mode, std::uint32_t major_dev, std::uint32_t minor_dev);
[[nodiscard]] std::expected<void, std::string> create_hard_link(const std::filesystem::path& target, const std::filesystem::path& link_path);
[[nodiscard]] std::expected<void, std::string> create_sym_link(const std::filesystem::path& target, const std::filesystem::path& link_path);
[[nodiscard]] std::expected<void, std::string> change_root(const std::filesystem::path& new_root);

/// SELinux security context helpers (native xattr / procfs on Linux; clean diagnostic on macOS/Windows).
[[nodiscard]] std::expected<std::string, std::string> get_security_context(const std::filesystem::path& path, bool follow_symlinks = true);
[[nodiscard]] std::expected<void, std::string> set_security_context(const std::filesystem::path& path, std::string_view context, bool follow_symlinks = true);
[[nodiscard]] std::expected<std::string, std::string> get_current_process_context();

/// Adjust current process scheduling priority (nice).
[[nodiscard]] std::expected<int, std::string> adjust_niceness(int increment);
[[nodiscard]] int get_niceness() noexcept;

/// Ignore SIGHUP and redirect stdio as required by nohup.
[[nodiscard]] std::expected<void, std::string> ignore_sighup() noexcept;

/// Read a single file's extended sync (fsync) for dd/shred.
[[nodiscard]] bool sync_file(std::FILE* fp) noexcept;

/// Truncate a file to exact byte size.
[[nodiscard]] std::expected<void, std::string> truncate_file(const std::filesystem::path& path, std::uint64_t size);

/// Fast OS-accelerated regular file copy (macOS clonefile, Linux copy_file_range, Windows CopyFileExW,
/// with clean 64 KiB buffered fallback).
[[nodiscard]] std::expected<void, std::string>
fast_copy_file(const std::filesystem::path& src, const std::filesystem::path& dst, bool overwrite = true);

/// Flush all kernel filesystem buffers (sync(2) on POSIX; no-op success on Windows).
void sync_filesystems() noexcept;

/// Flush a single file descriptor / file data (fsync / fdatasync / syncfs / FlushFileBuffers).
[[nodiscard]] std::expected<void, std::string>
sync_path(const std::filesystem::path& path, bool data_only = false, bool file_system = false);

} // namespace coreutils::platform
