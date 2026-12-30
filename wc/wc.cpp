/**
 * @file wc.cpp
 * @brief Modern C++26 implementation of GNU `wc` (print newline, word, and byte counts).
 *
 * Key C++26 & Systems Concepts Demonstrated:
 *  - High-throughput 64 KiB streaming I/O (`coreutils::io::kBufferSize`) with zero per-line allocations.
 *  - Incremental UTF-8 state-machine decoding across buffer boundaries for accurate `-m` (character count),
 *    Unicode whitespace detection (`-w`), and terminal display width calculation (`-L`).
 *  - Fast O(1) `stat` path for `-c`-only queries on regular files with graceful fallback to streaming.
 *  - GNU-compatible `--files0-from=F`, `--total=auto|always|only|never`, directory diagnostics, and
 *    dynamic column alignment.
 *
 * Algorithm Design:
 *  Each input is processed by a single-pass streaming scanner (`count_stream`) that maintains UTF-8
 *  decoder state, current word-boundary state, and current line display column across 64 KiB chunks.
 *  After collecting counts (or streaming `--files0-from`), column widths are computed following GNU `wc`
 *  alignment rules so multi-file outputs and the `total` summary line align cleanly.
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <format>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "wc";

enum class TotalMode {
    Auto,
    Always,
    Only,
    Never,
};

struct Options {
    bool show_bytes = false;
    bool show_chars = false;
    bool show_lines = false;
    bool show_words = false;
    bool show_max_line_len = false;
    std::optional<std::string> files0_from;
    TotalMode total_mode = TotalMode::Auto;
};

struct Counts {
    std::uint64_t lines = 0;
    std::uint64_t words = 0;
    std::uint64_t chars = 0;
    std::uint64_t bytes = 0;
    std::uint64_t max_line_len = 0;
};

struct FileResult {
    std::string display_name;
    Counts counts;
    bool ok = true;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("  or:  {} [OPTION]... --files0-from=F", prog);
    std::println("Print newline, word, and byte counts for each FILE, and a total line if");
    std::println("more than one FILE is specified.  A word is a nonempty sequence of non white");
    std::println("space delimited by white space characters or by start or end of input.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("The options below may be used to select which counts are printed, always in");
    std::println("the following order: newline, word, character, byte, maximum line length.");
    std::println("  -c, --bytes            print the byte counts");
    std::println("  -m, --chars            print the character counts");
    std::println("  -l, --lines            print the newline counts");
    std::println("      --files0-from=F    read input from the files specified by");
    std::println("                           NUL-terminated names in file F;");
    std::println("                           If F is - then read names from standard input");
    std::println("  -L, --max-line-length  print the maximum display width");
    std::println("  -w, --words            print the word counts");
    std::println("      --total=WHEN       when to print a line with total counts;");
    std::println("                           WHEN can be: auto, always, only, never");
    std::println("      --help             display this help and exit");
    std::println("      --version          output version information and exit");
}

[[nodiscard]] constexpr bool is_ascii_space(unsigned char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

[[nodiscard]] constexpr bool is_unicode_space(char32_t cp) noexcept {
    if (cp < 0x80) {
        return is_ascii_space(static_cast<unsigned char>(cp));
    }
    return cp == 0x0085 || cp == 0x00A0 || cp == 0x1680 ||
           (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 ||
           cp == 0x202F || cp == 0x205F || cp == 0x3000;
}

/// Approximate East Asian & combining character display width for `-L`.
[[nodiscard]] constexpr std::uint64_t codepoint_display_width(char32_t cp) noexcept {
    if (cp == 0) return 0;
    if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) return 0;
    // Common zero-width combining marks and format characters
    if ((cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x1AB0 && cp <= 0x1AFF) ||
        (cp >= 0x1DC0 && cp <= 0x1DFF) || (cp >= 0x20D0 && cp <= 0x20FF) ||
        (cp >= 0xFE20 && cp <= 0xFE2F) || cp == 0x200B || cp == 0x200C ||
        cp == 0x200D || cp == 0xFEFF) {
        return 0;
    }
    // Common East Asian Wide / Fullwidth ranges and emoji blocks
    if ((cp >= 0x1100 && cp <= 0x115F) || cp == 0x2329 || cp == 0x232A ||
        (cp >= 0x2E80 && cp <= 0x303E) || (cp >= 0x3040 && cp <= 0xA4CF) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0xFE10 && cp <= 0xFE19) || (cp >= 0xFE30 && cp <= 0xFE6F) ||
        (cp >= 0xFF00 && cp <= 0xFF60) || (cp >= 0xFFE0 && cp <= 0xFFE6) ||
        (cp >= 0x1F300 && cp <= 0x1F9FF) || (cp >= 0x20000 && cp <= 0x3FFFD)) {
        return 2;
    }
    return 1;
}

/// Incremental UTF-8 decoder that cleanly handles sequences split across 64 KiB read boundaries.
struct Utf8StreamScanner {
    Counts counts;
    bool in_word = false;
    std::uint64_t current_line_pos = 0;

    // UTF-8 multi-byte decode state
    char32_t pending_cp = 0;
    int expected_cont = 0;
    char32_t min_cp = 0;

    void process_codepoint(char32_t cp, bool valid) noexcept {
        ++counts.chars;
        if (cp == U'\n') {
            ++counts.lines;
            counts.max_line_len = std::max(counts.max_line_len, current_line_pos);
            current_line_pos = 0;
            in_word = false;
            return;
        }
        if (cp == U'\r' || cp == U'\f') {
            counts.max_line_len = std::max(counts.max_line_len, current_line_pos);
            current_line_pos = 0;
            in_word = false;
            return;
        }
        if (cp == U'\t') {
            current_line_pos += 8 - (current_line_pos % 8);
            in_word = false;
            return;
        }
        if (cp == U'\v') {
            in_word = false;
            return;
        }

        const bool space = valid && is_unicode_space(cp);
        if (space) {
            in_word = false;
        } else {
            if (!in_word) {
                ++counts.words;
                in_word = true;
            }
        }

        if (valid) {
            current_line_pos += codepoint_display_width(cp);
        }
    }

    void flush_incomplete() noexcept {
        if (expected_cont > 0) {
            // Incomplete sequence at EOF or interrupted by new lead byte:
            // treat as invalid non-whitespace sequence.
            expected_cont = 0;
            pending_cp = 0;
            if (!in_word) {
                ++counts.words;
                in_word = true;
            }
        }
    }

    void feed(std::span<const unsigned char> data) noexcept {
        counts.bytes += data.size();
        for (unsigned char b : data) {
            // Fast path for ASCII when not inside a multi-byte sequence
            if (expected_cont == 0 && b < 0x80) {
                ++counts.chars;
                if (b == '\n') {
                    ++counts.lines;
                    counts.max_line_len = std::max(counts.max_line_len, current_line_pos);
                    current_line_pos = 0;
                    in_word = false;
                } else if (b == '\t') {
                    current_line_pos += 8 - (current_line_pos % 8);
                    in_word = false;
                } else if (b == '\r' || b == '\f') {
                    counts.max_line_len = std::max(counts.max_line_len, current_line_pos);
                    current_line_pos = 0;
                    in_word = false;
                } else if (b == ' ' || b == '\v') {
                    if (b == ' ') ++current_line_pos;
                    in_word = false;
                } else {
                    if (b >= 0x20 && b < 0x7F) {
                        ++current_line_pos;
                    }
                    if (!in_word) {
                        ++counts.words;
                        in_word = true;
                    }
                }
                continue;
            }

            if (expected_cont > 0) {
                if ((b & 0xC0) == 0x80) {
                    pending_cp = (pending_cp << 6) | static_cast<char32_t>(b & 0x3F);
                    --expected_cont;
                    if (expected_cont == 0) {
                        const bool valid = (pending_cp >= min_cp) &&
                                           (pending_cp <= 0x10FFFF) &&
                                           !(pending_cp >= 0xD800 && pending_cp <= 0xDFFF);
                        process_codepoint(pending_cp, valid);
                    }
                    continue;
                }
                // Broken sequence: flush previous incomplete sequence and reprocess `b`
                flush_incomplete();
                if (b < 0x80) {
                    process_codepoint(static_cast<char32_t>(b), true);
                    continue;
                }
            }

            // Start of a multi-byte UTF-8 sequence
            if ((b & 0xE0) == 0xC0) {
                pending_cp = static_cast<char32_t>(b & 0x1F);
                expected_cont = 1;
                min_cp = 0x80;
            } else if ((b & 0xF0) == 0xE0) {
                pending_cp = static_cast<char32_t>(b & 0x0F);
                expected_cont = 2;
                min_cp = 0x800;
            } else if ((b & 0xF8) == 0xF0) {
                pending_cp = static_cast<char32_t>(b & 0x07);
                expected_cont = 3;
                min_cp = 0x10000;
            } else {
                // Stray continuation or invalid UTF-8 lead byte
                if (!in_word) {
                    ++counts.words;
                    in_word = true;
                }
            }
        }
    }

    Counts finalize() noexcept {
        flush_incomplete();
        counts.max_line_len = std::max(counts.max_line_len, current_line_pos);
        return counts;
    }
};

/// Fast path when only byte count or line count is needed (no UTF-8 decoding required).
[[nodiscard]] std::expected<Counts, std::string> count_stream(std::FILE* fp, const Options& opts) {
    std::array<unsigned char, coreutils::io::kBufferSize> buf{};
    const bool simple_lines_bytes =
        !opts.show_chars && !opts.show_words && !opts.show_max_line_len;

    if (simple_lines_bytes) {
        Counts c;
        while (true) {
            const std::size_t n = std::fread(buf.data(), 1, buf.size(), fp);
            if (n > 0) {
                c.bytes += n;
                if (opts.show_lines) {
                    c.lines += static_cast<std::uint64_t>(
                        std::count(buf.data(), buf.data() + n, static_cast<unsigned char>('\n')));
                }
            }
            if (n < buf.size()) {
                if (std::ferror(fp)) {
                    return std::unexpected(coreutils::io::errno_message(errno));
                }
                break;
            }
        }
        return c;
    }

    Utf8StreamScanner scanner;
    while (true) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), fp);
        if (n > 0) {
            scanner.feed(std::span<const unsigned char>(buf.data(), n));
        }
        if (n < buf.size()) {
            if (std::ferror(fp)) {
                return std::unexpected(coreutils::io::errno_message(errno));
            }
            break;
        }
    }
    return scanner.finalize();
}

[[nodiscard]] std::expected<Counts, std::string>
count_file(std::string_view path, const Options& opts, std::string_view prog, bool& is_dir_err) {
    is_dir_err = false;
    if (path != "-") {
        if (coreutils::io::is_directory_path(path)) {
            coreutils::error_msg(prog, "{}: Is a directory", path);
            is_dir_err = true;
            return Counts{};
        }
        // O(1) stat optimization when only -c/--bytes is requested on a regular file.
        if (opts.show_bytes && !opts.show_lines && !opts.show_words &&
            !opts.show_chars && !opts.show_max_line_len) {
            if (auto st = coreutils::platform::stat_file(path, true); st && st->is_reg()) {
                Counts c;
                c.bytes = st->size;
                return c;
            }
        }
    }

    auto fp = coreutils::io::open_input(path, true);
    if (!fp) {
        return std::unexpected(fp.error());
    }
    auto res = count_stream(fp->get(), opts);
    if (!res) {
        return std::unexpected(std::format("{}: {}", path, res.error()));
    }
    return *res;
}

[[nodiscard]] int num_digits(std::uint64_t value) noexcept {
    int digits = 1;
    while (value >= 10) {
        value /= 10;
        ++digits;
    }
    return digits;
}

[[nodiscard]] int active_column_count(const Options& opts) noexcept {
    return static_cast<int>(opts.show_lines) +
           static_cast<int>(opts.show_words) +
           static_cast<int>(opts.show_chars) +
           static_cast<int>(opts.show_bytes) +
           static_cast<int>(opts.show_max_line_len);
}

void print_counts_row(const Counts& c, const Options& opts, int width, std::optional<std::string_view> name) {
    std::string line;
    line.reserve(64);
    auto append_col = [&](std::uint64_t val) {
        if (!line.empty()) line.push_back(' ');
        if (width > 1) {
            line += std::format("{:>{}}", val, width);
        } else {
            line += std::format("{}", val);
        }
    };

    if (opts.show_lines) append_col(c.lines);
    if (opts.show_words) append_col(c.words);
    if (opts.show_chars) append_col(c.chars);
    if (opts.show_bytes) append_col(c.bytes);
    if (opts.show_max_line_len) append_col(c.max_line_len);

    if (name && !name->empty()) {
        line.push_back(' ');
        line += *name;
    }
    std::println("{}", line);
}

/// Read NUL-separated file paths from `--files0-from=F`.
[[nodiscard]] std::expected<std::vector<std::string>, std::string>
read_files0_list(std::string_view path, std::string_view prog) {
    auto fp = coreutils::io::open_input(path, true);
    if (!fp) {
        return std::unexpected(std::format("cannot open '{}' for reading: {}", path, fp.error()));
    }
    std::vector<std::string> files;
    std::string record;
    std::size_t idx = 0;
    while (true) {
        auto has = coreutils::io::read_record(fp->get(), record, '\0');
        if (!has) {
            return std::unexpected(std::format("{}: read error: {}", path, has.error()));
        }
        if (!*has) break;
        ++idx;
        if (!record.empty() && record.back() == '\0') {
            record.pop_back();
        }
        if (record.empty()) {
            coreutils::error_msg(prog, "{}:{}: invalid zero-length file name", path, idx);
            continue;
        }
        files.push_back(record);
    }
    return files;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, false);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    enum OptId : int {
        kHelp = 256,
        kVersion,
        kFiles0From,
        kTotal,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 9> kSpecs = {{
        {'c', "bytes", coreutils::args::ArgRequirement::None, 'c'},
        {'m', "chars", coreutils::args::ArgRequirement::None, 'm'},
        {'l', "lines", coreutils::args::ArgRequirement::None, 'l'},
        {'L', "max-line-length", coreutils::args::ArgRequirement::None, 'L'},
        {'w', "words", coreutils::args::ArgRequirement::None, 'w'},
        {'\0', "files0-from", coreutils::args::ArgRequirement::Required, kFiles0From},
        {'\0', "total", coreutils::args::ArgRequirement::Required, kTotal},
        {'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        {'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    }};

    auto parsed = coreutils::args::parse(argc, argv, kSpecs);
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
        coreutils::print_version("wc");
        return coreutils::exit_code::kSuccess;
    }

    Options opts;
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'c': opts.show_bytes = true; break;
            case 'm': opts.show_chars = true; break;
            case 'l': opts.show_lines = true; break;
            case 'L': opts.show_max_line_len = true; break;
            case 'w': opts.show_words = true; break;
            case kFiles0From: opts.files0_from = opt.value; break;
            case kTotal: {
                const std::string_view v = opt.value ? std::string_view(*opt.value) : std::string_view{};
                if (v == "auto") opts.total_mode = TotalMode::Auto;
                else if (v == "always") opts.total_mode = TotalMode::Always;
                else if (v == "only") opts.total_mode = TotalMode::Only;
                else if (v == "never") opts.total_mode = TotalMode::Never;
                else {
                    coreutils::error_msg(prog, "invalid argument '{}' for '--total'", v);
                    coreutils::print_try_help(prog);
                    return coreutils::exit_code::kFailure;
                }
                break;
            }
            default: break;
        }
    }

    if (!opts.show_bytes && !opts.show_chars && !opts.show_lines &&
        !opts.show_words && !opts.show_max_line_len) {
        opts.show_lines = true;
        opts.show_words = true;
        opts.show_bytes = true;
    }

    std::vector<std::string> files = parsed->operands;
    bool implicit_stdin = false;

    if (opts.files0_from) {
        if (!files.empty()) {
            coreutils::error_msg(prog, "extra operand '{}'", files.front());
            std::println(stderr, "file operands cannot be combined with --files0-from");
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        auto list = read_files0_list(*opts.files0_from, prog);
        if (!list) {
            coreutils::error_msg(prog, "{}", list.error());
            return coreutils::exit_code::kFailure;
        }
        files = std::move(*list);
    } else if (files.empty()) {
        implicit_stdin = true;
        files.emplace_back("-");
    }

    int exit_status = coreutils::exit_code::kSuccess;
    Counts total{};
    std::vector<FileResult> results;
    results.reserve(files.size());

    bool has_non_regular = implicit_stdin;
    for (const auto& path : files) {
        if (path == "-") {
            has_non_regular = true;
        } else if (auto st = coreutils::platform::stat_file(path, true); !st || !st->is_reg()) {
            has_non_regular = true;
        }

        bool is_dir_err = false;
        auto cnt = count_file(path, opts, prog, is_dir_err);
        if (!cnt) {
            coreutils::error_msg(prog, "{}", cnt.error());
            exit_status = coreutils::exit_code::kFailure;
            continue;
        }
        if (is_dir_err) {
            exit_status = coreutils::exit_code::kFailure;
        }

        total.lines += cnt->lines;
        total.words += cnt->words;
        total.chars += cnt->chars;
        total.bytes += cnt->bytes;
        total.max_line_len = std::max(total.max_line_len, cnt->max_line_len);

        results.push_back(FileResult{
            .display_name = implicit_stdin ? std::string{} : path,
            .counts = *cnt,
            .ok = !is_dir_err,
        });
    }

    const int ncols = active_column_count(opts);
    const bool print_total = (opts.total_mode == TotalMode::Always) ||
                             (opts.total_mode == TotalMode::Only) ||
                             (opts.total_mode == TotalMode::Auto && files.size() > 1);

    // Compute GNU-style column width
    int col_width = 1;
    if (opts.total_mode == TotalMode::Only) {
        col_width = 1;
    } else if (ncols == 1 && !print_total && files.size() <= 1) {
        col_width = 1;
    } else {
        std::uint64_t max_val = 0;
        if (opts.show_lines) max_val = std::max(max_val, total.lines);
        if (opts.show_words) max_val = std::max(max_val, total.words);
        if (opts.show_chars) max_val = std::max(max_val, total.chars);
        if (opts.show_bytes) max_val = std::max(max_val, total.bytes);
        if (opts.show_max_line_len) max_val = std::max(max_val, total.max_line_len);
        col_width = num_digits(max_val);
        if (has_non_regular && (ncols > 1 || print_total)) {
            col_width = std::max(col_width, 7);
        }
    }

    if (opts.total_mode != TotalMode::Only) {
        for (const auto& r : results) {
            std::optional<std::string_view> label =
                r.display_name.empty() ? std::nullopt : std::optional<std::string_view>(r.display_name);
            print_counts_row(r.counts, opts, col_width, label);
        }
    }

    if (print_total) {
        if (opts.total_mode == TotalMode::Only) {
            print_counts_row(total, opts, 1, std::nullopt);
        } else {
            print_counts_row(total, opts, col_width, std::string_view("total"));
        }
    }

    return exit_status;
}
