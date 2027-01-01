// sort — sort lines of text files.
// C++26 showcase: std::ranges::{sort, stable_sort, is_sorted}, natural version sort (-V),
//                 numeric (-n), case-insensitive (-f), field key (-k/-t), unique (-u).

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <print>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct Options {
    bool numeric = false;       // -n
    bool version = false;       // -V
    bool ignore_case = false;   // -f
    bool ignore_blanks = false; // -b
    bool reverse = false;       // -r
    bool unique = false;        // -u
    bool check = false;         // -c
    std::optional<char> sep;    // -t
    std::size_t key_field = 0;  // -k N (1-based; 0 = whole line)
    std::optional<std::string> output; // -o
};

std::string_view extract_field(std::string_view line, std::size_t field_1based, std::optional<char> sep) noexcept {
    if (field_1based == 0) return line;
    std::size_t pos = 0;
    if (sep) {
        for (std::size_t f = 1; f < field_1based; ++f) {
            const auto hit = line.find(*sep, pos);
            if (hit == std::string_view::npos) return {};
            pos = hit + 1;
        }
        const auto end = line.find(*sep, pos);
        return (end == std::string_view::npos) ? line.substr(pos) : line.substr(pos, end - pos);
    }
    for (std::size_t f = 1; f < field_1based; ++f) {
        while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
        while (pos < line.size() && line[pos] != ' ' && line[pos] != '\t') ++pos;
    }
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
    const std::size_t start = pos;
    while (pos < line.size() && line[pos] != ' ' && line[pos] != '\t') ++pos;
    return line.substr(start, pos - start);
}

int compare_version(std::string_view a, std::string_view b) noexcept {
    std::size_t ia = 0, ib = 0;
    auto is_dig = [](char c) { return c >= '0' && c <= '9'; };
    while (ia < a.size() && ib < b.size()) {
        if (is_dig(a[ia]) && is_dig(b[ib])) {
            while (ia < a.size() && a[ia] == '0') ++ia;
            while (ib < b.size() && b[ib] == '0') ++ib;
            const std::size_t sa = ia, sb = ib;
            while (ia < a.size() && is_dig(a[ia])) ++ia;
            while (ib < b.size() && is_dig(b[ib])) ++ib;
            const auto na = a.substr(sa, ia - sa), nb = b.substr(sb, ib - sb);
            if (na.size() != nb.size()) return na.size() < nb.size() ? -1 : 1;
            if (const int c = na.compare(nb); c != 0) return c < 0 ? -1 : 1;
        } else {
            if (a[ia] != b[ib]) return static_cast<unsigned char>(a[ia]) < static_cast<unsigned char>(b[ib]) ? -1 : 1;
            ++ia; ++ib;
        }
    }
    if (ia < a.size()) return 1;
    if (ib < b.size()) return -1;
    return 0;
}

int compare_keys(std::string_view a, std::string_view b, const Options& opts) {
    a = extract_field(a, opts.key_field, opts.sep);
    b = extract_field(b, opts.key_field, opts.sep);
    if (opts.ignore_blanks) {
        while (!a.empty() && (a.front() == ' ' || a.front() == '\t')) a.remove_prefix(1);
        while (!b.empty() && (b.front() == ' ' || b.front() == '\t')) b.remove_prefix(1);
    }

    int cmp = 0;
    if (opts.numeric) {
        const std::string sa(a), sb(b);
        const double va = std::strtod(sa.c_str(), nullptr);
        const double vb = std::strtod(sb.c_str(), nullptr);
        cmp = (va < vb) ? -1 : (va > vb ? 1 : 0);
    } else if (opts.version) {
        cmp = compare_version(a, b);
    } else if (opts.ignore_case) {
        const std::size_t n = std::min(a.size(), b.size());
        for (std::size_t i = 0; i < n; ++i) {
            const int ca = std::toupper(static_cast<unsigned char>(a[i]));
            const int cb = std::toupper(static_cast<unsigned char>(b[i]));
            if (ca != cb) { cmp = (ca < cb) ? -1 : 1; break; }
        }
        if (cmp == 0 && a.size() != b.size()) cmp = (a.size() < b.size()) ? -1 : 1;
    } else {
        const int c = a.compare(b);
        cmp = (c < 0) ? -1 : (c > 0 ? 1 : 0);
    }
    return opts.reverse ? -cmp : cmp;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    Options opts{};
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: sort [-nVfbruc] [-t SEP] [-k FIELD] [-o FILE] [FILE]...");
            return 0;
        }
        if (!opts_done && arg =="--version") { std::println("sort (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg == "-t" && i + 1 < args.size()) {
            const std::string_view s(args[++i]);
            if (s.size() != 1) { std::println(stderr, "sort: separator must be 1 char"); return 2; }
            opts.sep = s[0];
            continue;
        }
        if (!opts_done && arg == "-k" && i + 1 < args.size()) {
            const std::string_view s(args[++i]);
            auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), opts.key_field);
            if (ec != std::errc{} || opts.key_field == 0) { std::println(stderr, "sort: invalid key '{}'", s); return 2; }
            continue;
        }
        if (!opts_done && arg == "-o" && i + 1 < args.size()) {
            opts.output = std::string(args[++i]);
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'n') opts.numeric = true;
                else if (c == 'V') opts.version = true;
                else if (c == 'f') opts.ignore_case = true;
                else if (c == 'b') opts.ignore_blanks = true;
                else if (c == 'r') opts.reverse = true;
                else if (c == 'u') opts.unique = true;
                else if (c == 'c') opts.check = true;
                else { std::println(stderr, "sort: invalid option -- '{}'", c); return 2; }
            }
            continue;
        }
        files.push_back(arg);
    }
    if (files.empty()) files.push_back("-");

    std::vector<std::string> lines;
    for (std::string_view path : files) {
        std::ifstream fin;
        std::istream* in = &std::cin;
        if (path != "-") {
            fin.open(std::string(path));
            if (!fin) { std::println(stderr, "sort: cannot read '{}'", path); return 2; }
            in = &fin;
        }
        std::string line;
        while (std::getline(*in, line)) lines.push_back(std::move(line));
    }

    auto less = [&](const std::string& a, const std::string& b) {
        if (const int c = compare_keys(a, b, opts); c != 0) return c < 0;
        if (opts.unique) return false;
        return opts.reverse ? (a > b) : (a < b);
    };

    if (opts.check) {
        for (std::size_t i = 1; i < lines.size(); ++i) {
            const int c = compare_keys(lines[i - 1], lines[i], opts);
            if (opts.unique ? (c >= 0) : (c > 0)) {
                std::println(stderr, "sort: disorder at line {}: {}", i + 1, lines[i]);
                return 1;
            }
        }
        return 0;
    }

    if (opts.unique) std::ranges::stable_sort(lines, less);
    else std::ranges::sort(lines, less);

    std::ofstream fout;
    std::ostream* out = &std::cout;
    if (opts.output) {
        fout.open(*opts.output);
        if (!fout) { std::println(stderr, "sort: cannot open '{}'", *opts.output); return 2; }
        out = &fout;
    }

    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (opts.unique && i > 0 && compare_keys(lines[i - 1], lines[i], opts) == 0) continue;
        *out << lines[i] << '\n';
    }
    return 0;
}
