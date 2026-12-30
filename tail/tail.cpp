// tail — output the last part of files.
//
// Key C++26 & design highlights:
// - Supports `-c/--bytes=[+]NUM`, `-n/--lines=[+]NUM`, `-f/--follow[=name|descriptor]`,
//   `-F` (`--follow=name --retry`), `--retry`, `-s/--sleep-interval=N`, `--pid=PID`,
//   `-q/--quiet/--silent`, `-v/--verbose`, `-z/--zero-terminated`, and obsolete
//   `-NUM` / `+NUM` shorthands.
// - Fast O(output) backward-block seeking for regular seekable files (64 KiB
//   blocks scanned from EOF) and lazy O(N) ring buffers for non-seekable pipes/stdin.
// - Full follow loop handling file growth, truncation detection, name-based
//   rotation/appearance (`-F`), PID monitoring, and clean SIGINT/SIGTERM exit.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <expected>
#include <format>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#include <windows.h>
#else
#include <signal.h>
#include <sys/stat.h>
#endif

namespace {

constexpr std::string_view kUtilName = "tail";

enum OptId : int {
    kHelp = 1000,
    kVersion,
    kRetry,
    kPid,
};

enum class HeaderMode {
    Auto,
    Never,
    Always,
};

enum class FollowMode {
    None,
    Descriptor,
    Name,
};

struct TailOptions {
    bool byte_mode = false;
    bool from_start = false;  // Leading '+' means start at Nth byte/line (1-based)
    std::uint64_t count = 10;
    FollowMode follow = FollowMode::None;
    bool retry = false;
    double sleep_interval = 1.0;
    std::optional<std::int64_t> pid = std::nullopt;
    HeaderMode headers = HeaderMode::Auto;
    char delim = '\n';
};

volatile std::sig_atomic_t g_stop_requested = 0;

void handle_signal(int) noexcept {
    g_stop_requested = 1;
}

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Print the last 10 lines of each FILE to standard output.");
    std::println("With more than one FILE, precede each with a header giving the file name.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -c, --bytes=[+]NUM       output the last NUM bytes; or use -c +NUM to");
    std::println("                             output starting with byte NUM of each file");
    std::println("  -f, --follow[={{name|descriptor}}]");
    std::println("                           output appended data as the file grows");
    std::println("  -F                       same as --follow=name --retry");
    std::println("  -n, --lines=[+]NUM       output the last NUM lines, instead of the last 10;");
    std::println("                             or use -n +NUM to skip NUM-1 lines at the start");
    std::println("      --pid=PID            with -f, terminate after process ID, PID dies");
    std::println("  -q, --quiet, --silent    never output headers giving file names");
    std::println("      --retry              keep trying to open a file if it is inaccessible");
    std::println("  -s, --sleep-interval=N   with -f, sleep for approximately N seconds");
    std::println("                             (default 1.0) between iterations");
    std::println("  -v, --verbose            always output headers giving file names");
    std::println("  -z, --zero-terminated    line delimiter is NUL, not newline");
    std::println("      --help               display this help and exit");
    std::println("      --version            output version information and exit");
}

bool seek_abs(std::FILE* fp, std::uint64_t pos) noexcept {
#if defined(_WIN32)
    return _fseeki64(fp, static_cast<__int64>(pos), SEEK_SET) == 0;
#else
    return fseeko(fp, static_cast<off_t>(pos), SEEK_SET) == 0;
#endif
}

std::optional<std::uint64_t> tell_pos(std::FILE* fp) noexcept {
#if defined(_WIN32)
    const __int64 p = _ftelli64(fp);
    return p >= 0 ? std::optional<std::uint64_t>(static_cast<std::uint64_t>(p)) : std::nullopt;
#else
    const off_t p = ftello(fp);
    return p >= 0 ? std::optional<std::uint64_t>(static_cast<std::uint64_t>(p)) : std::nullopt;
#endif
}

std::optional<std::uint64_t> seekable_file_size(std::FILE* fp) noexcept {
    // Only seek on actual regular disk files (on Windows MSVCRT, _fseeki64 succeeds on pipes!)
#if defined(_WIN32)
    const int fd = _fileno(fp);
    if (fd < 0) return std::nullopt;
    const HANDLE h = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
    if (h == INVALID_HANDLE_VALUE || GetFileType(h) != FILE_TYPE_DISK) {
        return std::nullopt;
    }
#else
    struct stat st{};
    const int fd = fileno(fp);
    if (fd < 0 || ::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        return std::nullopt;
    }
#endif
    const auto cur = tell_pos(fp);
    if (!cur) return std::nullopt;
#if defined(_WIN32)
    if (_fseeki64(fp, 0, SEEK_END) != 0) return std::nullopt;
#else
    if (fseeko(fp, 0, SEEK_END) != 0) return std::nullopt;
#endif
    const auto end = tell_pos(fp);
    (void)seek_abs(fp, *cur);
    return end;
}

bool is_pid_alive(std::int64_t pid) noexcept {
    if (pid <= 0) return false;
#if defined(_WIN32)
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!h) return GetLastError() == ERROR_ACCESS_DENIED;
    const DWORD wait_res = WaitForSingleObject(h, 0);
    CloseHandle(h);
    return wait_res == WAIT_TIMEOUT;
#else
    if (kill(static_cast<pid_t>(pid), 0) == 0) return true;
    return errno == EPERM;
#endif
}

struct ParsedCount {
    std::uint64_t value = 0;
    bool from_start = false;
};

std::expected<ParsedCount, std::string> parse_tail_count(std::string_view s, std::string_view kind) {
    if (s.empty()) {
        return std::unexpected(std::format("invalid number of {}: ''", kind));
    }
    bool from_start = false;
    std::string_view rest = s;
    if (rest.front() == '+') {
        from_start = true;
        rest.remove_prefix(1);
    } else if (rest.front() == '-') {
        rest.remove_prefix(1);
    }
    auto val = coreutils::parse::parse_size(rest);
    if (!val) {
        return std::unexpected(std::format("invalid number of {}: '{}'", kind, s));
    }
    return ParsedCount{.value = *val, .from_start = from_start};
}

// Normalize obsolete GNU syntax: `tail -5 file`, `tail +3 file`, `tail -10f file`.
// Carefully avoids rewriting values belonging to `-n +3`, `-c -5`, `-s 1`, `--pid 123`, etc.
std::vector<std::string> normalize_obsolete_args(int argc, char* argv[]) {
    std::vector<std::string> out;
    bool end_opts = false;
    bool expect_opt_arg = false;

    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (end_opts || expect_opt_arg) {
            out.emplace_back(arg);
            expect_opt_arg = false;
            continue;
        }
        if (arg == "--") {
            end_opts = true;
            out.emplace_back(arg);
            continue;
        }
        if (arg == "--bytes" || arg == "--lines" || arg == "--sleep-interval" || arg == "--pid") {
            expect_opt_arg = true;
            out.emplace_back(arg);
            continue;
        }
        if (arg.size() >= 2 && arg[0] == '-' && arg[1] != '-' &&
            !std::isdigit(static_cast<unsigned char>(arg[1]))) {
            for (std::size_t j = 1; j < arg.size(); ++j) {
                if (arg[j] == 'c' || arg[j] == 'n' || arg[j] == 's') {
                    if (j + 1 == arg.size()) {
                        expect_opt_arg = true;
                    }
                    break;
                }
            }
            out.emplace_back(arg);
            continue;
        }
        const bool is_obsolete_minus = (arg.size() >= 2 && arg[0] == '-' && std::isdigit(static_cast<unsigned char>(arg[1])));
        const bool is_obsolete_plus = (arg.size() >= 2 && arg[0] == '+' && std::isdigit(static_cast<unsigned char>(arg[1])));
        if (is_obsolete_minus || is_obsolete_plus) {
            std::size_t pos = 1;
            while (pos < arg.size() && std::isdigit(static_cast<unsigned char>(arg[pos]))) {
                ++pos;
            }
            std::string num;
            if (is_obsolete_plus) num.push_back('+');
            num.append(arg.substr(1, pos - 1));
            bool bytes = false;
            std::string extra_flags;
            bool ok = true;
            while (pos < arg.size()) {
                const char c = arg[pos++];
                if (c == 'c') {
                    bytes = true;
                } else if (c == 'l') {
                    bytes = false;
                } else if (c == 'b' || c == 'k' || c == 'K' || c == 'm' || c == 'M') {
                    num.push_back(c == 'm' ? 'M' : c);
                } else if (c == 'f' || c == 'q' || c == 'v' || c == 'z') {
                    extra_flags.push_back(c);
                } else {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                out.emplace_back(bytes ? "-c" : "-n");
                out.push_back(std::move(num));
                for (char f : extra_flags) {
                    out.push_back(std::string("-") + f);
                }
                continue;
            }
        }
        out.emplace_back(arg);
    }
    return out;
}

bool stream_to_eof(std::FILE* fp, std::string_view prog, std::string_view display_name) {
    std::array<std::byte, coreutils::io::kBufferSize> buf{};
    while (true) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), fp);
        if (n > 0) {
            auto w = coreutils::io::write_all(stdout, std::span<const std::byte>(buf.data(), n));
            if (!w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return false;
            }
        }
        if (n < buf.size()) {
            if (std::ferror(fp)) {
                coreutils::error_msg(prog, "error reading '{}': {}", display_name, coreutils::io::errno_message(errno));
                return false;
            }
            break;
        }
    }
    return true;
}

bool tail_bytes_from_start(std::FILE* fp, std::uint64_t start_1based, std::string_view prog, std::string_view display_name) {
    const std::uint64_t skip = (start_1based > 1) ? (start_1based - 1) : 0ULL;
    if (skip > 0) {
        if (auto sz = seekable_file_size(fp)) {
            if (skip >= *sz) {
                (void)seek_abs(fp, *sz);
                return true;
            }
            if (seek_abs(fp, skip)) {
                return stream_to_eof(fp, prog, display_name);
            }
        }

        // Non-seekable skip
        std::array<std::byte, coreutils::io::kBufferSize> buf{};
        std::uint64_t left = skip;
        while (left > 0) {
            const std::size_t to_read = static_cast<std::size_t>(std::min<std::uint64_t>(left, buf.size()));
            const std::size_t n = std::fread(buf.data(), 1, to_read, fp);
            left -= n;
            if (n < to_read) {
                if (std::ferror(fp)) {
                    coreutils::error_msg(prog, "error reading '{}': {}", display_name, coreutils::io::errno_message(errno));
                    return false;
                }
                return true;
            }
        }
    }
    return stream_to_eof(fp, prog, display_name);
}

bool tail_bytes_from_end(std::FILE* fp, std::uint64_t count, std::string_view prog, std::string_view display_name) {
    if (auto sz = seekable_file_size(fp)) {
        const std::uint64_t start = (*sz > count) ? (*sz - count) : 0ULL;
        if (seek_abs(fp, start)) {
            return stream_to_eof(fp, prog, display_name);
        }
    }

    // Streaming O(N) lazy chunked ring buffer
    std::deque<std::string> chunks;
    std::uint64_t buffered = 0;
    std::array<char, coreutils::io::kBufferSize> buf{};

    while (true) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), fp);
        if (n > 0 && count > 0) {
            chunks.emplace_back(buf.data(), n);
            buffered += n;
            while (buffered > count && !chunks.empty()) {
                const std::uint64_t excess = buffered - count;
                auto& front = chunks.front();
                if (front.size() <= excess) {
                    buffered -= front.size();
                    chunks.pop_front();
                } else {
                    front.erase(0, static_cast<std::size_t>(excess));
                    buffered -= excess;
                }
            }
        }
        if (n < buf.size()) {
            if (std::ferror(fp)) {
                coreutils::error_msg(prog, "error reading '{}': {}", display_name, coreutils::io::errno_message(errno));
                return false;
            }
            break;
        }
    }

    for (const auto& chunk : chunks) {
        auto w = coreutils::io::write_all(stdout, chunk);
        if (!w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return false;
        }
    }
    return true;
}

bool tail_lines_from_start(std::FILE* fp, std::uint64_t start_1based, char delim, std::string_view prog, std::string_view display_name) {
    std::uint64_t to_skip = (start_1based > 1) ? (start_1based - 1) : 0ULL;
    if (to_skip == 0) {
        return stream_to_eof(fp, prog, display_name);
    }

    std::array<char, coreutils::io::kBufferSize> buf{};
    while (true) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), fp);
        if (n > 0) {
            std::size_t pos = 0;
            while (pos < n && to_skip > 0) {
                const void* found = std::memchr(buf.data() + pos, static_cast<unsigned char>(delim), n - pos);
                if (!found) {
                    pos = n;
                    break;
                }
                const std::size_t idx = static_cast<std::size_t>(static_cast<const char*>(found) - buf.data());
                --to_skip;
                pos = idx + 1;
            }
            if (to_skip == 0) {
                if (pos < n) {
                    auto w = coreutils::io::write_all(stdout, std::string_view(buf.data() + pos, n - pos));
                    if (!w) {
                        coreutils::error_msg(prog, "write error: {}", w.error());
                        return false;
                    }
                }
                return stream_to_eof(fp, prog, display_name);
            }
        }
        if (n < buf.size()) {
            if (std::ferror(fp)) {
                coreutils::error_msg(prog, "error reading '{}': {}", display_name, coreutils::io::errno_message(errno));
                return false;
            }
            break;
        }
    }
    return true;
}

bool tail_lines_from_end_seekable(std::FILE* fp,
                                  std::uint64_t file_size,
                                  std::uint64_t count,
                                  char delim,
                                  std::string_view prog,
                                  std::string_view display_name) {
    if (count == 0) {
        (void)seek_abs(fp, file_size);
        return true;
    }
    if (file_size == 0) {
        return true;
    }

    std::array<char, coreutils::io::kBufferSize> buf{};
    std::uint64_t pos = file_size;
    std::uint64_t lines_found = 0;
    bool checked_last_byte = false;
    std::uint64_t start_offset = 0;
    bool found_start = false;

    while (pos > 0 && !found_start) {
        const std::size_t chunk_len = static_cast<std::size_t>(std::min<std::uint64_t>(pos, buf.size()));
        pos -= chunk_len;
        if (!seek_abs(fp, pos)) {
            return false;
        }
        const std::size_t n = std::fread(buf.data(), 1, chunk_len, fp);
        if (n != chunk_len && std::ferror(fp)) {
            coreutils::error_msg(prog, "error reading '{}': {}", display_name, coreutils::io::errno_message(errno));
            return false;
        }

        std::size_t i = n;
        if (!checked_last_byte) {
            checked_last_byte = true;
            if (i > 0 && buf[i - 1] == delim) {
                --i; // Trailing delimiter terminates the final line
            }
        }

        while (i-- > 0) {
            if (buf[i] == delim) {
                ++lines_found;
                if (lines_found == count) {
                    start_offset = pos + i + 1;
                    found_start = true;
                    break;
                }
            }
        }
    }

    if (!seek_abs(fp, found_start ? start_offset : 0ULL)) {
        return false;
    }
    return stream_to_eof(fp, prog, display_name);
}

bool tail_lines_from_end_stream(std::FILE* fp, std::uint64_t count, char delim, std::string_view prog, std::string_view display_name) {
    std::deque<std::string> ring;
    std::string current;
    std::array<char, coreutils::io::kBufferSize> buf{};

    auto push_line = [&](std::string&& line) {
        if (count == 0) return;
        if (ring.size() == count) {
            ring.pop_front();
        }
        ring.push_back(std::move(line));
    };

    while (true) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), fp);
        std::size_t pos = 0;
        while (pos < n) {
            const void* found = std::memchr(buf.data() + pos, static_cast<unsigned char>(delim), n - pos);
            if (!found) {
                current.append(buf.data() + pos, n - pos);
                break;
            }
            const std::size_t idx = static_cast<std::size_t>(static_cast<const char*>(found) - buf.data());
            current.append(buf.data() + pos, idx - pos + 1);
            push_line(std::move(current));
            current.clear();
            pos = idx + 1;
        }
        if (n < buf.size()) {
            if (std::ferror(fp)) {
                coreutils::error_msg(prog, "error reading '{}': {}", display_name, coreutils::io::errno_message(errno));
                return false;
            }
            break;
        }
    }

    if (!current.empty()) {
        push_line(std::move(current));
    }

    for (const auto& line : ring) {
        auto w = coreutils::io::write_all(stdout, line);
        if (!w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return false;
        }
    }
    return true;
}

bool tail_lines_from_end(std::FILE* fp, std::uint64_t count, char delim, std::string_view prog, std::string_view display_name) {
    if (auto sz = seekable_file_size(fp)) {
        return tail_lines_from_end_seekable(fp, *sz, count, delim, prog, display_name);
    }
    return tail_lines_from_end_stream(fp, count, delim, prog, display_name);
}

struct TrackedFile {
    std::string path;
    std::string display_name;
    coreutils::io::UniqueFile fp{nullptr, coreutils::io::FileCloser{false}};
    std::uint64_t offset = 0;
    std::uint64_t dev = 0;
    std::uint64_t ino = 0;
    bool has_stat = false;
    bool reported_missing = false;
};

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kUtilName);

    const auto normalized = normalize_obsolete_args(argc, argv);
    std::vector<std::string_view> arg_views;
    arg_views.reserve(normalized.size());
    for (const auto& s : normalized) {
        arg_views.emplace_back(s);
    }

    constexpr std::array specs = {
        coreutils::args::OptionSpec{'c', "bytes", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'f', "follow", coreutils::args::ArgRequirement::Optional},
        coreutils::args::OptionSpec{'F', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'n', "lines", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'\0', "pid", coreutils::args::ArgRequirement::Required, kPid},
        coreutils::args::OptionSpec{'q', "quiet", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'\0', "silent", coreutils::args::ArgRequirement::None, 'q'},
        coreutils::args::OptionSpec{'\0', "retry", coreutils::args::ArgRequirement::None, kRetry},
        coreutils::args::OptionSpec{'s', "sleep-interval", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'v', "verbose", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'z', "zero-terminated", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        coreutils::args::OptionSpec{'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    };

    auto parsed = coreutils::args::parse(arg_views, specs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    TailOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kVersion:
                coreutils::print_version(kUtilName);
                return coreutils::exit_code::kSuccess;
            case 'c': {
                auto cnt = parse_tail_count(*opt.value, "bytes");
                if (!cnt) {
                    coreutils::error_msg(prog, "{}", cnt.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.byte_mode = true;
                opts.count = cnt->value;
                opts.from_start = cnt->from_start;
                break;
            }
            case 'n': {
                auto cnt = parse_tail_count(*opt.value, "lines");
                if (!cnt) {
                    coreutils::error_msg(prog, "{}", cnt.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.byte_mode = false;
                opts.count = cnt->value;
                opts.from_start = cnt->from_start;
                break;
            }
            case 'f':
                if (!opt.value || *opt.value == "descriptor") {
                    opts.follow = FollowMode::Descriptor;
                } else if (*opt.value == "name") {
                    opts.follow = FollowMode::Name;
                } else {
                    coreutils::error_msg(prog, "invalid argument '{}' for '--follow'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                break;
            case 'F':
                opts.follow = FollowMode::Name;
                opts.retry = true;
                break;
            case kRetry:
                opts.retry = true;
                break;
            case 's': {
                auto sec = coreutils::parse::parse_duration_seconds(*opt.value);
                if (!sec) {
                    coreutils::error_msg(prog, "invalid number of seconds: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.sleep_interval = *sec;
                break;
            }
            case kPid: {
                auto p = coreutils::parse::parse_int64(*opt.value);
                if (!p || *p < 0) {
                    coreutils::error_msg(prog, "invalid PID: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.pid = *p;
                break;
            }
            case 'q':
                opts.headers = HeaderMode::Never;
                break;
            case 'v':
                opts.headers = HeaderMode::Always;
                break;
            case 'z':
                opts.delim = '\0';
                break;
            default:
                break;
        }
    }

    std::vector<std::string> files = std::move(parsed->operands);
    if (files.empty()) {
        files.emplace_back("-");
    }

    const bool print_headers = (opts.headers == HeaderMode::Always) ||
                               (opts.headers == HeaderMode::Auto && files.size() > 1);
    bool first_header = true;
    std::size_t last_printed_index = static_cast<std::size_t>(-1);
    int status = coreutils::exit_code::kSuccess;

    std::vector<TrackedFile> tracked;
    tracked.reserve(files.size());

    for (std::size_t idx = 0; idx < files.size(); ++idx) {
        TrackedFile tf;
        tf.path = files[idx];
        tf.display_name = (tf.path == "-") ? "standard input" : tf.path;

        if (tf.path != "-" && coreutils::io::is_directory_path(tf.path)) {
            coreutils::error_msg(prog, "error reading '{}': Is a directory", tf.display_name);
            status = coreutils::exit_code::kFailure;
            tf.reported_missing = true;
            tracked.push_back(std::move(tf));
            continue;
        }

        auto fp = coreutils::io::open_input(tf.path, true);
        if (!fp) {
            const auto& err = fp.error();
            const std::size_t sep = err.find(": ");
            coreutils::error_msg(prog, "cannot open '{}' for reading: {}", tf.display_name,
                                 sep != std::string::npos ? err.substr(sep + 2) : err);
            status = coreutils::exit_code::kFailure;
            tf.reported_missing = true;
            tracked.push_back(std::move(tf));
            continue;
        }

        tf.fp = std::move(*fp);
        if (tf.path != "-") {
            if (auto st = coreutils::platform::stat_file(tf.path, true)) {
                tf.dev = st->dev;
                tf.ino = st->ino;
                tf.has_stat = true;
            }
        }

        if (print_headers) {
            const std::string hdr = std::format("{}==> {} <==\n", first_header ? "" : "\n", tf.display_name);
            first_header = false;
            last_printed_index = idx;
            auto w = coreutils::io::write_all(stdout, hdr);
            if (!w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return coreutils::exit_code::kFailure;
            }
        }

        bool ok = false;
        if (opts.byte_mode) {
            ok = opts.from_start ? tail_bytes_from_start(tf.fp.get(), opts.count, prog, tf.display_name)
                                 : tail_bytes_from_end(tf.fp.get(), opts.count, prog, tf.display_name);
        } else {
            ok = opts.from_start ? tail_lines_from_start(tf.fp.get(), opts.count, opts.delim, prog, tf.display_name)
                                 : tail_lines_from_end(tf.fp.get(), opts.count, opts.delim, prog, tf.display_name);
        }
        if (!ok) {
            status = coreutils::exit_code::kFailure;
        }

        if (auto p = tell_pos(tf.fp.get())) {
            tf.offset = *p;
        }
        tracked.push_back(std::move(tf));
    }

    (void)std::fflush(stdout);

    if (opts.follow == FollowMode::None) {
        return status;
    }

    // Check if there is at least one file to follow
    bool any_followable = opts.retry;
    for (const auto& tf : tracked) {
        if (tf.fp) {
            any_followable = true;
            break;
        }
    }
    if (!any_followable) {
        return status;
    }

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    std::array<std::byte, coreutils::io::kBufferSize> buf{};
    const auto sleep_dur = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::duration<double>(opts.sleep_interval));

    while (!g_stop_requested) {
        bool read_any = false;

        for (std::size_t idx = 0; idx < tracked.size(); ++idx) {
            auto& tf = tracked[idx];

            // Handle name-based following (rotation / appearance / disappearance)
            if (opts.follow == FollowMode::Name && tf.path != "-") {
                auto st = coreutils::platform::stat_file(tf.path, true);
                if (!st) {
                    if (tf.fp) {
                        coreutils::error_msg(prog, "'{}' has become inaccessible: {}", tf.display_name, st.error());
                        tf.fp.reset();
                        tf.has_stat = false;
                        tf.reported_missing = true;
                    }
                    continue;
                }

                const bool replaced = tf.fp && tf.has_stat && (st->dev != tf.dev || st->ino != tf.ino);
                const bool appeared = !tf.fp;
                if (replaced || appeared) {
                    auto new_fp = coreutils::io::open_input(tf.path, true);
                    if (new_fp) {
                        if (replaced) {
                            coreutils::error_msg(prog, "'{}' has been replaced; following new file", tf.display_name);
                        } else if (tf.reported_missing) {
                            coreutils::error_msg(prog, "'{}' has appeared; following new file", tf.display_name);
                        }
                        tf.fp = std::move(*new_fp);
                        tf.offset = 0;
                        tf.dev = st->dev;
                        tf.ino = st->ino;
                        tf.has_stat = true;
                        tf.reported_missing = false;
                    }
                }
            } else if (!tf.fp && opts.retry && tf.path != "-") {
                auto new_fp = coreutils::io::open_input(tf.path, true);
                if (new_fp) {
                    if (tf.reported_missing) {
                        coreutils::error_msg(prog, "'{}' has appeared; following new file", tf.display_name);
                    }
                    tf.fp = std::move(*new_fp);
                    tf.offset = 0;
                    tf.reported_missing = false;
                }
            }

            if (!tf.fp) continue;

            // Detect truncation on seekable regular files
            if (tf.path != "-") {
                if (auto sz = seekable_file_size(tf.fp.get())) {
                    if (*sz < tf.offset) {
                        coreutils::error_msg(prog, "{}: file truncated", tf.display_name);
                        (void)seek_abs(tf.fp.get(), 0);
                        tf.offset = 0;
                    }
                }
            }

            std::clearerr(tf.fp.get());
            while (true) {
                const std::size_t n = std::fread(buf.data(), 1, buf.size(), tf.fp.get());
                if (n > 0) {
                    read_any = true;
                    if (print_headers && last_printed_index != idx) {
                        const std::string hdr = std::format("{}==> {} <==\n", first_header ? "" : "\n", tf.display_name);
                        first_header = false;
                        last_printed_index = idx;
                        auto hw = coreutils::io::write_all(stdout, hdr);
                        if (!hw) {
                            coreutils::error_msg(prog, "write error: {}", hw.error());
                            return coreutils::exit_code::kFailure;
                        }
                    }
                    auto w = coreutils::io::write_all(stdout, std::span<const std::byte>(buf.data(), n));
                    if (!w) {
                        coreutils::error_msg(prog, "write error: {}", w.error());
                        return coreutils::exit_code::kFailure;
                    }
                    tf.offset += n;
                }
                if (n < buf.size()) {
                    break;
                }
            }
        }

        if (read_any) {
            (void)std::fflush(stdout);
        }

        if (opts.pid && !is_pid_alive(*opts.pid)) {
            break;
        }

        if (!read_any) {
            std::this_thread::sleep_for(sleep_dur);
        }
    }

    (void)std::fflush(stdout);
    return status;
}
