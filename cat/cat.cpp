// cat — concatenate files and print on the standard output.
//
// Key C++26 & design highlights:
// - Uses `coreutils::args::parse` for GNU-compliant short/long option handling.
// - Fast 64 KiB binary pass-through path (`std::array<std::byte, kBufferSize>`)
//   whenever no line-transformation flags are active, avoiding per-byte overhead.
// - Buffered transformation engine supporting `-A/-b/-e/-E/-n/-s/-t/-T/-u/-v`
//   with line-number and blank-squeeze state preserved across multiple files.
// - Cross-platform Windows, Linux, and macOS via `coreutils::io` and guarded
//   POSIX self-cat detection (`fstat`).

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#  if defined(__linux__)
#    include <sys/sendfile.h>
#  endif
#endif

namespace {

constexpr std::string_view kUtilName = "cat";

enum OptId : int {
    kHelp = 1000,
    kVersion,
};

struct CatOptions {
    bool number_nonblank = false;   // -b
    bool show_ends = false;         // -E
    bool number = false;            // -n
    bool squeeze_blank = false;     // -s
    bool show_tabs = false;         // -T
    bool show_nonprinting = false;  // -v

    [[nodiscard]] bool has_transforms() const noexcept {
        return number_nonblank || show_ends || number || squeeze_blank || show_tabs || show_nonprinting;
    }
};

struct TransformState {
    std::uint64_t line_number = 1;
    // 0 = mid-line, 1 = at start of a new line, >= 2 = consecutive blank lines
    int consecutive_newlines = 1;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Concatenate FILE(s) to standard output.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -A, --show-all           equivalent to -vET");
    std::println("  -b, --number-nonblank    number nonempty output lines, overrides -n");
    std::println("  -e                       equivalent to -vE");
    std::println("  -E, --show-ends          display $ at end of each line");
    std::println("  -n, --number             number all output lines");
    std::println("  -s, --squeeze-blank      suppress repeated empty output lines");
    std::println("  -t                       equivalent to -vT");
    std::println("  -T, --show-tabs          display TAB characters as ^I");
    std::println("  -u                       (ignored)");
    std::println("  -v, --show-nonprinting   use ^ and M- notation, except for LFD and TAB");
    std::println("      --help               display this help and exit");
    std::println("      --version            output version information and exit");
}

#if !defined(_WIN32)
bool is_same_regular_file_as_stdout(std::FILE* fp) noexcept {
    struct stat in_st{};
    struct stat out_st{};
    if (fstat(fileno(fp), &in_st) != 0 || fstat(fileno(stdout), &out_st) != 0) {
        return false;
    }
    return S_ISREG(in_st.st_mode) && S_ISREG(out_st.st_mode) &&
           in_st.st_dev == out_st.st_dev && in_st.st_ino == out_st.st_ino &&
           in_st.st_size > 0;
}
#else
bool is_same_regular_file_as_stdout(std::FILE*) noexcept {
    return false;
}
#endif

bool copy_fast(std::FILE* fp, std::string_view prog, std::string_view path) {
#if defined(__linux__)
    // Linux kernel zero-copy sendfile() fast path for regular files
    {
        const int in_fd = ::fileno(fp);
        const int out_fd = ::fileno(stdout);
        struct stat in_st{};
        if (in_fd >= 0 && out_fd >= 0 && ::fstat(in_fd, &in_st) == 0 && S_ISREG(in_st.st_mode)) {
            if (std::fflush(stdout) == 0) {
                bool fell_back = false;
                while (true) {
                    const ssize_t sent = ::sendfile(out_fd, in_fd, nullptr, 1024 * 1024);
                    if (sent == 0) return true;
                    if (sent < 0) {
                        if (errno == EINTR) continue;
                        if (errno == EINVAL || errno == ENOSYS || errno == EOPNOTSUPP || errno == ESPIPE) {
                            fell_back = true;
                            break;
                        }
                        coreutils::error_msg(prog, "write error: {}", coreutils::io::errno_message(errno));
                        return false;
                    }
                }
                if (!fell_back) return true;
            }
        }
    }
#endif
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
                coreutils::error_msg(prog, "{}: {}", path, coreutils::io::errno_message(errno));
                return false;
            }
            break;
        }
    }
    return true;
}

inline void append_line_number(std::string& out, std::uint64_t& line_no) {
    std::format_to(std::back_inserter(out), "{:6}\t", line_no++);
}

inline void append_nonprinting(std::string& out, unsigned char ch) {
    if (ch >= 128) {
        out.append("M-");
        ch -= 128;
    }
    if (ch < 32) {
        out.push_back('^');
        out.push_back(static_cast<char>(ch + 64));
    } else if (ch == 127) {
        out.append("^?");
    } else {
        out.push_back(static_cast<char>(ch));
    }
}

bool copy_transformed(std::FILE* fp,
                      std::string_view prog,
                      std::string_view path,
                      const CatOptions& opts,
                      TransformState& state) {
    std::array<unsigned char, coreutils::io::kBufferSize> in_buf{};
    std::string out_buf;
    out_buf.reserve(coreutils::io::kBufferSize + 1024);

    auto flush_out = [&]() -> bool {
        if (out_buf.empty()) return true;
        auto w = coreutils::io::write_all(stdout, out_buf);
        out_buf.clear();
        if (!w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return false;
        }
        return true;
    };

    while (true) {
        const std::size_t n = std::fread(in_buf.data(), 1, in_buf.size(), fp);
        for (std::size_t i = 0; i < n; ++i) {
            const unsigned char ch = in_buf[i];

            if (ch == '\n') {
                if (state.consecutive_newlines > 0) {
                    // Empty line
                    if (state.consecutive_newlines >= 2 && opts.squeeze_blank) {
                        continue;
                    }
                    ++state.consecutive_newlines;
                    if (opts.number && !opts.number_nonblank) {
                        append_line_number(out_buf, state.line_number);
                    }
                } else {
                    state.consecutive_newlines = 1;
                }
                if (opts.show_ends) {
                    out_buf.push_back('$');
                }
                out_buf.push_back('\n');
            } else {
                if (state.consecutive_newlines > 0) {
                    if (opts.number || opts.number_nonblank) {
                        append_line_number(out_buf, state.line_number);
                    }
                    state.consecutive_newlines = 0;
                }

                if (ch == '\t') {
                    if (opts.show_tabs) {
                        out_buf.append("^I");
                    } else {
                        out_buf.push_back('\t');
                    }
                } else if (opts.show_nonprinting) {
                    append_nonprinting(out_buf, ch);
                } else {
                    out_buf.push_back(static_cast<char>(ch));
                }
            }

            if (out_buf.size() >= coreutils::io::kBufferSize) {
                if (!flush_out()) return false;
            }
        }

        if (n < in_buf.size()) {
            if (std::ferror(fp)) {
                (void)flush_out();
                coreutils::error_msg(prog, "{}: {}", path, coreutils::io::errno_message(errno));
                return false;
            }
            break;
        }
    }

    return flush_out();
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kUtilName);

    constexpr std::array specs = {
        coreutils::args::OptionSpec{'A', "show-all", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'b', "number-nonblank", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'e', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'E', "show-ends", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'n', "number", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'s', "squeeze-blank", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'t', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'T', "show-tabs", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'u', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'v', "show-nonprinting", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        coreutils::args::OptionSpec{'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, specs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    CatOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kVersion:
                coreutils::print_version(kUtilName);
                return coreutils::exit_code::kSuccess;
            case 'A':
                opts.show_nonprinting = true;
                opts.show_ends = true;
                opts.show_tabs = true;
                break;
            case 'b':
                opts.number_nonblank = true;
                opts.number = true;
                break;
            case 'e':
                opts.show_nonprinting = true;
                opts.show_ends = true;
                break;
            case 'E':
                opts.show_ends = true;
                break;
            case 'n':
                opts.number = true;
                break;
            case 's':
                opts.squeeze_blank = true;
                break;
            case 't':
                opts.show_nonprinting = true;
                opts.show_tabs = true;
                break;
            case 'T':
                opts.show_tabs = true;
                break;
            case 'u':
                break; // Ignored per POSIX
            case 'v':
                opts.show_nonprinting = true;
                break;
            default:
                break;
        }
    }

    std::vector<std::string> files = std::move(parsed->operands);
    if (files.empty()) {
        files.emplace_back("-");
    }

    int status = coreutils::exit_code::kSuccess;
    TransformState state{};
    const bool use_transform = opts.has_transforms();

    for (const auto& file : files) {
        if (file != "-" && coreutils::io::is_directory_path(file)) {
            coreutils::error_msg(prog, "{}: Is a directory", file);
            status = coreutils::exit_code::kFailure;
            continue;
        }

        auto fp = coreutils::io::open_input(file, true);
        if (!fp) {
            coreutils::error_msg(prog, "{}", fp.error());
            status = coreutils::exit_code::kFailure;
            continue;
        }

        if (is_same_regular_file_as_stdout(fp->get())) {
            coreutils::error_msg(prog, "{}: input file is output file", file);
            status = coreutils::exit_code::kFailure;
            continue;
        }

        const bool ok = use_transform
                            ? copy_transformed(fp->get(), prog, file, opts, state)
                            : copy_fast(fp->get(), prog, file);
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
