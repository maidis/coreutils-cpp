// sort — sort lines of text files.
// C++26 showcase: std::ranges::{sort, stable_sort, is_sorted}, natural version sort (-V),
//                 numeric (-n), case-insensitive (-f), field key (-k/-t), unique (-u).

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <concepts>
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
    bool human = false;         // -h
    bool version = false;       // -V
    bool ignore_case = false;   // -f
    bool ignore_blanks = false; // -b
    bool reverse = false;       // -r
    bool unique = false;        // -u
    bool check = false;         // -c
    std::optional<char> sep;    // -t
    std::size_t key_field = 0;  // -k N[,M][flags] (1-based; 0 = whole line)
    std::optional<std::string> output; // -o
};

template <typename T>
concept HasFloatFromChars = std::floating_point<T> && requires(const char* p, T& v) {
    std::from_chars(p, p, v, std::chars_format::general);
};

template <std::floating_point T>
T parse_leading_float(std::string_view s, std::size_t* consumed = nullptr) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    T val = 0;
    if constexpr (HasFloatFromChars<T>) {
        std::string_view work = s;
        const bool had_plus = work.starts_with('+');
        if (had_plus) work.remove_prefix(1);
        auto [ptr, ec] = std::from_chars(work.data(), work.data() + work.size(), val, std::chars_format::general);
        if (consumed) *consumed = (ec == std::errc{}) ? static_cast<std::size_t>(ptr - work.data()) + (had_plus ? 1 : 0) : 0;
    } else {
        const std::string tmp(s);
        char* end = nullptr;
        val = static_cast<T>(std::strtod(tmp.c_str(), &end));
        if (consumed) *consumed = static_cast<std::size_t>(end - tmp.c_str());
    }
    return val;
}

double parse_human_num(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    std::size_t n = 0;
    const double val = parse_leading_float<double>(s, &n);
    if (n < s.size()) {
        double mult = 1.0;
        switch (s[n]) {
            case 'K': case 'k': mult = 1024.0; break;
            case 'M': case 'm': mult = 1048576.0; break;
            case 'G': case 'g': mult = 1073741824.0; break;
            case 'T': case 't': mult = 1099511627776.0; break;
            case 'P': case 'p': mult = 1125899906842624.0; break;
            case 'E': case 'e': mult = 1152921504606846976.0; break;
            default: break;
        }
        return val * mult;
    }
    return val;
}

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
    if (opts.human) {
        const double va = parse_human_num(a);
        const double vb = parse_human_num(b);
        cmp = (va < vb) ? -1 : (va > vb ? 1 : 0);
    } else if (opts.numeric) {
        const double va = parse_leading_float<double>(a);
        const double vb = parse_leading_float<double>(b);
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
            std::println("Usage: sort [-nhVfbruc] [-t SEP] [-k FIELD[,END][FLAGS]] [-o FILE] [FILE]...");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("sort (coreutils-cpp C++26)"); return 0; }
        auto parse_key = [&](std::string_view s) -> bool {
            auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), opts.key_field);
            if (ec != std::errc{} || opts.key_field == 0) {
                std::println(stderr, "sort: invalid key '{}'", s);
                return false;
            }
            for (const char* p = ptr; p < s.data() + s.size(); ++p) {
                if (*p == 'n') opts.numeric = true;
                else if (*p == 'h') opts.human = true;
                else if (*p == 'r') opts.reverse = true;
                else if (*p == 'f') opts.ignore_case = true;
                else if (*p == 'b') opts.ignore_blanks = true;
                else if (*p == 'V') opts.version = true;
            }
            return true;
        };
        if (!opts_done && arg == "-t" && i + 1 < args.size()) {
            const std::string_view s(args[++i]);
            if (s.size() != 1) { std::println(stderr, "sort: separator must be 1 char"); return 2; }
            opts.sep = s[0];
            continue;
        }
        if (!opts_done && arg.starts_with("-t") && arg.size() > 2) {
            if (arg.size() != 3) { std::println(stderr, "sort: separator must be 1 char"); return 2; }
            opts.sep = arg[2];
            continue;
        }
        if (!opts_done && arg == "-k" && i + 1 < args.size()) {
            if (!parse_key(args[++i])) return 2;
            continue;
        }
        if (!opts_done && arg.starts_with("-k") && arg.size() > 2) {
            if (!parse_key(arg.substr(2))) return 2;
            continue;
        }
        if (!opts_done && arg == "-o" && i + 1 < args.size()) {
            opts.output = std::string(args[++i]);
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'n') opts.numeric = true;
                else if (c == 'h') opts.human = true;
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
        if (!opts_done && arg.starts_with("--")) {
            std::println(stderr, "sort: unrecognized option '{}'", arg);
            return 2;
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
