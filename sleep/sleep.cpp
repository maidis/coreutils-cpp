// sleep — delay for a specified amount of time.
// C++26 showcase: std::chrono::duration<double>, std::this_thread::sleep_for,
//                 concepts + if constexpr for portable std::from_chars, std::expected.

#include <charconv>
#include <chrono>
#include <cmath>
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
concept HasFloatFromChars = requires(const char* p, T& v) {
    std::from_chars(p, p, v, std::chars_format::general);
};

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
    if constexpr (HasFloatFromChars<double>) {
        if (arg.starts_with('+')) arg.remove_prefix(1);
        auto [ptr, ec] = std::from_chars(arg.data(), arg.data() + arg.size(), value);
        if (ec != std::errc{} || ptr != arg.data() + arg.size()) {
            return std::unexpected(std::format("invalid time interval '{}'", arg));
        }
    } else {
        std::string tmp(arg);
        char* end = nullptr;
        value = std::strtod(tmp.c_str(), &end);
        if (end != tmp.c_str() + tmp.size()) {
            return std::unexpected(std::format("invalid time interval '{}'", arg));
        }
    }
    if (std::isnan(value) || value < 0.0) {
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
