// ============================================================================
// csplit - split a file into sections determined by context lines
// ============================================================================
//
// Utility overview:
//   Splits an input file (or stdin) into context-delimited output files named
//   xx00, xx01, ... (customizable via -f, -n, -b). Supports line-number splits
//   (INTEGER), regular-expression splits (/REGEXP/[OFFSET]), skip patterns
//   (%REGEXP%[OFFSET]), finite repetition ({INTEGER}), and unbounded
//   repetition ({*}), with automatic rollback cleanup on failure unless -k is
//   given.
//
// Key C++26 concepts & design:
//   - Strongly-typed Pattern AST with std::variant / enum classification and
//     POSIX Basic Regular Expressions via std::regex(pattern, std::regex::basic).
//   - Safe suffix-format validator ensuring -b/--suffix-format contains
//     exactly one integer conversion specifier before formatting filenames.
//   - Clean rollback cleanup of created output files on pattern mismatch
//     when -k/--keep-files is not specified.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <regex>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum OptId {
    kOptHelp = 256,
    kOptVersion,
    kOptSuppressMatched,
};

constexpr std::array<coreutils::args::OptionSpec, 10> kOptionSpecs = {{
    {'b', "suffix-format",    coreutils::args::ArgRequirement::Required, 'b'},
    {'f', "prefix",           coreutils::args::ArgRequirement::Required, 'f'},
    {'k', "keep-files",       coreutils::args::ArgRequirement::None,     'k'},
    {'n', "digits",           coreutils::args::ArgRequirement::Required, 'n'},
    {'q', "quiet",            coreutils::args::ArgRequirement::None,     's'},
    {'s', "silent",           coreutils::args::ArgRequirement::None,     's'},
    {'z', "elide-empty-files",coreutils::args::ArgRequirement::None,     'z'},
    {'\0', "suppress-matched",coreutils::args::ArgRequirement::None,     kOptSuppressMatched},
    {'\0', "help",            coreutils::args::ArgRequirement::None,     kOptHelp},
    {'\0', "version",         coreutils::args::ArgRequirement::None,     kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... FILE PATTERN...", prog);
    std::println("Output pieces of FILE separated by PATTERN(s) to files 'xx00', 'xx01', ...,");
    std::println("and output byte counts of each piece to standard output.");
    std::println("");
    std::println("  -b, --suffix-format=FORMAT  use sprintf FORMAT instead of %02d");
    std::println("  -f, --prefix=PREFIX         use PREFIX instead of 'xx'");
    std::println("  -k, --keep-files            do not remove output files on errors");
    std::println("      --suppress-matched      suppress the lines matching PATTERN");
    std::println("  -n, --digits=DIGITS         use specified number of digits instead of 2");
    std::println("  -s, -q, --quiet, --silent   do not print counts of output file sizes");
    std::println("  -z, --elide-empty-files     suppress empty output files");
    std::println("      --help                  display this help and exit");
    std::println("      --version               output version information and exit");
    std::println("");
    std::println("Each PATTERN may be:");
    std::println("  INTEGER            copy up to but not including specified line number");
    std::println("  /REGEXP/[OFFSET]   copy up to but not including a matching line");
    std::println("  %REGEXP%[OFFSET]   skip to, but not including a matching line");
    std::println("  {{INTEGER}}          repeat the previous pattern specified number of times");
    std::println("  {{*}}                repeat the previous pattern as many times as possible");
}

struct CsplitConfig {
    std::string prefix = "xx";
    std::size_t digits = 2;
    std::optional<std::string> suffix_format;
    bool keep_files = false;
    bool quiet = false;
    bool elide_empty = false;
    bool suppress_matched = false;
};

// Strictly validate a printf suffix format so it has exactly one integer conversion specifier.
struct ValidatedFormat {
    std::string prefix;
    std::string spec;   // e.g. "%03u"
    std::string suffix;
    bool is_signed = true;
};

std::expected<ValidatedFormat, std::string> validate_suffix_format(std::string_view fmt) {
    ValidatedFormat out;
    bool found_conv = false;
    std::string* cur_literal = &out.prefix;

    for (std::size_t i = 0; i < fmt.size(); ++i) {
        if (fmt[i] != '%') {
            cur_literal->push_back(fmt[i]);
            continue;
        }
        if (i + 1 < fmt.size() && fmt[i + 1] == '%') {
            cur_literal->push_back('%');
            ++i;
            continue;
        }
        if (found_conv) {
            return std::unexpected(std::format("too many % conversion specifications in suffix '{}'", fmt));
        }
        found_conv = true;
        std::string spec = "%";
        ++i;
        // Flags
        while (i < fmt.size() && (fmt[i] == '-' || fmt[i] == '+' || fmt[i] == ' ' || fmt[i] == '#' || fmt[i] == '0')) {
            spec.push_back(fmt[i++]);
        }
        // Width
        while (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i]))) {
            spec.push_back(fmt[i++]);
        }
        // Precision
        if (i < fmt.size() && fmt[i] == '.') {
            spec.push_back(fmt[i++]);
            while (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i]))) {
                spec.push_back(fmt[i++]);
            }
        }
        if (i >= fmt.size()) {
            return std::unexpected(std::format("missing conversion specifier in suffix '{}'", fmt));
        }
        const char conv = fmt[i];
        if (conv != 'd' && conv != 'i' && conv != 'u' && conv != 'o' && conv != 'x' && conv != 'X') {
            return std::unexpected(std::format("invalid conversion specifier in suffix: {}", conv));
        }
        out.is_signed = (conv == 'd' || conv == 'i');
        // Promote to 64-bit unsigned/signed for safe formatting.
        spec.push_back('l');
        spec.push_back('l');
        spec.push_back(conv);
        out.spec = std::move(spec);
        cur_literal = &out.suffix;
    }

    if (!found_conv) {
        return std::unexpected(std::format("missing % conversion specification in suffix '{}'", fmt));
    }
    return out;
}

std::string format_filename(const CsplitConfig& cfg,
                            const std::optional<ValidatedFormat>& vfmt,
                            std::uint64_t index) {
    if (vfmt) {
        std::array<char, 128> num_buf{};
        if (vfmt->is_signed) {
            std::snprintf(num_buf.data(), num_buf.size(), vfmt->spec.c_str(),
                          static_cast<long long>(index));
        } else {
            std::snprintf(num_buf.data(), num_buf.size(), vfmt->spec.c_str(),
                          static_cast<unsigned long long>(index));
        }
        return cfg.prefix + vfmt->prefix + num_buf.data() + vfmt->suffix;
    }
    return std::format("{}{:0{}}", cfg.prefix, index, cfg.digits);
}

enum class PatternKind {
    LineNumber,
    RegexCopy,
    RegexSkip,
};

struct Pattern {
    PatternKind kind = PatternKind::LineNumber;
    std::string raw;
    std::uint64_t line_number = 0; // 1-based for LineNumber
    std::regex re;
    std::int64_t offset = 0;
    bool repeat_forever = false;
    std::uint64_t repeat_count = 0; // Additional repetitions (total = 1 + repeat_count)
};

std::expected<std::vector<Pattern>, std::string>
parse_patterns(std::span<const std::string> raw_patterns) {
    std::vector<Pattern> result;

    for (const auto& tok : raw_patterns) {
        if (tok.empty()) {
            return std::unexpected("invalid empty pattern");
        }

        // Repeat count: {N} or {*}
        if (tok.front() == '{') {
            if (tok.back() != '}' || tok.size() < 3) {
                return std::unexpected(std::format("{}: '}}' is required in repeat count", tok));
            }
            if (result.empty()) {
                return std::unexpected(std::format("{}: repeat count without preceding pattern", tok));
            }
            const std::string_view inner(tok.data() + 1, tok.size() - 2);
            if (inner == "*") {
                result.back().repeat_forever = true;
            } else {
                auto rep = coreutils::parse::parse_uint64(inner);
                if (!rep) {
                    return std::unexpected(std::format("{}: invalid repeat count", tok));
                }
                result.back().repeat_count = *rep;
            }
            continue;
        }

        // Regex pattern: /REGEXP/[OFFSET] or %REGEXP%[OFFSET]
        if (tok.front() == '/' || tok.front() == '%') {
            const char delim = tok.front();
            // Find unescaped closing delimiter.
            std::size_t close_pos = std::string::npos;
            for (std::size_t i = 1; i < tok.size(); ++i) {
                if (tok[i] == '\\' && i + 1 < tok.size()) {
                    ++i;
                    continue;
                }
                if (tok[i] == delim) {
                    close_pos = i;
                    break;
                }
            }
            if (close_pos == std::string::npos) {
                return std::unexpected(std::format("{}: closing delimiter '{}' missing", tok, delim));
            }

            const std::string expr = tok.substr(1, close_pos - 1);
            std::int64_t offset = 0;
            if (close_pos + 1 < tok.size()) {
                const std::string_view off_sv(tok.data() + close_pos + 1, tok.size() - close_pos - 1);
                auto parsed_off = coreutils::parse::parse_int64(off_sv);
                if (!parsed_off) {
                    return std::unexpected(std::format("{}: integer expected after delimiter", tok));
                }
                offset = *parsed_off;
            }

            Pattern pat;
            pat.kind = (delim == '/') ? PatternKind::RegexCopy : PatternKind::RegexSkip;
            pat.raw = tok;
            pat.offset = offset;
            try {
                pat.re = std::regex(expr, std::regex::basic);
            } catch (const std::regex_error& e) {
                return std::unexpected(std::format("{}: invalid regular expression: {}", tok, e.what()));
            }
            result.push_back(std::move(pat));
            continue;
        }

        // Line number: positive integer
        auto ln = coreutils::parse::parse_uint64(tok);
        if (!ln || *ln == 0) {
            return std::unexpected(std::format("{}: invalid pattern", tok));
        }
        Pattern pat;
        pat.kind = PatternKind::LineNumber;
        pat.raw = tok;
        pat.line_number = *ln;
        result.push_back(std::move(pat));
    }

    return result;
}

std::string_view strip_newline(std::string_view line) noexcept {
    if (!line.empty() && line.back() == '\n') {
        line.remove_suffix(1);
    }
    return line;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "csplit");

    auto parsed = coreutils::args::parse(argc, argv, kOptionSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->has_id(kOptHelp)) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kOptVersion)) {
        coreutils::print_version("csplit");
        return coreutils::exit_code::kSuccess;
    }

    CsplitConfig cfg;
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'b': cfg.suffix_format = *opt.value; break;
            case 'f': cfg.prefix = *opt.value; break;
            case 'k': cfg.keep_files = true; break;
            case 'n': {
                auto d = coreutils::parse::parse_uint64(*opt.value);
                if (!d || *d == 0) {
                    coreutils::error_msg(prog, "invalid number: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                cfg.digits = static_cast<std::size_t>(*d);
                break;
            }
            case 's': cfg.quiet = true; break;
            case 'z': cfg.elide_empty = true; break;
            case kOptSuppressMatched: cfg.suppress_matched = true; break;
            default: break;
        }
    }

    std::optional<ValidatedFormat> vfmt;
    if (cfg.suffix_format) {
        auto vf = validate_suffix_format(*cfg.suffix_format);
        if (!vf) {
            coreutils::error_msg(prog, "{}", vf.error());
            return coreutils::exit_code::kFailure;
        }
        vfmt = std::move(*vf);
    }

    if (parsed->operands.size() < 2) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const std::string& input_path = parsed->operands[0];
    const std::span<const std::string> raw_patterns(
        parsed->operands.data() + 1, parsed->operands.size() - 1);

    auto patterns = parse_patterns(raw_patterns);
    if (!patterns) {
        coreutils::error_msg(prog, "{}", patterns.error());
        return coreutils::exit_code::kFailure;
    }

    auto in_fp = coreutils::io::open_input(input_path, true);
    if (!in_fp) {
        coreutils::error_msg(prog, "cannot open '{}' for reading: {}", input_path, in_fp.error());
        return coreutils::exit_code::kFailure;
    }

    // Read all input lines into memory for exact random-access line and offset handling.
    std::vector<std::string> lines;
    {
        std::string rec;
        for (;;) {
            auto r = coreutils::io::read_record(in_fp->get(), rec, '\n');
            if (!r) {
                coreutils::error_msg(prog, "{}: {}", input_path, r.error());
                return coreutils::exit_code::kFailure;
            }
            if (!*r) break;
            lines.push_back(std::move(rec));
            rec.clear();
        }
    }

    std::vector<std::string> created_files;
    std::uint64_t file_index = 0;

    auto cleanup_on_error = [&]() {
        if (!cfg.keep_files) {
            for (const auto& f : created_files) {
                std::error_code ec;
                std::filesystem::remove(f, ec);
            }
        }
    };

    auto write_slice = [&](std::size_t start_line, std::size_t end_line) -> std::expected<void, std::string> {
        std::uint64_t total_bytes = 0;
        for (std::size_t i = start_line; i < end_line; ++i) {
            total_bytes += lines[i].size();
        }
        if (total_bytes == 0 && cfg.elide_empty) {
            return {};
        }

        const std::string fname = format_filename(cfg, vfmt, file_index++);
        auto out = coreutils::io::open_output(fname, true, false);
        if (!out) {
            return std::unexpected(std::format("{}: {}", fname, out.error()));
        }
        created_files.push_back(fname);

        for (std::size_t i = start_line; i < end_line; ++i) {
            if (auto w = coreutils::io::write_all(out->get(), lines[i]); !w) {
                return std::unexpected(std::format("{}: {}", fname, w.error()));
            }
        }
        out->reset();

        if (!cfg.quiet) {
            std::println("{}", total_bytes);
        }
        return {};
    };

    std::size_t cur_line = 0;
    bool advance_search_by_one = false; // Prevents re-matching the exact same boundary line.

    for (const auto& pat : *patterns) {
        std::uint64_t iter = 0;
        for (;;) {
            if (!pat.repeat_forever && iter > pat.repeat_count) {
                break;
            }

            if (pat.kind == PatternKind::LineNumber) {
                const std::uint64_t step = pat.line_number;
                const std::uint64_t target_1based = (iter == 0) ? step : (cur_line + step + 1);
                if (target_1based == 0 || target_1based - 1 <= cur_line) {
                    if (pat.repeat_forever) break;
                    coreutils::error_msg(prog, "'{}': line number must be greater than preceding line number", pat.raw);
                    cleanup_on_error();
                    return coreutils::exit_code::kFailure;
                }
                const std::size_t target = static_cast<std::size_t>(target_1based - 1);
                if (target > lines.size()) {
                    if (pat.repeat_forever) break;
                    coreutils::error_msg(prog, "'{}': line number out of range", pat.raw);
                    cleanup_on_error();
                    return coreutils::exit_code::kFailure;
                }
                if (auto w = write_slice(cur_line, target); !w) {
                    coreutils::error_msg(prog, "{}", w.error());
                    cleanup_on_error();
                    return coreutils::exit_code::kFailure;
                }
                cur_line = target;
                advance_search_by_one = false;
                ++iter;
                continue;
            }

            // RegexCopy or RegexSkip
            std::size_t search_start = cur_line + (advance_search_by_one ? 1U : 0U);
            std::optional<std::size_t> match_idx;
            for (std::size_t idx = search_start; idx < lines.size(); ++idx) {
                const std::string_view sv = strip_newline(lines[idx]);
                if (std::regex_search(sv.begin(), sv.end(), pat.re)) {
                    match_idx = idx;
                    break;
                }
            }

            if (!match_idx) {
                if (pat.repeat_forever) break;
                coreutils::error_msg(prog, "'{}': match not found", pat.raw);
                cleanup_on_error();
                return coreutils::exit_code::kFailure;
            }

            const std::int64_t raw_target = static_cast<std::int64_t>(*match_idx) + pat.offset;
            if (raw_target < static_cast<std::int64_t>(cur_line) ||
                raw_target > static_cast<std::int64_t>(lines.size())) {
                if (pat.repeat_forever) break;
                coreutils::error_msg(prog, "'{}': line number out of range", pat.raw);
                cleanup_on_error();
                return coreutils::exit_code::kFailure;
            }

            const auto target = static_cast<std::size_t>(raw_target);
            if (pat.kind == PatternKind::RegexCopy) {
                if (auto w = write_slice(cur_line, target); !w) {
                    coreutils::error_msg(prog, "{}", w.error());
                    cleanup_on_error();
                    return coreutils::exit_code::kFailure;
                }
            }

            if (cfg.suppress_matched && pat.offset == 0 && target < lines.size()) {
                cur_line = target + 1;
                advance_search_by_one = false;
            } else {
                cur_line = target;
                advance_search_by_one = (pat.offset <= 0);
            }
            ++iter;
        }
    }

    // Emit remaining lines after all patterns have been processed.
    if (cur_line < lines.size()) {
        if (auto w = write_slice(cur_line, lines.size()); !w) {
            coreutils::error_msg(prog, "{}", w.error());
            cleanup_on_error();
            return coreutils::exit_code::kFailure;
        }
    }

    return coreutils::exit_code::kSuccess;
}
