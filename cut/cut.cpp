/**
 * @file cut.cpp
 * @brief Modern C++26 implementation of GNU `cut` (remove sections from each line of files).
 *
 * Key C++26 & Systems Concepts Demonstrated:
 *  - Interval merging and exact range complement over `[1, SIZE_MAX]` for `-b`, `-c`, `-f`, and `--complement`.
 *  - UTF-8 multi-byte character segmentation for `-c/--characters` and `-n` (with `-b`).
 *  - Buffered record processing with support for both `\n` and `-z/--zero-terminated` (`\0`) delimiters.
 *  - Strict GNU option validation (mutually exclusive mode flags, `-d`/`-s` only with `-f`, empty `-d ""`
 *    meaning NUL delimiter, and `--output-delimiter`).
 *
 * Algorithm Design:
 *  1. Parse comma-separated 1-based range specifications (`N`, `N-M`, `-M`, `N-`) into sorted, merged
 *     disjoint closed intervals `[lo, hi]`.
 *  2. If `--complement` is requested, invert the merged intervals over `[1, kMaxPos]` in O(k) time.
 *  3. Stream records line by line; select bytes, UTF-8 characters, or delimiter-separated fields in
 *     a single linear pass with O(1) interval cursor advancement.
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "cut";
constexpr std::uint64_t kMaxPos = std::numeric_limits<std::uint64_t>::max();

enum class CutMode {
    None,
    Bytes,
    Characters,
    Fields,
};

struct Range {
    std::uint64_t lo = 1;
    std::uint64_t hi = kMaxPos;
};

struct Options {
    CutMode mode = CutMode::None;
    std::vector<Range> ranges;
    char input_delim = '\t';
    bool delim_specified = false;
    std::optional<std::string> output_delim;
    bool complement = false;
    bool only_delimited = false;
    bool no_split_mb = false;
    bool zero_terminated = false;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} OPTION... [FILE]...", prog);
    std::println("Print selected parts of lines from each FILE to standard output.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -b, --bytes=LIST        select only these bytes");
    std::println("  -c, --characters=LIST   select only these characters");
    std::println("  -d, --delimiter=DELIM   use DELIM instead of TAB for field delimiter");
    std::println("  -f, --fields=LIST       select only these fields;  also print any line");
    std::println("                            that contains no delimiter character, unless");
    std::println("                            the -s option is specified");
    std::println("  -n                      with -b: don't split multibyte characters");
    std::println("      --complement        complement the set of selected bytes, characters");
    std::println("                            or fields");
    std::println("  -s, --only-delimited    do not print lines not containing delimiters");
    std::println("      --output-delimiter=STRING  use STRING as the output delimiter");
    std::println("                            the default is to use the input delimiter");
    std::println("  -z, --zero-terminated   line delimiter is NUL, not newline");
    std::println("      --help              display this help and exit");
    std::println("      --version           output version information and exit");
}

[[nodiscard]] std::expected<std::vector<Range>, std::string>
parse_range_list(std::string_view spec, bool complement) {
    if (spec.empty()) {
        return std::unexpected("invalid list specification: empty");
    }

    std::vector<Range> raw;
    std::size_t pos = 0;
    while (pos <= spec.size()) {
        const std::size_t comma = spec.find(',', pos);
        const std::string_view token =
            (comma == std::string_view::npos) ? spec.substr(pos) : spec.substr(pos, comma - pos);

        if (token.empty()) {
            return std::unexpected("fields and positions are numbered from 1");
        }

        const std::size_t dash = token.find('-');
        if (dash == std::string_view::npos) {
            auto val = coreutils::parse::parse_uint64(token);
            if (!val) return std::unexpected(std::format("invalid byte/character/field '{}'", token));
            if (*val == 0) return std::unexpected("fields and positions are numbered from 1");
            raw.push_back(Range{*val, *val});
        } else {
            const std::string_view left = token.substr(0, dash);
            const std::string_view right = token.substr(dash + 1);
            if (right.find('-') != std::string_view::npos) {
                return std::unexpected(std::format("invalid range '{}'", token));
            }
            if (left.empty() && right.empty()) {
                return std::unexpected("invalid range with no endpoint: -");
            }
            std::uint64_t lo = 1;
            std::uint64_t hi = kMaxPos;
            if (!left.empty()) {
                auto v = coreutils::parse::parse_uint64(left);
                if (!v) return std::unexpected(std::format("invalid field value '{}'", left));
                if (*v == 0) return std::unexpected("fields and positions are numbered from 1");
                lo = *v;
            }
            if (!right.empty()) {
                auto v = coreutils::parse::parse_uint64(right);
                if (!v) return std::unexpected(std::format("invalid field value '{}'", right));
                if (*v == 0) return std::unexpected("fields and positions are numbered from 1");
                hi = *v;
            }
            if (lo > hi) {
                return std::unexpected("invalid decreasing range");
            }
            raw.push_back(Range{lo, hi});
        }

        if (comma == std::string_view::npos) break;
        pos = comma + 1;
    }

    // Sort and merge overlapping/adjacent intervals
    std::ranges::sort(raw, [](const Range& a, const Range& b) {
        return a.lo < b.lo || (a.lo == b.lo && a.hi < b.hi);
    });

    std::vector<Range> merged;
    for (const auto& r : raw) {
        if (merged.empty()) {
            merged.push_back(r);
        } else {
            auto& back = merged.back();
            const bool touches = (back.hi == kMaxPos) || (r.lo <= back.hi + 1);
            if (touches) {
                back.hi = std::max(back.hi, r.hi);
            } else {
                merged.push_back(r);
            }
        }
    }

    if (!complement) {
        return merged;
    }

    // Compute exact complement over [1, kMaxPos]
    std::vector<Range> comp;
    std::uint64_t cur = 1;
    for (const auto& r : merged) {
        if (r.lo > cur) {
            comp.push_back(Range{cur, r.lo - 1});
        }
        if (r.hi == kMaxPos) {
            cur = 0; // Sentinel: exhausted up to kMaxPos
            break;
        }
        cur = r.hi + 1;
    }
    if (cur != 0) {
        comp.push_back(Range{cur, kMaxPos});
    }
    return comp;
}

/// Determine byte length of the UTF-8 character starting at `s[i]`.
[[nodiscard]] std::size_t utf8_char_len(std::string_view s, std::size_t i) noexcept {
    const unsigned char b = static_cast<unsigned char>(s[i]);
    if (b < 0x80) return 1;
    std::size_t want = 1;
    if ((b & 0xE0) == 0xC0) want = 2;
    else if ((b & 0xF0) == 0xE0) want = 3;
    else if ((b & 0xF8) == 0xF0) want = 4;
    else return 1;

    if (i + want > s.size()) return 1;
    for (std::size_t k = 1; k < want; ++k) {
        if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) {
            return 1;
        }
    }
    return want;
}

void cut_bytes_line(std::string_view line, const Options& opts, std::string& out) {
    const std::string_view odelim = opts.output_delim ? std::string_view(*opts.output_delim) : std::string_view{};
    const bool emit_odelim = opts.output_delim.has_value();

    if (opts.no_split_mb) {
        // -b with -n: emit a multibyte char iff its final byte falls in a selected range
        std::size_t r_idx = 0;
        bool in_selected = false;
        bool emitted_any = false;
        std::size_t i = 0;
        while (i < line.size()) {
            const std::size_t clen = utf8_char_len(line, i);
            const std::uint64_t end_pos = static_cast<std::uint64_t>(i + clen);
            while (r_idx < opts.ranges.size() && opts.ranges[r_idx].hi < end_pos) {
                ++r_idx;
                in_selected = false;
            }
            const bool selected = (r_idx < opts.ranges.size() &&
                                   end_pos >= opts.ranges[r_idx].lo &&
                                   end_pos <= opts.ranges[r_idx].hi);
            if (selected) {
                if (!in_selected && emitted_any && emit_odelim) {
                    out.append(odelim);
                }
                out.append(line.substr(i, clen));
                in_selected = true;
                emitted_any = true;
            } else {
                in_selected = false;
            }
            i += clen;
        }
        return;
    }

    bool emitted_any = false;
    for (const auto& r : opts.ranges) {
        if (r.lo > line.size()) break;
        const std::size_t start = static_cast<std::size_t>(r.lo - 1);
        const std::size_t end = (r.hi >= line.size()) ? line.size() : static_cast<std::size_t>(r.hi);
        if (start < end) {
            if (emitted_any && emit_odelim) {
                out.append(odelim);
            }
            out.append(line.substr(start, end - start));
            emitted_any = true;
        }
    }
}

void cut_chars_line(std::string_view line, const Options& opts, std::string& out) {
    const std::string_view odelim = opts.output_delim ? std::string_view(*opts.output_delim) : std::string_view{};
    const bool emit_odelim = opts.output_delim.has_value();

    std::size_t r_idx = 0;
    std::uint64_t char_pos = 1;
    bool prev_selected = false;
    bool emitted_any = false;

    for (std::size_t i = 0; i < line.size();) {
        const std::size_t clen = utf8_char_len(line, i);
        while (r_idx < opts.ranges.size() && opts.ranges[r_idx].hi < char_pos) {
            ++r_idx;
            prev_selected = false;
        }
        if (r_idx >= opts.ranges.size()) break;

        const bool selected = (char_pos >= opts.ranges[r_idx].lo && char_pos <= opts.ranges[r_idx].hi);
        if (selected) {
            if (!prev_selected && emitted_any && emit_odelim) {
                out.append(odelim);
            }
            out.append(line.substr(i, clen));
            prev_selected = true;
            emitted_any = true;
        } else {
            prev_selected = false;
        }

        i += clen;
        ++char_pos;
    }
}

bool cut_fields_line(std::string_view line, const Options& opts, std::string& out) {
    const std::size_t first_delim = line.find(opts.input_delim);
    if (first_delim == std::string_view::npos) {
        if (opts.only_delimited) {
            return false; // Suppress line completely
        }
        out.append(line);
        return true;
    }

    const std::string default_delim(1, opts.input_delim);
    const std::string_view odelim = opts.output_delim ? std::string_view(*opts.output_delim) : std::string_view(default_delim);

    std::size_t r_idx = 0;
    std::uint64_t field_num = 1;
    bool emitted_any = false;
    std::size_t pos = 0;

    while (true) {
        const std::size_t next = line.find(opts.input_delim, pos);
        const std::string_view field =
            (next == std::string_view::npos) ? line.substr(pos) : line.substr(pos, next - pos);

        while (r_idx < opts.ranges.size() && opts.ranges[r_idx].hi < field_num) {
            ++r_idx;
        }
        if (r_idx < opts.ranges.size() &&
            field_num >= opts.ranges[r_idx].lo &&
            field_num <= opts.ranges[r_idx].hi) {
            if (emitted_any) {
                out.append(odelim);
            }
            out.append(field);
            emitted_any = true;
        }

        if (next == std::string_view::npos) break;
        pos = next + 1;
        ++field_num;
    }
    return true;
}

[[nodiscard]] std::expected<void, std::string>
process_file(std::string_view path, const Options& opts) {
    auto fp = coreutils::io::open_input(path, true);
    if (!fp) return std::unexpected(fp.error());

    const char line_delim = opts.zero_terminated ? '\0' : '\n';
    std::string record;
    std::string out_buf;
    out_buf.reserve(coreutils::io::kBufferSize);

    while (true) {
        auto has = coreutils::io::read_record(fp->get(), record, line_delim);
        if (!has) return std::unexpected(std::format("{}: {}", path, has.error()));
        if (!*has) break;

        std::string_view line(record);
        if (!line.empty() && line.back() == line_delim) {
            line.remove_suffix(1);
        }

        bool emit_line = true;
        switch (opts.mode) {
            case CutMode::Bytes:
                cut_bytes_line(line, opts, out_buf);
                break;
            case CutMode::Characters:
                cut_chars_line(line, opts, out_buf);
                break;
            case CutMode::Fields:
                emit_line = cut_fields_line(line, opts, out_buf);
                break;
            case CutMode::None:
                break;
        }

        if (emit_line) {
            out_buf.push_back(line_delim);
        }

        if (out_buf.size() >= coreutils::io::kBufferSize) {
            auto w = coreutils::io::write_all(stdout, out_buf);
            if (!w) return std::unexpected(std::format("write error: {}", w.error()));
            out_buf.clear();
        }
    }

    if (!out_buf.empty()) {
        auto w = coreutils::io::write_all(stdout, out_buf);
        if (!w) return std::unexpected(std::format("write error: {}", w.error()));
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
        kComplement,
        kOutputDelim,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 11> kSpecs = {{
        {'b', "bytes", coreutils::args::ArgRequirement::Required, 'b'},
        {'c', "characters", coreutils::args::ArgRequirement::Required, 'c'},
        {'d', "delimiter", coreutils::args::ArgRequirement::Required, 'd'},
        {'f', "fields", coreutils::args::ArgRequirement::Required, 'f'},
        {'n', "", coreutils::args::ArgRequirement::None, 'n'},
        {'\0', "complement", coreutils::args::ArgRequirement::None, kComplement},
        {'s', "only-delimited", coreutils::args::ArgRequirement::None, 's'},
        {'\0', "output-delimiter", coreutils::args::ArgRequirement::Required, kOutputDelim},
        {'z', "zero-terminated", coreutils::args::ArgRequirement::None, 'z'},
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
        coreutils::print_version("cut");
        return coreutils::exit_code::kSuccess;
    }

    Options opts;
    std::string list_spec;

    auto set_mode = [&](CutMode m, std::string_view spec) -> bool {
        if (opts.mode != CutMode::None) {
            coreutils::error_msg(prog, "only one list may be specified");
            coreutils::print_try_help(prog);
            return false;
        }
        opts.mode = m;
        list_spec = std::string(spec);
        return true;
    };

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'b':
                if (!set_mode(CutMode::Bytes, *opt.value)) return coreutils::exit_code::kFailure;
                break;
            case 'c':
                if (!set_mode(CutMode::Characters, *opt.value)) return coreutils::exit_code::kFailure;
                break;
            case 'f':
                if (!set_mode(CutMode::Fields, *opt.value)) return coreutils::exit_code::kFailure;
                break;
            case 'd':
                if (opt.value->size() > 1) {
                    coreutils::error_msg(prog, "the delimiter must be a single character");
                    coreutils::print_try_help(prog);
                    return coreutils::exit_code::kFailure;
                }
                opts.input_delim = opt.value->empty() ? '\0' : (*opt.value)[0];
                opts.delim_specified = true;
                break;
            case 'n':
                opts.no_split_mb = true;
                break;
            case kComplement:
                opts.complement = true;
                break;
            case 's':
                opts.only_delimited = true;
                break;
            case kOutputDelim:
                opts.output_delim = *opt.value;
                break;
            case 'z':
                opts.zero_terminated = true;
                break;
            default:
                break;
        }
    }

    if (opts.mode == CutMode::None) {
        coreutils::error_msg(prog, "you must specify a list of bytes, characters, or fields");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (opts.mode != CutMode::Fields) {
        if (opts.delim_specified) {
            coreutils::error_msg(prog, "an input delimiter may be specified only when operating on fields");
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        if (opts.only_delimited) {
            coreutils::error_msg(prog, "suppressing non-delimited lines makes sense\n\tonly when operating on fields");
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
    }

    auto ranges = parse_range_list(list_spec, opts.complement);
    if (!ranges) {
        coreutils::error_msg(prog, "{}", ranges.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    opts.ranges = std::move(*ranges);

    std::vector<std::string> files = parsed->operands;
    if (files.empty()) {
        files.emplace_back("-");
    }

    int exit_status = coreutils::exit_code::kSuccess;
    for (const auto& path : files) {
        if (auto res = process_file(path, opts); !res) {
            coreutils::error_msg(prog, "{}", res.error());
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
