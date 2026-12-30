/**
 * @file ptx.cpp
 * @brief Modern C++26 implementation of GNU `ptx` (produce a permuted index of file contents).
 *
 * Key C++26 & Systems Concepts Demonstrated:
 *  - Complete KWIC (Key Word In Context) index generator supporting GNU and System V traditional (`-G`)
 *    conventions, including plain-text (`dumb`), roff (`-O`/`--format=roff`), and TeX (`-T`/`--format=tex`)
 *    output formats.
 *  - Flexible keyword extraction: default alphabetic scanner, custom break-character file (`-b`),
 *    or full regular expression keyword matching (`-W/--word-regexp` via `std::regex`).
 *  - Ignore-word (`-i`) and only-word (`-o`) filtering with case-folding (`-f/--ignore-case`),
 *    automatic (`-A`) and input-embedded (`-r`) references, right-side references (`-R`), custom
 *    gap size (`-g`), width (`-w`), and truncation flags (`-F`).
 *
 * Algorithm Design:
 *  1. Load optional word filter sets (`-i`, `-o`) and break-character lookup table (`-b`).
 *  2. Scan each input line, extracting references (`-r` or `-A`) and indexing every matching keyword
 *     along with its normalized left and right context strings.
 *  3. Stable-sort all `Occurrence` entries by keyword (with case-folding when `-f` is enabled).
 *  4. Format each occurrence into balanced left/right fields with word-boundary truncation and
 *     truncation markers (`/` by default), emitting plain text, roff macros, or TeX macros.
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <format>
#include <optional>
#include <print>
#include <regex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "ptx";

enum class OutputFormat {
    Default, // Plain text in GNU mode, roff in -G traditional mode
    Dumb,
    Roff,
    Tex,
};

struct Options {
    bool auto_reference = false;
    bool traditional = false;
    bool ignore_case = false;
    bool references = false;
    bool right_side_refs = false;
    std::string flag_truncation = "/";
    std::string macro_name = "xx";
    int gap_size = 3;
    int width = 72;
    std::optional<std::string> ignore_file;
    std::optional<std::string> only_file;
    std::optional<std::string> break_file;
    std::optional<std::string> word_regexp;
    std::optional<std::string> sentence_regexp;
    OutputFormat format = OutputFormat::Default;
};

struct Occurrence {
    std::string keyword;
    std::string sort_key;
    std::string left_ctx;  // Context strictly before keyword
    std::string right_ctx; // Keyword + context after keyword
    std::string after_only; // Context strictly after keyword (used by TeX format)
    std::string reference;
    std::size_t order = 0;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [INPUT]...", prog);
    std::println("  or:  {} -G [OPTION]... [INPUT [OUTPUT]]", prog);
    std::println("Output a permuted index, including context, of the words in the input files.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -A, --auto-reference           output automatically generated references");
    std::println("  -G, --traditional              behave more like System V 'ptx'");
    std::println("  -F, --flag-truncation=STRING   use STRING for flagging line truncations (default '/')");
    std::println("  -M, --macro-name=STRING        macro name to use instead of 'xx'");
    std::println("  -O, --format=roff              generate output as roff directives");
    std::println("  -R, --right-side-refs          put references at right, not counted in -w");
    std::println("  -S, --sentence-regexp=REGEXP   for end of lines or end of sentences");
    std::println("  -T, --format=tex               generate output as TeX directives");
    std::println("  -W, --word-regexp=REGEXP       use REGEXP to match each keyword");
    std::println("  -b, --break-file=FILE          word break characters in this FILE");
    std::println("  -f, --ignore-case              fold lower case to upper case for sorting");
    std::println("  -g, --gap-size=NUMBER          gap size in columns between output fields");
    std::println("  -i, --ignore-file=FILE         read ignore word list from FILE");
    std::println("  -o, --only-file=FILE           read only word list from FILE");
    std::println("  -r, --references               first field of each line is a reference");
    std::println("  -w, --width=NUMBER             output width in columns, reference excluded");
    std::println("      --help                     display this help and exit");
    std::println("      --version                  output version information and exit");
}

[[nodiscard]] std::string to_upper_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::toupper(c)));
    }
    return out;
}

/// Collapse internal runs of whitespace to single spaces and trim both ends.
[[nodiscard]] std::string normalize_spaces(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    bool in_ws = false;
    for (unsigned char c : s) {
        if (std::isspace(c)) {
            if (!out.empty()) in_ws = true;
        } else {
            if (in_ws) {
                out.push_back(' ');
                in_ws = false;
            }
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

[[nodiscard]] std::expected<std::unordered_set<std::string>, std::string>
load_word_set(std::string_view path, bool ignore_case) {
    auto content = coreutils::io::read_all_file(path, true);
    if (!content) return std::unexpected(content.error());

    std::unordered_set<std::string> set;
    std::size_t pos = 0;
    while (pos < content->size()) {
        std::size_t end = content->find('\n', pos);
        if (end == std::string::npos) end = content->size();
        std::string_view line(content->data() + pos, end - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        std::string trimmed = normalize_spaces(line);
        if (!trimmed.empty()) {
            set.insert(ignore_case ? to_upper_ascii(trimmed) : std::move(trimmed));
        }
        pos = end + 1;
    }
    return set;
}

/// Truncate left context from the left to fit within `max_cols`, preferring word boundaries.
struct FitResult {
    std::string kept;
    std::string overflow;
    bool truncated = false;
};

[[nodiscard]] FitResult fit_left(std::string_view s, int max_cols, std::string_view flag) {
    if (max_cols <= 0 || s.empty()) {
        return FitResult{{}, std::string(s), !s.empty()};
    }
    if (static_cast<int>(s.size()) <= max_cols) {
        return FitResult{std::string(s), {}, false};
    }

    const int avail = max_cols - static_cast<int>(flag.size());
    if (avail <= 0) {
        return FitResult{std::string(flag.substr(0, static_cast<std::size_t>(max_cols))), std::string(s), true};
    }

    // Prefer breaking at a space so we keep complete words near the keyword
    const std::size_t min_start = s.size() - static_cast<std::size_t>(avail);
    std::size_t cut = s.find(' ', min_start);
    if (cut != std::string_view::npos && cut + 1 < s.size()) {
        return FitResult{
            std::string(flag) + std::string(s.substr(cut + 1)),
            std::string(s.substr(0, cut)),
            true,
        };
    }
    return FitResult{
        std::string(flag) + std::string(s.substr(min_start)),
        std::string(s.substr(0, min_start)),
        true,
    };
}

/// Truncate right context from the right to fit within `max_cols`, preferring word boundaries.
[[nodiscard]] FitResult fit_right(std::string_view s, int max_cols, std::string_view flag) {
    if (max_cols <= 0 || s.empty()) {
        return FitResult{{}, std::string(s), !s.empty()};
    }
    if (static_cast<int>(s.size()) <= max_cols) {
        return FitResult{std::string(s), {}, false};
    }

    const int avail = max_cols - static_cast<int>(flag.size());
    if (avail <= 0) {
        return FitResult{std::string(flag.substr(0, static_cast<std::size_t>(max_cols))), std::string(s), true};
    }

    const std::size_t max_end = static_cast<std::size_t>(avail);
    std::size_t cut = s.rfind(' ', max_end);
    if (cut != std::string_view::npos && cut > 0) {
        return FitResult{
            std::string(s.substr(0, cut)) + std::string(flag),
            std::string(s.substr(cut + 1)),
            true,
        };
    }
    return FitResult{
        std::string(s.substr(0, max_end)) + std::string(flag),
        std::string(s.substr(max_end)),
        true,
    };
}

[[nodiscard]] std::string escape_roff(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '"') out += "\"\"";
        else out.push_back(c);
    }
    return out;
}

[[nodiscard]] std::string escape_tex(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '\\': out += "\\backslash{}"; break;
            case '{':  out += "\\{"; break;
            case '}':  out += "\\}"; break;
            case '$':  out += "\\$"; break;
            case '%':  out += "\\%"; break;
            case '#':  out += "\\#"; break;
            case '&':  out += "\\&"; break;
            case '_':  out += "\\_"; break;
            case '^':  out += "\\^{}"; break;
            case '~':  out += "\\~{}"; break;
            default:   out.push_back(c); break;
        }
    }
    return out;
}

/// Extract keyword byte ranges `(start, length)` from a line body.
[[nodiscard]] std::vector<std::pair<std::size_t, std::size_t>>
find_words(std::string_view body,
           const std::optional<std::regex>& word_re,
           const std::optional<std::array<bool, 256>>& break_table) {
    std::vector<std::pair<std::size_t, std::size_t>> spans;

    if (word_re) {
        std::string tmp(body);
        for (std::sregex_iterator it(tmp.begin(), tmp.end(), *word_re), end; it != end; ++it) {
            if (it->length() > 0) {
                spans.emplace_back(static_cast<std::size_t>(it->position()),
                                   static_cast<std::size_t>(it->length()));
            }
        }
        return spans;
    }

    auto is_word_char = [&](unsigned char c) noexcept -> bool {
        if (break_table) {
            return !(*break_table)[c] && !std::isspace(c);
        }
        return std::isalpha(c) != 0 || c >= 0x80;
    };

    std::size_t i = 0;
    while (i < body.size()) {
        while (i < body.size() && !is_word_char(static_cast<unsigned char>(body[i]))) ++i;
        if (i >= body.size()) break;
        const std::size_t start = i;
        while (i < body.size() && is_word_char(static_cast<unsigned char>(body[i]))) ++i;
        spans.emplace_back(start, i - start);
    }
    return spans;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    enum OptId : int {
        kHelp = 256,
        kVersion,
        kFormat,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 20> kSpecs = {{
        {'A', "auto-reference", coreutils::args::ArgRequirement::None, 'A'},
        {'G', "traditional", coreutils::args::ArgRequirement::None, 'G'},
        {'F', "flag-truncation", coreutils::args::ArgRequirement::Required, 'F'},
        {'M', "macro-name", coreutils::args::ArgRequirement::Required, 'M'},
        {'O', "", coreutils::args::ArgRequirement::None, 'O'},
        {'R', "right-side-refs", coreutils::args::ArgRequirement::None, 'R'},
        {'S', "sentence-regexp", coreutils::args::ArgRequirement::Required, 'S'},
        {'T', "", coreutils::args::ArgRequirement::None, 'T'},
        {'W', "word-regexp", coreutils::args::ArgRequirement::Required, 'W'},
        {'b', "break-file", coreutils::args::ArgRequirement::Required, 'b'},
        {'f', "ignore-case", coreutils::args::ArgRequirement::None, 'f'},
        {'g', "gap-size", coreutils::args::ArgRequirement::Required, 'g'},
        {'i', "ignore-file", coreutils::args::ArgRequirement::Required, 'i'},
        {'o', "only-file", coreutils::args::ArgRequirement::Required, 'o'},
        {'r', "references", coreutils::args::ArgRequirement::None, 'r'},
        {'w', "width", coreutils::args::ArgRequirement::Required, 'w'},
        {'\0', "format", coreutils::args::ArgRequirement::Required, kFormat},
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
        coreutils::print_version("ptx");
        return coreutils::exit_code::kSuccess;
    }

    Options opts;
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'A': opts.auto_reference = true; break;
            case 'G': opts.traditional = true; break;
            case 'F': opts.flag_truncation = *opt.value; break;
            case 'M': opts.macro_name = *opt.value; break;
            case 'O': opts.format = OutputFormat::Roff; break;
            case 'R': opts.right_side_refs = true; break;
            case 'S': opts.sentence_regexp = *opt.value; break;
            case 'T': opts.format = OutputFormat::Tex; break;
            case 'W': opts.word_regexp = *opt.value; break;
            case 'b': opts.break_file = *opt.value; break;
            case 'f': opts.ignore_case = true; break;
            case 'g': {
                auto g = coreutils::parse::parse_uint64(*opt.value);
                if (!g || *g == 0 || *g > 1000) {
                    coreutils::error_msg(prog, "invalid gap width: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.gap_size = static_cast<int>(*g);
                break;
            }
            case 'i': opts.ignore_file = *opt.value; break;
            case 'o': opts.only_file = *opt.value; break;
            case 'r': opts.references = true; break;
            case 'w': {
                auto w = coreutils::parse::parse_uint64(*opt.value);
                if (!w || *w == 0 || *w > 100000) {
                    coreutils::error_msg(prog, "invalid line width: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.width = static_cast<int>(*w);
                break;
            }
            case kFormat: {
                const std::string_view v(*opt.value);
                if (v == "roff") opts.format = OutputFormat::Roff;
                else if (v == "tex") opts.format = OutputFormat::Tex;
                else if (v == "dumb") opts.format = OutputFormat::Dumb;
                else {
                    coreutils::error_msg(prog, "invalid argument '{}' for '--format'", v);
                    coreutils::print_try_help(prog);
                    return coreutils::exit_code::kFailure;
                }
                break;
            }
            default: break;
        }
    }

    if (opts.format == OutputFormat::Default) {
        opts.format = opts.traditional ? OutputFormat::Roff : OutputFormat::Dumb;
    }

    // Load optional ignore/only/break files and compile optional word regex
    std::optional<std::unordered_set<std::string>> ignore_set;
    if (opts.ignore_file) {
        auto s = load_word_set(*opts.ignore_file, opts.ignore_case);
        if (!s) {
            coreutils::error_msg(prog, "{}", s.error());
            return coreutils::exit_code::kFailure;
        }
        ignore_set = std::move(*s);
    }

    std::optional<std::unordered_set<std::string>> only_set;
    if (opts.only_file) {
        auto s = load_word_set(*opts.only_file, opts.ignore_case);
        if (!s) {
            coreutils::error_msg(prog, "{}", s.error());
            return coreutils::exit_code::kFailure;
        }
        only_set = std::move(*s);
    }

    std::optional<std::array<bool, 256>> break_table;
    if (opts.break_file) {
        auto content = coreutils::io::read_all_file(*opts.break_file, true);
        if (!content) {
            coreutils::error_msg(prog, "{}", content.error());
            return coreutils::exit_code::kFailure;
        }
        std::array<bool, 256> tbl{};
        for (unsigned char c : *content) tbl[c] = true;
        break_table = tbl;
    }

    std::optional<std::regex> word_re;
    if (opts.word_regexp && !opts.word_regexp->empty()) {
        try {
            word_re.emplace(*opts.word_regexp, std::regex::ECMAScript);
        } catch (const std::regex_error& e) {
            coreutils::error_msg(prog, "invalid word regexp '{}': {}", *opts.word_regexp, e.what());
            return coreutils::exit_code::kFailure;
        }
    }

    // Determine input files and optional output file (in -G traditional mode)
    std::vector<std::string> input_files;
    std::string output_path = "-";
    const auto& operands = parsed->operands;
    if (opts.traditional) {
        if (operands.size() > 2) {
            coreutils::error_msg(prog, "extra operand '{}'", operands[2]);
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        if (operands.empty()) {
            input_files.emplace_back("-");
        } else {
            input_files.push_back(operands[0]);
            if (operands.size() == 2) {
                output_path = operands[1];
            }
        }
    } else {
        input_files = operands;
        if (input_files.empty()) {
            input_files.emplace_back("-");
        }
    }

    // Collect all occurrences across input files
    std::vector<Occurrence> occurrences;
    std::size_t order_counter = 0;

    for (const auto& path : input_files) {
        auto fp = coreutils::io::open_input(path, true);
        if (!fp) {
            coreutils::error_msg(prog, "{}", fp.error());
            return coreutils::exit_code::kFailure;
        }

        std::string record;
        std::uint64_t line_num = 0;
        while (true) {
            auto has = coreutils::io::read_record(fp->get(), record, '\n');
            if (!has) {
                coreutils::error_msg(prog, "{}: {}", path, has.error());
                return coreutils::exit_code::kFailure;
            }
            if (!*has) break;
            ++line_num;

            std::string_view line(record);
            if (!line.empty() && line.back() == '\n') line.remove_suffix(1);
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);

            std::string ref;
            std::string_view body = line;

            if (opts.references) {
                std::size_t p = 0;
                while (p < body.size() && std::isspace(static_cast<unsigned char>(body[p]))) ++p;
                const std::size_t ref_start = p;
                while (p < body.size() && !std::isspace(static_cast<unsigned char>(body[p]))) ++p;
                ref = std::string(body.substr(ref_start, p - ref_start));
                while (p < body.size() && std::isspace(static_cast<unsigned char>(body[p]))) ++p;
                body = body.substr(p);
            } else if (opts.auto_reference) {
                const std::string_view fname = (path == "-") ? std::string_view{} : std::string_view(path);
                ref = std::format("{}:{}", fname, line_num);
            }

            const auto spans = find_words(body, word_re, break_table);
            for (const auto& [start, len] : spans) {
                const std::string_view kw = body.substr(start, len);
                const std::string key = opts.ignore_case ? to_upper_ascii(kw) : std::string(kw);

                if (only_set && !only_set->contains(key)) continue;
                if (ignore_set && ignore_set->contains(key)) continue;

                Occurrence occ;
                occ.keyword = std::string(kw);
                occ.sort_key = key;
                occ.left_ctx = normalize_spaces(body.substr(0, start));
                occ.right_ctx = normalize_spaces(body.substr(start));
                occ.after_only = normalize_spaces(body.substr(start + len));
                occ.reference = ref;
                occ.order = order_counter++;
                occurrences.push_back(std::move(occ));
            }
        }
    }

    // Stable sort by keyword (case-folded when -f is set), tie-breaking by full context
    std::ranges::stable_sort(occurrences, [&](const Occurrence& a, const Occurrence& b) {
        if (a.sort_key != b.sort_key) return a.sort_key < b.sort_key;
        if (opts.ignore_case) {
            const std::string ar = to_upper_ascii(a.right_ctx);
            const std::string br = to_upper_ascii(b.right_ctx);
            if (ar != br) return ar < br;
        } else {
            if (a.right_ctx != b.right_ctx) return a.right_ctx < b.right_ctx;
        }
        return a.order < b.order;
    });

    // Open output stream
    auto out_fp = coreutils::io::open_output(output_path, true, false);
    if (!out_fp) {
        coreutils::error_msg(prog, "{}", out_fp.error());
        return coreutils::exit_code::kFailure;
    }

    const bool has_refs = opts.auto_reference || opts.references;
    int max_ref_w = 0;
    if (has_refs) {
        for (const auto& o : occurrences) {
            max_ref_w = std::max(max_ref_w, static_cast<int>(o.reference.size()));
        }
    }

    // Compute field widths (matching GNU ptx half-width layout: left=half_w, gap, right=width-half_w-gap)
    int effective_width = opts.width;
    if (has_refs && !opts.right_side_refs && opts.format == OutputFormat::Dumb) {
        effective_width = std::max(2, opts.width - max_ref_w - opts.gap_size);
    }
    const int half_w = std::max(1, effective_width / 2);
    const int left_w = half_w;
    const int right_w = std::max(1, effective_width - half_w - opts.gap_size);

    std::string out_buf;
    out_buf.reserve(coreutils::io::kBufferSize);

    for (const auto& occ : occurrences) {
        const FitResult left_fit = fit_left(occ.left_ctx, left_w, opts.flag_truncation);
        const FitResult right_fit = fit_right(occ.right_ctx, right_w, opts.flag_truncation);

        if (opts.format == OutputFormat::Dumb) {
            if (has_refs && !opts.right_side_refs) {
                out_buf.append(occ.reference);
                const int ref_pad = std::max(0, max_ref_w - static_cast<int>(occ.reference.size())) + opts.gap_size;
                out_buf.append(static_cast<std::size_t>(ref_pad), ' ');
            }

            // If right context wrapped (tail) and fits in unused left space, place tail on the left
            std::string tail_part;
            std::string right_kept = right_fit.kept;
            if (!right_fit.overflow.empty() && !opts.traditional) {
                const int avail_for_tail = left_w - static_cast<int>(left_fit.kept.size()) - opts.gap_size -
                                           (left_fit.kept.empty() ? 0 : opts.gap_size);
                if (avail_for_tail > 0) {
                    const FitResult tf = fit_right(right_fit.overflow, avail_for_tail, opts.flag_truncation);
                    tail_part = tf.kept;
                    // When the entire overflow moved cleanly into `tail_part`, nothing was truncated
                    if (!tf.truncated && !opts.flag_truncation.empty() &&
                        right_kept.ends_with(opts.flag_truncation)) {
                        right_kept.resize(right_kept.size() - opts.flag_truncation.size());
                    }
                }
            }

            if (!tail_part.empty()) {
                out_buf.append(static_cast<std::size_t>(opts.gap_size), ' ');
                out_buf.append(tail_part);
                const int mid_pad = std::max(0, left_w - opts.gap_size - static_cast<int>(tail_part.size()) -
                                                    static_cast<int>(left_fit.kept.size()));
                if (mid_pad > 0) out_buf.append(static_cast<std::size_t>(mid_pad), ' ');
                out_buf.append(left_fit.kept);
            } else {
                // Right-align left context inside `left_w`
                const int lpad = std::max(0, left_w - static_cast<int>(left_fit.kept.size()));
                if (lpad > 0) out_buf.append(static_cast<std::size_t>(lpad), ' ');
                out_buf.append(left_fit.kept);
            }
            out_buf.append(static_cast<std::size_t>(opts.gap_size), ' ');
            out_buf.append(right_kept);

            if (has_refs && opts.right_side_refs) {
                const int rpad = std::max(0, right_w - static_cast<int>(right_fit.kept.size())) + opts.gap_size;
                out_buf.append(static_cast<std::size_t>(rpad), ' ');
                out_buf.append(occ.reference);
            }
            out_buf.push_back('\n');
        } else if (opts.format == OutputFormat::Roff) {
            // GNU roff format: .xx "tail" "before" "key+after" "head" ["ref"]
            out_buf += std::format(".{} \"{}\" \"{}\" \"{}\" \"{}\"",
                                   opts.macro_name,
                                   escape_roff(right_fit.overflow),
                                   escape_roff(left_fit.kept),
                                   escape_roff(right_fit.kept),
                                   escape_roff(left_fit.overflow));
            if (has_refs) {
                out_buf += std::format(" \"{}\"", escape_roff(occ.reference));
            }
            out_buf.push_back('\n');
        } else {
            // GNU TeX format: \xx {tail}{before}{key}{after}{head}[{ref}]
            std::string after_part;
            if (right_fit.kept.size() > occ.keyword.size()) {
                after_part = right_fit.kept.substr(occ.keyword.size());
                if (!after_part.empty() && after_part.front() == ' ') {
                    after_part.erase(after_part.begin());
                }
            }
            out_buf += std::format("\\{} {{{}}}{{{}}}{{{}}}{{{}}}{{{}}}",
                                   opts.macro_name,
                                   escape_tex(right_fit.overflow),
                                   escape_tex(left_fit.kept),
                                   escape_tex(occ.keyword),
                                   escape_tex(after_part),
                                   escape_tex(left_fit.overflow));
            if (has_refs) {
                out_buf += std::format("{{{}}}", escape_tex(occ.reference));
            }
            out_buf.push_back('\n');
        }

        if (out_buf.size() >= coreutils::io::kBufferSize) {
            if (auto w = coreutils::io::write_all(out_fp->get(), out_buf); !w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return coreutils::exit_code::kFailure;
            }
            out_buf.clear();
        }
    }

    if (!out_buf.empty()) {
        if (auto w = coreutils::io::write_all(out_fp->get(), out_buf); !w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return coreutils::exit_code::kFailure;
        }
    }

    return coreutils::exit_code::kSuccess;
}
