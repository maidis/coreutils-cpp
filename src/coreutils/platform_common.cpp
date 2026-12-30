// platform_common.cpp — OS-independent platform utilities shared across POSIX and Win32.
#include "coreutils/platform.hpp"
#include "coreutils/io.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <csignal>
#include <cstdlib>
#include <format>

namespace coreutils::platform {

bool FileStat::is_reg() const noexcept  { return (mode & kModeTypeMask) == kModeReg; }
bool FileStat::is_dir() const noexcept  { return (mode & kModeTypeMask) == kModeDir; }
bool FileStat::is_lnk() const noexcept  { return (mode & kModeTypeMask) == kModeLnk; }
bool FileStat::is_chr() const noexcept  { return (mode & kModeTypeMask) == kModeChr; }
bool FileStat::is_blk() const noexcept  { return (mode & kModeTypeMask) == kModeBlk; }
bool FileStat::is_fifo() const noexcept { return (mode & kModeTypeMask) == kModeFifo; }
bool FileStat::is_sock() const noexcept { return (mode & kModeTypeMask) == kModeSock; }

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

std::optional<std::string> get_env_var(std::string_view name) {
    std::string key(name);
    const char* val = std::getenv(key.c_str());
    if (!val) return std::nullopt;
    return std::string(val);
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

std::expected<void, std::string> truncate_file(const std::filesystem::path& path, std::uint64_t size) {
    std::error_code ec;
    std::filesystem::resize_file(path, size, ec);
    if (ec) {
        return std::unexpected(std::format("cannot truncate '{}' to {} bytes: {}", path.string(), size, ec.message()));
    }
    return {};
}

} // namespace coreutils::platform
