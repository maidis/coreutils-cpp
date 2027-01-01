// sleep — delay for a specified amount of time.
// C++26 showcase: std::chrono::duration<double>, std::this_thread::sleep_for,
//                 concepts + if constexpr for portable std::from_chars, std::expected.

#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <concepts>
#include <cstdlib>
#include <expected>
#include <format>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <thread>

namespace {

template <typename T>
concept HasFloatFromChars = std::floating_point<T> && requires(const char* p, T& v) {
    std::from_chars(p, p, v, std::chars_format::general);
};

// Function template ensures the discarded `if constexpr` branch is dependent
// and never instantiated on standard libraries lacking floating-point from_chars.
template <std::floating_point T>
bool parse_float(std::string_view s, T& value) {
    if constexpr (HasFloatFromChars<T>) {
        if (s.starts_with('+')) s.remove_prefix(1);
        auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value, std::chars_format::general);
        return ec == std::errc{} && ptr == s.data() + s.size();
    } else {
        const std::string tmp(s);
        char* end = nullptr;
        value = static_cast<T>(std::strtod(tmp.c_str(), &end));
        return !tmp.empty() && end == tmp.c_str() + tmp.size();
    }
}

std::expected<double, std::string> parse_seconds(std::string_view arg) {
    if (arg.empty()) return std::unexpected("empty duration");

    double multiplier = 1.0;
    if (arg.size() > 1 || std::isalpha(static_cast<unsigned char>(arg.back()))) {
        switch (arg.back()) {
            case 's': multiplier = 1.0;     arg.remove_suffix(1); break;
            case 'm': multiplier = 60.0;    arg.remove_suffix(1); break;
            case 'h': multiplier = 3600.0;  arg.remove_suffix(1); break;
            case 'd': multiplier = 86400.0; arg.remove_suffix(1); break;
            default: break;
        }
    }

    double value = 0.0;
    if (!parse_float(arg, value) || std::isnan(value) || value < 0.0) {
        return std::unexpected(std::format("invalid time interval '{}'", arg));
    }
    return value * multiplier;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    if (argc == 2 && std::string_view(args[1]) == "--help") {
        std::println("Usage: sleep NUMBER[SUFFIX]...\nPause for NUMBER seconds (suffix: s, m, h, d).");
        return 0;
    }
    if (argc == 2 && std::string_view(args[1]) == "--version") { std::println("sleep (coreutils-cpp C++26)"); return 0; }
    if (argc < 2) {
        std::println(stderr, "sleep: missing operand");
        return 1;
    }

    double total_seconds = 0.0;
    for (std::size_t i = 1; i < args.size(); ++i) {
        auto secs = parse_seconds(args[i]);
        if (!secs) {
            std::println(stderr, "sleep: {}", secs.error());
            return 1;
        }
        total_seconds += *secs;
    }

    std::this_thread::sleep_for(std::chrono::duration<double>(total_seconds));
    return 0;
}
