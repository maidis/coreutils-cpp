/**
 * @file fold.cpp
 * @brief Modern C++26 implementation of GNU `fold` (wrap each input line to fit in specified width).
 *
 * Key C++26 & Systems Concepts Demonstrated:
 *  - Accurate terminal column tracking for `\b` (backspace), `\r` (carriage return), and `\t`
 *    (8-column tab stops), alongside `-b/--bytes` raw byte counting.
 *  - Space-aware word-boundary breaking (`-s/--spaces`) with exact column recomputation on carry-over
 *    fragments so subsequent tabs align accurately on the new wrapped line.
 *  - Buffered 64 KiB streaming I/O with legacy `-WIDTH` short-option support.
 *
 * Algorithm Design:
 *  Each character updates the tentative column via `adjust_column(col, ch, count_bytes)`. Whenever
 *  adding `ch` would exceed `width`, we either split after the rightmost blank (`' '` or `'\t'`) in
 *  the current line buffer (when `-s` is enabled) or hard-break before `ch`, then carry any trailing
 *  segment onto the next output line.
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <format>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "fold";

struct Options {
    bool count_bytes = false;
    bool break_spaces = false;
    std::uint64_t width = 80;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Wrap input lines in each FILE, writing to standard output.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -b, --bytes         count bytes rather than columns");
    std::println("  -s, --spaces        break at spaces");
    std::println("  -w, --width=WIDTH   use WIDTH columns instead of 80");
    std::println("      --help          display this help and exit");
    std::println("      --version       output version information and exit");
}

[[nodiscard]] constexpr std::uint64_t
adjust_column(std::uint64_t col, char c, bool count_bytes) noexcept {
    if (count_bytes) {
        return col + 1;
    }
    if (c == '\b') {
        return col > 0 ? col - 1 : 0;
    }
    if (c == '\r') {
        return 0;
    }
    if (c == '\t') {
        return col + (8 - (col % 8));
    }
    return col + 1;
}

[[nodiscard]] constexpr std::uint64_t
measure_columns(std::string_view s, bool count_bytes) noexcept {
    if (count_bytes) return s.size();
    std::uint64_t col = 0;
    for (char c : s) {
        col = adjust_column(col, c, false);
    }
    return col;
}

/// Preprocess legacy `-40` width syntax into `-w40` before `--`.
[[nodiscard]] std::vector<std::string> preprocess_args(int argc, char* argv[]) {
    std::vector<std::string> out;
    bool after_dd = false;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (after_dd) {
            out.emplace_back(arg);
            continue;
        }
        if (arg == "--") {
            after_dd = true;
            out.emplace_back(arg);
            continue;
        }
        if (arg.size() >= 2 && arg[0] == '-' && arg[1] >= '0' && arg[1] <= '9') {
            out.push_back("-w" + std::string(arg.substr(1)));
            continue;
        }
        out.emplace_back(arg);
    }
    return out;
}

[[nodiscard]] std::expected<void, std::string> fold_file(std::string_view path, const Options& opts) {
    auto fp = coreutils::io::open_input(path, true);
    if (!fp) return std::unexpected(fp.error());

    std::array<char, coreutils::io::kBufferSize> in_buf{};
    std::string line_buf;
    line_buf.reserve(static_cast<std::size_t>(std::min<std::uint64_t>(opts.width * 2, 4096)));
    std::string out_buf;
    out_buf.reserve(coreutils::io::kBufferSize + 256);

    std::uint64_t col = 0;

    auto flush_out = [&]() -> std::expected<void, std::string> {
        if (out_buf.size() >= coreutils::io::kBufferSize) {
            if (auto w = coreutils::io::write_all(stdout, out_buf); !w) {
                return std::unexpected(std::format("write error: {}", w.error()));
            }
            out_buf.clear();
        }
        return {};
    };

    while (true) {
        const std::size_t n = std::fread(in_buf.data(), 1, in_buf.size(), fp->get());
        for (std::size_t i = 0; i < n; ++i) {
            const char c = in_buf[i];
            if (c == '\n') {
                out_buf.append(line_buf);
                out_buf.push_back('\n');
                line_buf.clear();
                col = 0;
                if (auto w = flush_out(); !w) return w;
                continue;
            }

            // Re-evaluate after potential break(s)
            while (true) {
                const std::uint64_t next_col = adjust_column(col, c, opts.count_bytes);
                if (next_col <= opts.width) {
                    line_buf.push_back(c);
                    col = next_col;
                    break;
                }

                // Overflow: if current line is empty (e.g., tab wider than width), accept the char
                if (line_buf.empty()) {
                    line_buf.push_back(c);
                    col = next_col;
                    break;
                }

                if (opts.break_spaces) {
                    // Find rightmost blank (' ' or '\t') in line_buf
                    std::size_t split_pos = std::string::npos;
                    for (std::size_t k = line_buf.size(); k-- > 0;) {
                        if (line_buf[k] == ' ' || line_buf[k] == '\t') {
                            split_pos = k;
                            break;
                        }
                    }
                    if (split_pos != std::string::npos) {
                        out_buf.append(line_buf.data(), split_pos + 1);
                        out_buf.push_back('\n');
                        line_buf.erase(0, split_pos + 1);
                        col = measure_columns(line_buf, opts.count_bytes);
                        if (auto w = flush_out(); !w) return w;
                        continue; // Re-test `c` against remaining carry-over segment
                    }
                }

                // Hard break before `c`
                out_buf.append(line_buf);
                out_buf.push_back('\n');
                line_buf.clear();
                col = 0;
                if (auto w = flush_out(); !w) return w;
            }
        }

        if (n < in_buf.size()) {
            if (std::ferror(fp->get())) {
                return std::unexpected(std::format("{}: {}", path, coreutils::io::errno_message(errno)));
            }
            break;
        }
    }

    if (!line_buf.empty()) {
        out_buf.append(line_buf);
    }
    if (!out_buf.empty()) {
        if (auto w = coreutils::io::write_all(stdout, out_buf); !w) {
            return std::unexpected(std::format("write error: {}", w.error()));
        }
    }
    return {};
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    enum OptId : int {
        kHelp = 256,
        kVersion,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 5> kSpecs = {{
        {'b', "bytes", coreutils::args::ArgRequirement::None, 'b'},
        {'s', "spaces", coreutils::args::ArgRequirement::None, 's'},
        {'w', "width", coreutils::args::ArgRequirement::Required, 'w'},
        {'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        {'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    }};

    auto raw_storage = preprocess_args(argc, argv);
    std::vector<std::string_view> raw_views;
    raw_views.reserve(raw_storage.size());
    for (const auto& s : raw_storage) raw_views.emplace_back(s);

    auto parsed = coreutils::args::parse(raw_views, kSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->has_id(kHelp)) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kVersion)) {
        coreutils::print_version("fold");
        return coreutils::exit_code::kSuccess;
    }

    Options opts;
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'b': opts.count_bytes = true; break;
            case 's': opts.break_spaces = true; break;
            case 'w': {
                auto w = coreutils::parse::parse_uint64(*opt.value);
                if (!w || *w == 0) {
                    coreutils::error_msg(prog, "invalid number of columns: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.width = *w;
                break;
            }
            default: break;
        }
    }

    std::vector<std::string> files = parsed->operands;
    if (files.empty()) {
        files.emplace_back("-");
    }

    int exit_status = coreutils::exit_code::kSuccess;
    for (const auto& path : files) {
        if (auto res = fold_file(path, opts); !res) {
            coreutils::error_msg(prog, "{}", res.error());
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
