// fmt — simple optimal paragraph formatter (Knuth-Plass dynamic programming).
// C++26 showcase: dynamic programming with std::vector, std::from_chars, std::println.

#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <print>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

void format_paragraph(const std::vector<std::string>& words, std::size_t width, std::string_view indent) {
    if (words.empty()) return;
    const std::size_t n = words.size();
    const std::size_t avail = (width > indent.size()) ? (width - indent.size()) : 1;

    // Classic Knuth-Plass DP: dp[i] = minimum raggedness cost to format words[i..n).
    constexpr std::int64_t kInf = std::numeric_limits<std::int64_t>::max() / 4;
    std::vector<std::int64_t> dp(n + 1, kInf);
    std::vector<std::size_t> next_break(n + 1, n);
    dp[n] = 0;

    for (std::size_t i = n; i-- > 0;) {
        std::size_t len = 0;
        for (std::size_t j = i; j < n; ++j) {
            len += (j == i ? 0 : 1) + words[j].size();
            if (len > avail && j > i) break;
            const std::int64_t slack = (j + 1 == n) ? 0 : static_cast<std::int64_t>(avail > len ? avail - len : 0);
            const std::int64_t cost = slack * slack + dp[j + 1];
            if (cost < dp[i]) {
                dp[i] = cost;
                next_break[i] = j + 1;
            }
        }
    }

    for (std::size_t i = 0; i < n; i = next_break[i]) {
        std::string line(indent);
        for (std::size_t j = i; j < next_break[i]; ++j) {
            if (j > i) line.push_back(' ');
            line += words[j];
        }
        std::println("{}", line);
    }
}

void fmt_stream(std::istream& in, std::size_t width) {
    std::vector<std::string> para;
    std::string indent;
    std::string line;

    auto flush = [&]() {
        if (!para.empty()) {
            format_paragraph(para, width, indent);
            para.clear();
            indent.clear();
        }
    };

    while (std::getline(in, line)) {
        const auto first_nb = line.find_first_not_of(" \t");
        if (first_nb == std::string::npos) {
            flush();
            std::println("");
            continue;
        }
        const std::string cur_indent = line.substr(0, first_nb);
        if (!para.empty() && cur_indent != indent) flush();
        if (para.empty()) indent = cur_indent;

        std::istringstream iss(line);
        std::string word;
        while (iss >> word) para.push_back(std::move(word));
    }
    flush();
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    std::size_t width = 75;
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: fmt [-w WIDTH] [FILE]...\nReformat each paragraph in FILE(s) optimally.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("fmt (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg == "-w" && i + 1 < args.size()) {
            const std::string_view v(args[++i]);
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), width);
            if (ec != std::errc{} || ptr != v.data() + v.size() || width == 0) {
                std::println(stderr, "fmt: invalid width '{}'", v);
                return 1;
            }
            continue;
        }
        files.push_back(arg);
    }
    if (files.empty()) files.push_back("-");

    int status = 0;
    for (std::string_view path : files) {
        if (path == "-") {
            fmt_stream(std::cin, width);
        } else {
            std::ifstream in{std::string(path)};
            if (!in) {
                std::println(stderr, "fmt: cannot open '{}'", path);
                status = 1;
                continue;
            }
            fmt_stream(in, width);
        }
    }
    return status;
}
