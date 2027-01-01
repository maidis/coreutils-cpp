// tr — translate, squeeze, and/or delete characters from standard input.
// C++26 showcase: std::array<unsigned char, 256> O(1) lookup table, std::numeric::iota, POSIX classes.

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <numeric>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

void append_class(std::string_view cls, std::string& out) {
    for (int c = 0; c < 256; ++c) {
        const auto uc = static_cast<unsigned char>(c);
        bool match = false;
        if (cls == "alnum") match = std::isalnum(uc) != 0;
        else if (cls == "alpha") match = std::isalpha(uc) != 0;
        else if (cls == "blank") match = (uc == ' ' || uc == '\t');
        else if (cls == "cntrl") match = std::iscntrl(uc) != 0;
        else if (cls == "digit") match = std::isdigit(uc) != 0;
        else if (cls == "graph") match = std::isgraph(uc) != 0;
        else if (cls == "lower") match = std::islower(uc) != 0;
        else if (cls == "print") match = std::isprint(uc) != 0;
        else if (cls == "punct") match = std::ispunct(uc) != 0;
        else if (cls == "space") match = std::isspace(uc) != 0;
        else if (cls == "upper") match = std::isupper(uc) != 0;
        else if (cls == "xdigit") match = std::isxdigit(uc) != 0;
        if (match) out.push_back(static_cast<char>(uc));
    }
}

std::string expand_set(std::string_view spec) {
    std::string out;
    for (std::size_t i = 0; i < spec.size(); ++i) {
        if (spec[i] == '[' && i + 2 < spec.size() && spec[i + 1] == ':') {
            if (const auto end = spec.find(":]", i + 2); end != std::string_view::npos) {
                append_class(spec.substr(i + 2, end - (i + 2)), out);
                i = end + 1;
                continue;
            }
        }
        auto read_char = [&](std::size_t& idx) -> unsigned char {
            if (spec[idx] == '\\' && idx + 1 < spec.size()) {
                switch (spec[++idx]) {
                    case 'n': return '\n';
                    case 't': return '\t';
                    case 'r': return '\r';
                    case '\\': return '\\';
                    default: return static_cast<unsigned char>(spec[idx]);
                }
            }
            return static_cast<unsigned char>(spec[idx]);
        };

        const unsigned char first = read_char(i);
        if (i + 2 < spec.size() && spec[i + 1] == '-') {
            i += 2;
            const unsigned char last = read_char(i);
            for (int c = first; c <= last; ++c) out.push_back(static_cast<char>(c));
        } else {
            out.push_back(static_cast<char>(first));
        }
    }
    return out;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool complement = false;
    bool del = false;
    bool squeeze = false;
    std::vector<std::string_view> sets;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: tr [-cds] SET1 [SET2]\nTranslate, squeeze, and/or delete characters from stdin.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("tr (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'c' || c == 'C') complement = true;
                else if (c == 'd') del = true;
                else if (c == 's') squeeze = true;
                else { std::println(stderr, "tr: invalid option -- '{}'", c); return 1; }
            }
            continue;
        }
        sets.push_back(arg);
    }

    if (sets.empty() || (!del && !squeeze && sets.size() < 2)) {
        std::println(stderr, "tr: missing operand");
        return 1;
    }

    std::string set1 = expand_set(sets[0]);
    if (complement) {
        std::array<bool, 256> present{};
        for (unsigned char c : set1) present[c] = true;
        set1.clear();
        for (int c = 0; c < 256; ++c) {
            if (!present[static_cast<std::size_t>(c)]) set1.push_back(static_cast<char>(c));
        }
    }
    const std::string set2 = (sets.size() >= 2) ? expand_set(sets[1]) : std::string{};

    std::array<bool, 256> delete_lut{};
    std::array<bool, 256> squeeze_lut{};
    std::array<unsigned char, 256> trans_lut{};
    std::iota(trans_lut.begin(), trans_lut.end(), static_cast<unsigned char>(0));

    if (del) {
        for (unsigned char c : set1) delete_lut[c] = true;
        if (squeeze) {
            for (unsigned char c : set2) squeeze_lut[c] = true;
        }
    } else if (!set2.empty()) {
        for (std::size_t i = 0; i < set1.size(); ++i) {
            const unsigned char dst = static_cast<unsigned char>(set2[std::min(i, set2.size() - 1)]);
            trans_lut[static_cast<unsigned char>(set1[i])] = dst;
        }
        if (squeeze) {
            for (unsigned char c : set2) squeeze_lut[c] = true;
        }
    } else if (squeeze) {
        for (unsigned char c : set1) squeeze_lut[c] = true;
    }

    std::array<char, 65536> in_buf{};
    if (!del && !squeeze) {
        // Fast path: in-place O(1) LUT translation with zero per-byte branches.
        while (const std::size_t n = std::fread(in_buf.data(), 1, in_buf.size(), stdin)) {
            for (std::size_t i = 0; i < n; ++i) {
                in_buf[i] = static_cast<char>(trans_lut[static_cast<unsigned char>(in_buf[i])]);
            }
            std::fwrite(in_buf.data(), 1, n, stdout);
        }
        std::fflush(stdout);
        return (std::ferror(stdin) || std::ferror(stdout)) ? 1 : 0;
    }

    std::string out_buf;
    out_buf.reserve(65536);
    int last_emitted = -1;

    while (const std::size_t n = std::fread(in_buf.data(), 1, in_buf.size(), stdin)) {
        out_buf.clear();
        for (std::size_t i = 0; i < n; ++i) {
            const unsigned char raw = static_cast<unsigned char>(in_buf[i]);
            if (delete_lut[raw]) continue;
            const unsigned char mapped = trans_lut[raw];
            if (squeeze_lut[mapped] && last_emitted == mapped) continue;
            out_buf.push_back(static_cast<char>(mapped));
            last_emitted = mapped;
        }
        std::fwrite(out_buf.data(), 1, out_buf.size(), stdout);
    }
    std::fflush(stdout);
    return (std::ferror(stdin) || std::ferror(stdout)) ? 1 : 0;
}
