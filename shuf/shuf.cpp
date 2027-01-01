// shuf — generate random permutations.
// C++26 showcase: std::ranges::shuffle, std::mt19937_64, std::random_device, std::uniform_int_distribution.

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <optional>
#include <print>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool echo_mode = false;
    bool repeat = false;
    std::optional<std::size_t> head_count;
    std::optional<std::pair<std::int64_t, std::int64_t>> int_range;
    std::vector<std::string> operands;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: shuf [-er] [-n COUNT] [-i LO-HI] [FILE | ARG...]");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("shuf (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg == "-e") { echo_mode = true; continue; }
        if (!opts_done && arg == "-r") { repeat = true; continue; }
        if (!opts_done && arg == "-n" && i + 1 < args.size()) {
            const std::string_view v(args[++i]);
            std::size_t n = 0;
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), n);
            if (ec != std::errc{} || ptr != v.data() + v.size()) {
                std::println(stderr, "shuf: invalid line count '{}'", v);
                return 1;
            }
            head_count = n;
            continue;
        }
        if (!opts_done && arg == "-i" && i + 1 < args.size()) {
            const std::string_view v(args[++i]);
            const auto dash = v.find('-');
            std::int64_t lo = 0, hi = 0;
            bool ok = (dash != std::string_view::npos);
            if (ok) {
                const auto r1 = std::from_chars(v.data(), v.data() + dash, lo);
                const auto r2 = std::from_chars(v.data() + dash + 1, v.data() + v.size(), hi);
                ok = (r1.ec == std::errc{}) && r1.ptr == v.data() + dash &&
                     (r2.ec == std::errc{}) && r2.ptr == v.data() + v.size() && lo <= hi;
            }
            if (!ok) {
                std::println(stderr, "shuf: invalid input range '{}'", v);
                return 1;
            }
            int_range = {lo, hi};
            continue;
        }
        operands.emplace_back(arg);
    }

    std::vector<std::string> items;
    if (echo_mode) {
        items = std::move(operands);
    } else if (int_range) {
        for (std::int64_t x = int_range->first; x <= int_range->second; ++x) {
            items.push_back(std::to_string(x));
        }
    } else {
        std::ifstream fin;
        std::istream* in = &std::cin;
        if (!operands.empty() && operands[0] != "-") {
            fin.open(operands[0]);
            if (!fin) { std::println(stderr, "shuf: {}: No such file", operands[0]); return 1; }
            in = &fin;
        }
        std::string line;
        while (std::getline(*in, line)) items.push_back(std::move(line));
    }

    if (items.empty()) return 0;

    std::mt19937_64 rng(std::random_device{}());
    if (repeat) {
        std::uniform_int_distribution<std::size_t> dist(0, items.size() - 1);
        const std::size_t limit = head_count.value_or(items.size());
        for (std::size_t i = 0; i < limit; ++i) std::println("{}", items[dist(rng)]);
    } else {
        std::ranges::shuffle(items, rng);
        const std::size_t limit = std::min(items.size(), head_count.value_or(items.size()));
        for (std::size_t i = 0; i < limit; ++i) std::println("{}", items[i]);
    }
    return 0;
}
