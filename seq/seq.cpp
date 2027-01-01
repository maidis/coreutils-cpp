// seq — print a sequence of numbers.
// C++26 showcase: std::from_chars, std::format dynamic width/precision, std::print.

#include <algorithm>
#include <charconv>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

template <typename T>
concept HasFloatFromChars = std::floating_point<T> && requires(const char* p, T& v) {
    std::from_chars(p, p, v, std::chars_format::general);
};

std::size_t decimal_places(std::string_view s) noexcept {
    const auto dot = s.find('.');
    if (dot == std::string_view::npos) return 0;
    return s.size() - dot - 1;
}

bool parse_int(std::string_view s, std::int64_t& out) noexcept {
    if (s.starts_with('+')) s.remove_prefix(1);
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && ptr == s.data() + s.size();
}

template <std::floating_point T>
bool parse_double(std::string_view s, T& out) {
    if (s.empty()) return false;
    if constexpr (HasFloatFromChars<T>) {
        if (s.starts_with('+')) s.remove_prefix(1);
        auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), out, std::chars_format::general);
        return ec == std::errc{} && ptr == s.data() + s.size() && std::isfinite(out);
    } else {
        const std::string tmp(s);
        char* end = nullptr;
        out = static_cast<T>(std::strtod(tmp.c_str(), &end));
        return end == tmp.c_str() + tmp.size() && std::isfinite(out);
    }
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool equal_width = false;
    std::string_view sep = "\n";
    std::vector<std::string_view> nums;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: seq [-w] [-s SEP] [FIRST [INCREMENT]] LAST\nPrint numbers from FIRST to LAST.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("seq (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-w" || arg == "--equal-width")) { equal_width = true; continue; }
        if (!opts_done && (arg == "-s" || arg == "--separator") && i + 1 < args.size()) { sep = args[++i]; continue; }
        nums.push_back(arg);
    }

    if (nums.empty() || nums.size() > 3) {
        std::println(stderr, "seq: expected 1 to 3 numeric operands");
        return 1;
    }

    const std::string_view s_first = (nums.size() == 1) ? "1" : nums[0];
    const std::string_view s_step  = (nums.size() == 3) ? nums[1] : "1";
    const std::string_view s_last  = nums.back();

    // Fast exact integer path when all arguments are integers.
    std::int64_t i_first = 1, i_step = 1, i_last = 0;
    if (parse_int(s_first, i_first) && parse_int(s_step, i_step) && parse_int(s_last, i_last)) {
        if (i_step == 0) { std::println(stderr, "seq: zero increment"); return 1; }
        const std::size_t width = equal_width
            ? std::max(std::to_string(i_first).size(), std::to_string(i_last).size())
            : 0;
        bool first_out = true;
        for (std::int64_t v = i_first; (i_step > 0) ? (v <= i_last) : (v >= i_last); v += i_step) {
            if (!first_out) std::print("{}", sep);
            if (equal_width) std::print("{:0{}}", v, width);
            else std::print("{}", v);
            first_out = false;
            if ((i_step > 0 && v > i_last - i_step) || (i_step < 0 && v < i_last - i_step)) break;
        }
        if (!first_out) std::println("");
        return 0;
    }

    // Floating-point path
    double first = 1.0, step = 1.0, last = 0.0;
    if (!parse_double(s_first, first) || !parse_double(s_step, step) || !parse_double(s_last, last) || step == 0.0) {
        std::println(stderr, "seq: invalid floating-point argument");
        return 1;
    }
    const std::size_t prec = std::max({decimal_places(s_first), decimal_places(s_step), decimal_places(s_last)});
    const std::size_t width = equal_width
        ? std::max(std::format("{:.{}f}", first, prec).size(), std::format("{:.{}f}", last, prec).size())
        : 0;

    bool first_out = true;
    for (std::uint64_t k = 0;; ++k) {
        const double v = first + static_cast<double>(k) * step;
        if ((step > 0 && v > last + 1e-12) || (step < 0 && v < last - 1e-12)) break;
        if (!first_out) std::print("{}", sep);
        if (equal_width) std::print("{:0{}.{}f}", v, width, prec);
        else std::print("{:.{}f}", v, prec);
        first_out = false;
    }
    if (!first_out) std::println("");
    return 0;
}
