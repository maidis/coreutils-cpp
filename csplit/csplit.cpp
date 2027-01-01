// csplit — split a file into sections determined by context lines or regular expressions.
// C++26 showcase: std::regex, std::format dynamic zero-padded names, std::from_chars, std::expected.

#include <charconv>
#include <cstdint>
#include <expected>
#include <format>
#include <fstream>
#include <iostream>
#include <print>
#include <regex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct Pattern {
    enum class Kind { LineNumber, RegexSplit, RegexSkip } kind = Kind::LineNumber;
    std::size_t line_no = 0;
    std::string regex_src;
    std::int64_t offset = 0;
    std::size_t repeat = 0;
    bool repeat_forever = false;
};

std::expected<Pattern, std::string> parse_pattern(std::string_view s) {
    if (s.empty()) return std::unexpected("empty pattern");
    Pattern p;
    if (s.front() == '/' || s.front() == '%') {
        const char delim = s.front();
        const auto close = s.rfind(delim);
        if (close == 0) return std::unexpected(std::format("missing closing '{}' in '{}'", delim, s));
        p.kind = (delim == '/') ? Pattern::Kind::RegexSplit : Pattern::Kind::RegexSkip;
        p.regex_src = std::string(s.substr(1, close - 1));
        const std::string_view rest = s.substr(close + 1);
        if (!rest.empty()) {
            std::string_view num = rest;
            if (num.starts_with('+')) num.remove_prefix(1);
            auto [ptr, ec] = std::from_chars(num.data(), num.data() + num.size(), p.offset);
            if (ec != std::errc{} || ptr != num.data() + num.size()) {
                return std::unexpected(std::format("invalid offset '{}'", rest));
            }
        }
        return p;
    }

    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), p.line_no);
    if (ec != std::errc{} || ptr != s.data() + s.size() || p.line_no == 0) {
        return std::unexpected(std::format("invalid line number '{}'", s));
    }
    p.kind = Pattern::Kind::LineNumber;
    return p;
}

bool write_chunk(const std::vector<std::string>& lines, std::size_t from, std::size_t to,
                 std::string_view prefix, int digits, std::size_t& file_idx,
                 bool silent, bool elide_empty) {
    if (elide_empty && from >= to) return true;
    const std::string name = std::format("{}{:0{}d}", prefix, file_idx++, digits);
    std::ofstream out(name, std::ios::binary);
    if (!out) {
        std::println(stderr, "csplit: cannot create '{}'", name);
        return false;
    }
    std::size_t bytes = 0;
    for (std::size_t i = from; i < to; ++i) {
        out.write(lines[i].data(), static_cast<std::streamsize>(lines[i].size()));
        bytes += lines[i].size();
    }
    if (!silent) std::println("{}", bytes);
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    std::string_view prefix = "xx";
    int digits = 2;
    bool silent = false;
    bool elide_empty = false;
    std::vector<std::string_view> pos;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: csplit [-sz] [-f PREFIX] [-n DIGITS] FILE PATTERN...\n"
                         "Split FILE into pieces by line numbers or /REGEXP/ patterns.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("csplit (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-s" || arg == "-q" || arg == "--silent" || arg == "--quiet")) { silent = true; continue; }
        if (!opts_done && (arg == "-z" || arg == "--elide-empty-files")) { elide_empty = true; continue; }
        if (!opts_done && (arg == "-f" || arg == "--prefix") && i + 1 < args.size()) { prefix = args[++i]; continue; }
        if (!opts_done && (arg == "-n" || arg == "--digits") && i + 1 < args.size()) {
            const std::string_view v(args[++i]);
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), digits);
            if (ec != std::errc{} || ptr != v.data() + v.size() || digits < 1 || digits > 12) {
                std::println(stderr, "csplit: invalid digits '{}'", v);
                return 1;
            }
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 's' || c == 'q') silent = true;
                else if (c == 'z') elide_empty = true;
                else { std::println(stderr, "csplit: invalid option -- '{}'", c); return 1; }
            }
            continue;
        }
        pos.push_back(arg);
    }

    if (pos.size() < 2) {
        std::println(stderr, "csplit: missing FILE or PATTERN");
        return 1;
    }

    std::vector<Pattern> patterns;
    for (std::size_t i = 1; i < pos.size(); ++i) {
        const std::string_view tok = pos[i];
        if (tok.starts_with('{') && tok.ends_with('}') && !patterns.empty()) {
            const std::string_view inner = tok.substr(1, tok.size() - 2);
            if (inner == "*") {
                patterns.back().repeat_forever = true;
            } else {
                std::size_t rep = 0;
                auto [ptr, ec] = std::from_chars(inner.data(), inner.data() + inner.size(), rep);
                if (ec != std::errc{} || ptr != inner.data() + inner.size()) {
                    std::println(stderr, "csplit: invalid repeat count '{}'", tok);
                    return 1;
                }
                patterns.back().repeat = rep;
            }
            continue;
        }
        auto parsed = parse_pattern(tok);
        if (!parsed) {
            std::println(stderr, "csplit: {}", parsed.error());
            return 1;
        }
        patterns.push_back(std::move(*parsed));
    }

    std::ifstream fin;
    std::istream* in = &std::cin;
    if (pos[0] != "-") {
        fin.open(std::string(pos[0]), std::ios::binary);
        if (!fin) { std::println(stderr, "csplit: {}: No such file", pos[0]); return 1; }
        in = &fin;
    }

    std::vector<std::string> lines;
    std::string line;
    while (std::getline(*in, line)) {
        if (!in->eof()) line.push_back('\n');
        lines.push_back(std::move(line));
    }

    std::size_t cur = 0;
    std::size_t file_idx = 0;

    for (const auto& pat : patterns) {
        std::regex re;
        if (pat.kind != Pattern::Kind::LineNumber) {
            try {
                re.assign(pat.regex_src);
            } catch (const std::regex_error& e) {
                std::println(stderr, "csplit: invalid regex '{}': {}", pat.regex_src, e.what());
                return 1;
            }
        }
        const std::size_t runs = pat.repeat_forever ? lines.size() + 1 : (pat.repeat + 1);
        for (std::size_t r = 0; r < runs; ++r) {
            std::size_t target = 0;
            if (pat.kind == Pattern::Kind::LineNumber) {
                const std::size_t step = pat.line_no;
                target = (r == 0) ? (step - 1) : (cur + step);
                if (target > lines.size() || target < cur) {
                    if (pat.repeat_forever) break;
                    std::println(stderr, "csplit: '{}': line number out of range", pat.line_no);
                    return 1;
                }
            } else {
                const std::size_t search_start = (r > 0 && cur < lines.size()) ? (cur + 1) : cur;
                std::size_t found = lines.size();
                for (std::size_t idx = search_start; idx < lines.size(); ++idx) {
                    std::string_view sv = lines[idx];
                    if (sv.ends_with('\n')) sv.remove_suffix(1);
                    if (std::regex_search(sv.begin(), sv.end(), re)) {
                        found = idx;
                        break;
                    }
                }
                if (found == lines.size()) {
                    if (pat.repeat_forever) break;
                    std::println(stderr, "csplit: '/{}/': match not found", pat.regex_src);
                    return 1;
                }
                const std::int64_t shifted = static_cast<std::int64_t>(found) + pat.offset;
                target = static_cast<std::size_t>(std::clamp<std::int64_t>(shifted, static_cast<std::int64_t>(cur),
                                                                           static_cast<std::int64_t>(lines.size())));
            }

            if (pat.kind != Pattern::Kind::RegexSkip) {
                if (!write_chunk(lines, cur, target, prefix, digits, file_idx, silent, elide_empty)) return 1;
            }
            cur = target;
            if (cur >= lines.size()) break;
        }
    }

    if (cur < lines.size() || !elide_empty) {
        if (!write_chunk(lines, cur, lines.size(), prefix, digits, file_idx, silent, elide_empty)) return 1;
    }
    return 0;
}
