/**
 * @file fmt.cpp
 * @brief Modern C++26 implementation of GNU `fmt` (simple optimal text formatter).
 *
 * Key C++26 & Systems Concepts Demonstrated:
 *  - Knuth-Plass dynamic programming optimal line-breaking algorithm matching GNU `fmt`'s
 *    cost model (deviation from goal width, adjacent line raggedness, sentence-end bonuses,
 *    and orphan/widow penalties).
 *  - Full GNU formatting modes: `-c/--crown-margin`, `-t/--tagged-paragraph`, `-s/--split-only`,
 *    `-u/--uniform-spacing`, `-p/--prefix=STRING`, `-w/--width=WIDTH` (default 75), and
 *    `-g/--goal=WIDTH` (default 93% of width).
 *  - Clean paragraph segmentation preserving blank lines, non-prefixed lines, and indentation.
 *
 * Algorithm Design:
 *  For each paragraph of N words `w[0..N-1]`, we run backward dynamic programming from `i = N - 1`
 *  down to `0` to compute the minimum total badness `best_cost[i]` for formatting `w[i..N-1]`:
 *   - Every feasible line `w[i..j-1]` of display length `L <= max_width` (or `j == i + 1` for
 *     oversized single words) incurs:
 *       1. `base_cost(i)`: break-point aesthetics (sentence end bonus, punctuation bonus, widow/orphan).
 *       2. `line_cost(L, next_len)`: quadratic deviation `(goal - L)^2` plus raggedness penalty
 *          `(L - next_len)^2 / 2` (0 for the final line of a paragraph).
 *  Reconstructing optimal breaks takes O(N) time and emits uniformly formatted paragraphs.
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
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "fmt";

using Cost = std::int64_t;
constexpr Cost kInfCost = std::numeric_limits<Cost>::max() / 4;

// Knuth-Plass / GNU fmt cost constants (10 units per column; 1 column deviation = 100 cost)
constexpr Cost kSentenceBonus = 500;
constexpr Cost kNobrkCost = 600;
constexpr Cost kPunctBonus = 400;
constexpr Cost kParenBonus = 400;
constexpr Cost kOrphanCost = 2000;
constexpr Cost kWidowCost = 3000;

struct Options {
    bool crown_margin = false;
    bool tagged_paragraph = false;
    bool split_only = false;
    bool uniform_spacing = false;
    std::string prefix;
    int max_width = 75;
    std::optional<int> goal_width;

    [[nodiscard]] int effective_goal() const noexcept {
        if (goal_width) return *goal_width;
        // GNU fmt default formula: max_width * (2 * (100 - LEEWAY) + 1) / 200 with LEEWAY = 7
        return std::max(1, (max_width * (2 * (100 - 7) + 1)) / 200);
    }
};

struct Word {
    std::string text;
    int length = 0;
    int space = 1;       // Spaces following this word if not at end of line
    bool punct = false;  // Ends with punctuation
    bool period = false; // Ends with sentence-ending punctuation (. ? !)
    bool paren = false;  // Starts with opening punctuation
    bool final = false;  // True end of sentence (period + EOL or >= 2 spaces)
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [-WIDTH] [OPTION]... [FILE]...", prog);
    std::println("Reformat each paragraph in the FILE(s), writing to standard output.");
    std::println("The option -WIDTH is an abbreviated form of --width=WIDTH.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -c, --crown-margin        preserve indentation of first two lines");
    std::println("  -p, --prefix=STRING       reformat only lines beginning with STRING,");
    std::println("                              reattaching the prefix to reformatted lines");
    std::println("  -s, --split-only          split long lines, but do not refill");
    std::println("  -t, --tagged-paragraph    indentation of first line different from second");
    std::println("  -u, --uniform-spacing     one space between words, two after sentences");
    std::println("  -w, --width=WIDTH         maximum line width (default of 75 columns)");
    std::println("  -g, --goal=WIDTH          goal width (default of 93% of width)");
    std::println("      --help                display this help and exit");
    std::println("      --version             output version information and exit");
}

[[nodiscard]] constexpr bool is_sentence_ender(char c) noexcept {
    return c == '.' || c == '?' || c == '!';
}

[[nodiscard]] constexpr bool is_closing_punct(char c) noexcept {
    return c == ')' || c == ']' || c == '}' || c == '"' || c == '\'' || c == '`';
}

[[nodiscard]] constexpr bool is_opening_punct(char c) noexcept {
    return c == '(' || c == '[' || c == '{' || c == '"' || c == '\'' || c == '`';
}

[[nodiscard]] constexpr bool is_punct_char(char c) noexcept {
    return (c >= '!' && c <= '/') || (c >= ':' && c <= '@') ||
           (c >= '[' && c <= '`') || (c >= '{' && c <= '~');
}

/// Expand leading whitespace to column count (tabs = 8 columns) and return index of first non-blank.
[[nodiscard]] std::pair<int, std::size_t> measure_indent(std::string_view line) noexcept {
    int col = 0;
    std::size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
        if (line[i] == '\t') {
            col += 8 - (col % 8);
        } else {
            ++col;
        }
        ++i;
    }
    return {col, i};
}

/// Tokenize a line's body into `Word` entries with sentence/punctuation metadata.
void tokenize_line(std::string_view body, const Options& opts, std::vector<Word>& words) {
    std::size_t i = 0;
    while (i < body.size()) {
        while (i < body.size() && (body[i] == ' ' || body[i] == '\t')) ++i;
        if (i >= body.size()) break;

        const std::size_t start = i;
        while (i < body.size() && body[i] != ' ' && body[i] != '\t') ++i;
        const std::string_view tok = body.substr(start, i - start);

        // Count trailing whitespace after token on this input line
        int trailing_spaces = 0;
        while (i < body.size() && (body[i] == ' ' || body[i] == '\t')) {
            trailing_spaces += (body[i] == '\t') ? 2 : 1;
            ++i;
        }
        const bool at_eol = (i >= body.size());

        Word w;
        w.text = std::string(tok);
        w.length = static_cast<int>(tok.size());
        w.paren = is_opening_punct(tok.front());
        w.punct = is_punct_char(tok.back());

        // Check if word ends a sentence (`.`, `?`, `!` followed by optional closing quotes/parens)
        std::size_t p = tok.size();
        while (p > 0 && is_closing_punct(tok[p - 1])) --p;
        if (p > 0 && is_sentence_ender(tok[p - 1])) {
            w.period = true;
        }
        w.final = w.period && (at_eol || trailing_spaces >= 2);

        if (opts.uniform_spacing) {
            w.space = w.final ? 2 : 1;
        } else {
            if (at_eol) {
                w.space = w.final ? 2 : 1;
            } else {
                w.space = std::max(1, trailing_spaces);
            }
        }
        words.push_back(std::move(w));
    }
}

/// Compute GNU fmt break-point base cost for starting a line at word index `i`.
[[nodiscard]] Cost base_cost(const std::vector<Word>& words, std::size_t i) noexcept {
    Cost c = kNobrkCost;
    if (i > 0) {
        const Word& prev = words[i - 1];
        if (prev.period) {
            c -= prev.final ? kSentenceBonus : (kSentenceBonus / 2);
        } else if (prev.punct) {
            c -= kPunctBonus;
        } else if (i > 1 && words[i - 2].final) {
            // Avoid breaking right after the first word of a sentence
            c += kOrphanCost;
        }
    }
    if (words[i].paren) {
        c -= kParenBonus;
    } else if (i > 0 && i + 1 == words.size()) {
        // Penalize stranding a single lone word on the final line (widow)
        c += kWidowCost;
    }
    return c;
}

/// Compute line length penalty + adjacent raggedness cost (Knuth-Plass / GNU fmt quadratic metric).
[[nodiscard]] Cost line_cost(int len, int goal, int next_len, bool next_is_last) noexcept {
    const Cost diff = static_cast<Cost>(goal - len) * 10;
    Cost cost = diff * diff;
    if (!next_is_last && next_len > 0) {
        const Cost rag = static_cast<Cost>(len - next_len) * 10;
        cost += (rag * rag) / 2;
    }
    return cost;
}

/// Run Knuth-Plass dynamic programming on `words` and emit formatted lines to `out_buf`.
void format_paragraph(const std::vector<Word>& words,
                      const std::string& prefix_str,
                      int first_indent,
                      int other_indent,
                      const Options& opts,
                      std::string& out_buf) {
    const std::size_t n = words.size();
    if (n == 0) return;

    const int prefix_len = static_cast<int>(prefix_str.size());
    const int goal = opts.effective_goal();
    const int max_w = opts.max_width;

    std::vector<Cost> best_cost(n + 1, kInfCost);
    std::vector<std::size_t> best_next(n, n);
    std::vector<int> best_len(n + 1, 0);

    best_cost[n] = 0;

    // Backward DP: compute optimal break from every word `i` to end of paragraph
    for (std::size_t i = n; i-- > 0;) {
        const int indent = (i == 0) ? first_indent : other_indent;
        int len = prefix_len + indent + words[i].length;
        const Cost b_cost = base_cost(words, i);

        for (std::size_t j = i + 1; j <= n; ++j) {
            if (j > i + 1) {
                len += words[j - 2].space + words[j - 1].length;
                // GNU fmt requires multi-word lines to stay strictly under max_width
                if (len >= max_w) break;
            }

            Cost total = best_cost[j] + b_cost;
            if (j < n) {
                const bool next_is_last = (best_next[j] == n);
                total += line_cost(len, goal, best_len[j], next_is_last);
            }

            if (total < best_cost[i]) {
                best_cost[i] = total;
                best_next[i] = j;
                best_len[i] = len;
            }
        }
    }

    // Reconstruct optimal lines
    for (std::size_t i = 0; i < n;) {
        const std::size_t j = best_next[i];
        const int indent = (i == 0) ? first_indent : other_indent;
        out_buf.append(prefix_str);
        if (indent > 0) {
            out_buf.append(static_cast<std::size_t>(indent), ' ');
        }
        for (std::size_t k = i; k < j; ++k) {
            if (k > i) {
                out_buf.append(static_cast<std::size_t>(words[k - 1].space), ' ');
            }
            out_buf.append(words[k].text);
        }
        out_buf.push_back('\n');
        i = j;
    }
}

/// Preprocess legacy `-WIDTH` (e.g., `-70`) into `-w70` before `--`.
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

[[nodiscard]] std::expected<void, std::string> fmt_file(std::string_view path, const Options& opts) {
    auto fp = coreutils::io::open_input(path, true);
    if (!fp) return std::unexpected(fp.error());

    std::string record;
    std::string out_buf;
    out_buf.reserve(coreutils::io::kBufferSize);

    // Active paragraph state
    std::vector<Word> para_words;
    std::string para_prefix;
    int first_indent = 0;
    int other_indent = 0;
    int para_lines = 0;

    auto flush_paragraph = [&]() -> std::expected<void, std::string> {
        if (!para_words.empty()) {
            format_paragraph(para_words, para_prefix, first_indent, other_indent, opts, out_buf);
            para_words.clear();
            para_prefix.clear();
            para_lines = 0;
        }
        if (out_buf.size() >= coreutils::io::kBufferSize) {
            if (auto w = coreutils::io::write_all(stdout, out_buf); !w) {
                return std::unexpected(std::format("write error: {}", w.error()));
            }
            out_buf.clear();
        }
        return {};
    };

    while (true) {
        auto has = coreutils::io::read_record(fp->get(), record, '\n');
        if (!has) return std::unexpected(std::format("{}: {}", path, has.error()));
        if (!*has) break;

        std::string_view line(record);
        if (!line.empty() && line.back() == '\n') line.remove_suffix(1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);

        // Extract optional leading whitespace + prefix when `-p` is active
        std::string line_prefix;
        std::string_view body = line;
        bool matches_prefix = true;

        if (!opts.prefix.empty()) {
            const auto [lead_col, first_nb] = measure_indent(line);
            (void)lead_col;
            std::string_view after_lead = line.substr(first_nb);
            if (after_lead.starts_with(opts.prefix)) {
                line_prefix = std::string(line.substr(0, first_nb + opts.prefix.size()));
                body = after_lead.substr(opts.prefix.size());
            } else {
                matches_prefix = false;
            }
        }

        if (!matches_prefix) {
            if (auto r = flush_paragraph(); !r) return r;
            out_buf.append(line);
            out_buf.push_back('\n');
            continue;
        }

        const auto [indent, body_start] = measure_indent(body);
        const std::string_view trimmed = body.substr(body_start);

        // Blank line terminates paragraph and is emitted verbatim
        if (trimmed.empty()) {
            if (auto r = flush_paragraph(); !r) return r;
            out_buf.append(line);
            out_buf.push_back('\n');
            continue;
        }

        // Split-only mode: never join lines; each line is formatted independently
        if (opts.split_only) {
            if (auto r = flush_paragraph(); !r) return r;
            para_prefix = line_prefix;
            first_indent = indent;
            other_indent = indent;
            tokenize_line(trimmed, opts, para_words);
            if (auto r = flush_paragraph(); !r) return r;
            continue;
        }

        // Determine if this line starts a new paragraph
        bool new_para = false;
        if (para_lines == 0) {
            new_para = true;
        } else if (line_prefix != para_prefix) {
            new_para = true;
        } else if (opts.crown_margin) {
            if (para_lines == 1) {
                other_indent = indent;
            } else if (indent != other_indent) {
                new_para = true;
            }
        } else if (opts.tagged_paragraph) {
            if (para_lines == 1) {
                if (indent == first_indent) {
                    // Tagged paragraph: identical indent starts a separate paragraph if non-tagged
                    other_indent = indent;
                } else {
                    other_indent = indent;
                }
            } else if (indent != other_indent) {
                new_para = true;
            }
        } else {
            if (indent != first_indent) {
                new_para = true;
            }
        }

        if (new_para) {
            if (auto r = flush_paragraph(); !r) return r;
            para_prefix = line_prefix;
            first_indent = indent;
            other_indent = indent;
        }

        tokenize_line(trimmed, opts, para_words);
        ++para_lines;
    }

    if (auto r = flush_paragraph(); !r) return r;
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

    static constexpr std::array<coreutils::args::OptionSpec, 9> kSpecs = {{
        {'c', "crown-margin", coreutils::args::ArgRequirement::None, 'c'},
        {'p', "prefix", coreutils::args::ArgRequirement::Required, 'p'},
        {'s', "split-only", coreutils::args::ArgRequirement::None, 's'},
        {'t', "tagged-paragraph", coreutils::args::ArgRequirement::None, 't'},
        {'u', "uniform-spacing", coreutils::args::ArgRequirement::None, 'u'},
        {'w', "width", coreutils::args::ArgRequirement::Required, 'w'},
        {'g', "goal", coreutils::args::ArgRequirement::Required, 'g'},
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
        coreutils::print_version("fmt");
        return coreutils::exit_code::kSuccess;
    }

    Options opts;
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'c': opts.crown_margin = true; break;
            case 'p': opts.prefix = *opt.value; break;
            case 's': opts.split_only = true; break;
            case 't': opts.tagged_paragraph = true; break;
            case 'u': opts.uniform_spacing = true; break;
            case 'w': {
                auto w = coreutils::parse::parse_uint64(*opt.value);
                if (!w || *w == 0 || *w > 100000) {
                    coreutils::error_msg(prog, "invalid width: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.max_width = static_cast<int>(*w);
                break;
            }
            case 'g': {
                auto g = coreutils::parse::parse_uint64(*opt.value);
                if (!g || *g == 0 || *g > 100000) {
                    coreutils::error_msg(prog, "invalid goal width: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.goal_width = static_cast<int>(*g);
                break;
            }
            default: break;
        }
    }

    if (opts.goal_width && *opts.goal_width > opts.max_width) {
        coreutils::error_msg(prog, "goal width cannot be greater than max width");
        return coreutils::exit_code::kFailure;
    }

    std::vector<std::string> files = parsed->operands;
    if (files.empty()) {
        files.emplace_back("-");
    }

    int exit_status = coreutils::exit_code::kSuccess;
    for (const auto& path : files) {
        if (auto res = fmt_file(path, opts); !res) {
            coreutils::error_msg(prog, "{}", res.error());
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
