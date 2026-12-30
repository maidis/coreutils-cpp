// head — output the first part of files.
//
// Key C++26 & design highlights:
// - Supports full GNU Coreutils flags including `-c/--bytes=[-]NUM`,
//   `-n/--lines=[-]NUM` (with size suffixes and leading `-` for "all but last"),
//   `-q/--quiet/--silent`, `-v/--verbose`, `-z/--zero-terminated`, and obsolete
//   `-NUM` shorthand.
// - Fast 64 KiB streaming using `std::memchr` for forward line counting,
//   O(1)-memory file-size seeking for `-c -NUM` on regular files, and lazy
//   bounded `std::deque` buffers for `-c -NUM` and `-n -NUM` on pipes/stdin.
// - Cross-platform 64-bit seeking (`_fseeki64`/`_ftelli64` on Windows,
//   `fseeko`/`ftello` on POSIX).

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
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
#include <vector>

namespace {

constexpr std::string_view kUtilName = "head";

enum OptId : int {
    kHelp = 1000,
    kVersion,
};

enum class HeaderMode {
    Auto,
    Never,
    Always,
};

struct HeadOptions {
    bool byte_mode = false;
    bool from_end = false;  // Leading '-' on count: all but last NUM
    std::uint64_t count = 10;
    HeaderMode headers = HeaderMode::Auto;
    char delim = '\n';
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Print the first 10 lines of each FILE to standard output.");
    std::println("With more than one FILE, precede each with a header giving the file name.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -c, --bytes=[-]NUM       print the first NUM bytes of each file;");
    std::println("                             with the leading '-', print all but the last");
    std::println("                             NUM bytes of each file");
    std::println("  -n, --lines=[-]NUM       print the first NUM lines instead of the first 10;");
    std::println("                             with the leading '-', print all but the last");
    std::println("                             NUM lines of each file");
    std::println("  -q, --quiet, --silent    never print headers giving file names");
    std::println("  -v, --verbose            always print headers giving file names");
    std::println("  -z, --zero-terminated    line delimiter is NUL, not newline");
    std::println("      --help               display this help and exit");
    std::println("      --version            output version information and exit");
}

std::optional<std::uint64_t> try_seekable_remaining_size(std::FILE* fp) noexcept {
#if defined(_WIN32)
    const __int64 cur = _ftelli64(fp);
    if (cur < 0) return std::nullopt;
    if (_fseeki64(fp, 0, SEEK_END) != 0) return std::nullopt;
    const __int64 end = _ftelli64(fp);
    if (end < 0 || _fseeki64(fp, cur, SEEK_SET) != 0) return std::nullopt;
    return end >= cur ? static_cast<std::uint64_t>(end - cur) : 0ULL;
#else
    const off_t cur = fseeko(fp, 0, SEEK_CUR) == 0 ? ftello(fp) : -1;
    if (cur < 0) return std::nullopt;
    if (fseeko(fp, 0, SEEK_END) != 0) return std::nullopt;
    const off_t end = ftello(fp);
    if (end < 0 || fseeko(fp, cur, SEEK_SET) != 0) return std::nullopt;
    return end >= cur ? static_cast<std::uint64_t>(end - cur) : 0ULL;
#endif
}

struct ParsedCount {
    std::uint64_t value = 0;
    bool from_end = false;
};

std::expected<ParsedCount, std::string> parse_head_count(std::string_view s, std::string_view kind) {
    if (s.empty()) {
        return std::unexpected(std::format("invalid number of {}: ''", kind));
    }
    bool neg = false;
    std::string_view rest = s;
    if (rest.front() == '-') {
        neg = true;
        rest.remove_prefix(1);
    } else if (rest.front() == '+') {
        rest.remove_prefix(1);
    }
    auto val = coreutils::parse::parse_size(rest);
    if (!val) {
        return std::unexpected(std::format("invalid number of {}: '{}'", kind, s));
    }
    return ParsedCount{.value = *val, .from_end = neg};
}

// Normalize obsolete GNU syntax like `head -5 file` or `head -20c file` into `-n`/`-c`.
// Carefully avoids rewriting negative values belonging to `-n -5` or `-c -5`.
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
        if (arg == "--bytes" || arg == "--lines") {
            expect_opt_arg = true;
            out.emplace_back(arg);
            continue;
        }
        if (arg.size() >= 2 && arg[0] == '-' && arg[1] != '-' &&
            !std::isdigit(static_cast<unsigned char>(arg[1]))) {
            // Check if this short option bundle ends with an option requiring an argument ('c' or 'n')
            for (std::size_t j = 1; j < arg.size(); ++j) {
                if (arg[j] == 'c' || arg[j] == 'n') {
                    if (j + 1 == arg.size()) {
                        expect_opt_arg = true;
                    }
                    break;
                }
            }
            out.emplace_back(arg);
            continue;
        }
        if (arg.size() >= 2 && arg[0] == '-' && std::isdigit(static_cast<unsigned char>(arg[1]))) {
            std::size_t pos = 1;
            while (pos < arg.size() && std::isdigit(static_cast<unsigned char>(arg[pos]))) {
                ++pos;
            }
            std::string num(arg.substr(1, pos - 1));
            bool bytes = false;
            std::string extra_flags;
            while (pos < arg.size()) {
                const char c = arg[pos++];
                if (c == 'c') {
                    bytes = true;
                } else if (c == 'l') {
                    bytes = false;
                } else if (c == 'b' || c == 'k' || c == 'K' || c == 'm' || c == 'M') {
                    num.push_back(c == 'm' ? 'M' : c);
                } else if (c == 'q' || c == 'v' || c == 'z') {
                    extra_flags.push_back(c);
                } else {
                    // Leave untouched so standard parser reports an error
                    num.clear();
                    break;
                }
            }
            if (!num.empty()) {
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

bool copy_all(std::FILE* fp, std::string_view prog, std::string_view display_name) {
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

bool head_bytes_first(std::FILE* fp, std::uint64_t count, std::string_view prog, std::string_view display_name) {
    std::array<std::byte, coreutils::io::kBufferSize> buf{};
    std::uint64_t remaining = count;
    while (remaining > 0) {
        const std::size_t to_read = static_cast<std::size_t>(std::min<std::uint64_t>(remaining, buf.size()));
        const std::size_t n = std::fread(buf.data(), 1, to_read, fp);
        if (n > 0) {
            auto w = coreutils::io::write_all(stdout, std::span<const std::byte>(buf.data(), n));
            if (!w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return false;
            }
            remaining -= n;
        }
        if (n < to_read) {
            if (std::ferror(fp)) {
                coreutils::error_msg(prog, "error reading '{}': {}", display_name, coreutils::io::errno_message(errno));
                return false;
            }
            break;
        }
    }
    return true;
}

bool head_bytes_elide(std::FILE* fp, std::uint64_t elide, std::string_view prog, std::string_view display_name) {
    if (elide == 0) {
        return copy_all(fp, prog, display_name);
    }

    if (auto rem_size = try_seekable_remaining_size(fp)) {
        const std::uint64_t to_emit = (*rem_size > elide) ? (*rem_size - elide) : 0ULL;
        return head_bytes_first(fp, to_emit, prog, display_name);
    }

    // Streaming fallback: lazily grown chunked queue holding at least `elide` trailing bytes.
    std::deque<std::string> chunks;
    std::uint64_t buffered_bytes = 0;
    std::array<char, coreutils::io::kBufferSize> buf{};

    while (true) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), fp);
        if (n > 0) {
            chunks.emplace_back(buf.data(), n);
            buffered_bytes += n;

            while (buffered_bytes > elide && !chunks.empty()) {
                const std::uint64_t excess = buffered_bytes - elide;
                auto& front = chunks.front();
                if (front.size() <= excess) {
                    auto w = coreutils::io::write_all(stdout, front);
                    if (!w) {
                        coreutils::error_msg(prog, "write error: {}", w.error());
                        return false;
                    }
                    buffered_bytes -= front.size();
                    chunks.pop_front();
                } else {
                    const std::size_t emit_len = static_cast<std::size_t>(excess);
                    auto w = coreutils::io::write_all(stdout, std::string_view(front.data(), emit_len));
                    if (!w) {
                        coreutils::error_msg(prog, "write error: {}", w.error());
                        return false;
                    }
                    front.erase(0, emit_len);
                    buffered_bytes -= emit_len;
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
    return true;
}

bool head_lines_first(std::FILE* fp, std::uint64_t count, char delim, std::string_view prog, std::string_view display_name) {
    if (count == 0) return true;

    std::array<char, coreutils::io::kBufferSize> buf{};
    std::uint64_t remaining = count;

    while (remaining > 0) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), fp);
        if (n > 0) {
            std::size_t pos = 0;
            std::size_t emit_end = n;
            while (pos < n && remaining > 0) {
                const void* found = std::memchr(buf.data() + pos, static_cast<unsigned char>(delim), n - pos);
                if (!found) break;
                const std::size_t idx = static_cast<std::size_t>(static_cast<const char*>(found) - buf.data());
                --remaining;
                pos = idx + 1;
                if (remaining == 0) {
                    emit_end = pos;
                }
            }

            auto w = coreutils::io::write_all(stdout, std::string_view(buf.data(), emit_end));
            if (!w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return false;
            }
            if (remaining == 0) {
                return true;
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

bool head_lines_elide(std::FILE* fp, std::uint64_t elide, char delim, std::string_view prog, std::string_view display_name) {
    if (elide == 0) {
        return copy_all(fp, prog, display_name);
    }

    std::deque<std::string> ring;
    std::string current;
    std::array<char, coreutils::io::kBufferSize> buf{};

    auto push_record = [&](std::string&& rec) -> bool {
        ring.push_back(std::move(rec));
        if (ring.size() > elide) {
            auto w = coreutils::io::write_all(stdout, ring.front());
            ring.pop_front();
            if (!w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return false;
            }
        }
        return true;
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
            if (!push_record(std::move(current))) {
                return false;
            }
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
        if (!push_record(std::move(current))) {
            return false;
        }
    }
    return true;
}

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
        coreutils::args::OptionSpec{'n', "lines", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'q', "quiet", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'\0', "silent", coreutils::args::ArgRequirement::None, 'q'},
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

    HeadOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kVersion:
                coreutils::print_version(kUtilName);
                return coreutils::exit_code::kSuccess;
            case 'c': {
                auto cnt = parse_head_count(*opt.value, "bytes");
                if (!cnt) {
                    coreutils::error_msg(prog, "{}", cnt.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.byte_mode = true;
                opts.count = cnt->value;
                opts.from_end = cnt->from_end;
                break;
            }
            case 'n': {
                auto cnt = parse_head_count(*opt.value, "lines");
                if (!cnt) {
                    coreutils::error_msg(prog, "{}", cnt.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.byte_mode = false;
                opts.count = cnt->value;
                opts.from_end = cnt->from_end;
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
    int status = coreutils::exit_code::kSuccess;

    for (const auto& file : files) {
        const std::string_view display_name = (file == "-") ? std::string_view("standard input") : std::string_view(file);

        if (file != "-" && coreutils::io::is_directory_path(file)) {
            coreutils::error_msg(prog, "error reading '{}': Is a directory", display_name);
            status = coreutils::exit_code::kFailure;
            continue;
        }

        auto fp = coreutils::io::open_input(file, true);
        if (!fp) {
            coreutils::error_msg(prog, "cannot open '{}' for reading: {}", display_name,
                                 fp.error().substr(fp.error().find(": ") != std::string::npos
                                                       ? fp.error().find(": ") + 2
                                                       : 0));
            status = coreutils::exit_code::kFailure;
            continue;
        }

        if (print_headers) {
            const std::string hdr = std::format("{}==> {} <==\n", first_header ? "" : "\n", display_name);
            first_header = false;
            auto w = coreutils::io::write_all(stdout, hdr);
            if (!w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return coreutils::exit_code::kFailure;
            }
        }

        bool ok = false;
        if (opts.byte_mode) {
            ok = opts.from_end ? head_bytes_elide(fp->get(), opts.count, prog, display_name)
                               : head_bytes_first(fp->get(), opts.count, prog, display_name);
        } else {
            ok = opts.from_end ? head_lines_elide(fp->get(), opts.count, opts.delim, prog, display_name)
                               : head_lines_first(fp->get(), opts.count, opts.delim, prog, display_name);
        }

        if (!ok) {
            status = coreutils::exit_code::kFailure;
        }
    }

    if (std::fflush(stdout) != 0) {
        coreutils::error_msg(prog, "write error: {}", coreutils::io::errno_message(errno));
        return coreutils::exit_code::kFailure;
    }

    return status;
}
