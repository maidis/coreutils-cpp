// numfmt — convert numbers from/to human-readable SI/IEC strings.
// C++26 showcase: std::expected, std::format, std::array suffix table, std::println.

#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <format>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum class Scale { None, Si, Iec, IecI, Auto };

std::expected<double, std::string> parse_human(std::string_view s, Scale from) {
    if (s.empty()) return std::unexpected("empty number");
    if (from == Scale::None) {
        const std::string tmp(s);
        char* end = nullptr;
        const double v = std::strtod(tmp.c_str(), &end);
        if (end != tmp.c_str() + tmp.size()) return std::unexpected(std::format("invalid number '{}'", s));
        return v;
    }

    bool has_i = false;
    if (s.size() >= 2 && s.back() == 'i') { has_i = true; s.remove_suffix(1); }
    int power = 0;
    if (!s.empty()) {
        switch (s.back()) {
            case 'K': case 'k': power = 1; s.remove_suffix(1); break;
            case 'M': power = 2; s.remove_suffix(1); break;
            case 'G': power = 3; s.remove_suffix(1); break;
            case 'T': power = 4; s.remove_suffix(1); break;
            case 'P': power = 5; s.remove_suffix(1); break;
            case 'E': power = 6; s.remove_suffix(1); break;
            default: break;
        }
    }
    const std::string tmp(s);
    char* end = nullptr;
    const double base_val = std::strtod(tmp.c_str(), &end);
    if (tmp.empty() || end != tmp.c_str() + tmp.size()) {
        return std::unexpected(std::format("invalid number '{}'", s));
    }
    const double unit = (from == Scale::Si || (from == Scale::Auto && !has_i)) ? 1000.0 : 1024.0;
    return base_val * std::pow(unit, power);
}

std::string format_human(double value, Scale to) {
    if (to == Scale::None) {
        if (std::floor(value) == value && std::abs(value) < 1e15) {
            return std::format("{:.0f}", value);
        }
        return std::format("{:g}", value);
    }
    const double base = (to == Scale::Si) ? 1000.0 : 1024.0;
    constexpr std::array units{"", "K", "M", "G", "T", "P", "E"};
    double v = value;
    std::size_t idx = 0;
    while (std::abs(v) >= base && idx + 1 < units.size()) {
        v /= base;
        ++idx;
    }
    if (idx == 0) return std::format("{:.0f}", v);
    const std::string suf = std::string(units[idx]) + (to == Scale::IecI ? "i" : "");
    return (std::abs(v) < 10.0) ? std::format("{:.1f}{}", v, suf)
                                : std::format("{:.0f}{}", v, suf);
}

Scale parse_scale(std::string_view s) {
    if (s == "si") return Scale::Si;
    if (s == "iec") return Scale::Iec;
    if (s == "iec-i") return Scale::IecI;
    if (s == "auto") return Scale::Auto;
    return Scale::None;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    Scale from = Scale::None;
    Scale to = Scale::None;
    int padding = 0;
    std::vector<std::string_view> numbers;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: numfmt [--from=UNIT] [--to=UNIT] [--padding=N] [NUMBER]...");
            return 0;
        }
        if (!opts_done && arg =="--version") { std::println("numfmt (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg.starts_with("--from=")) { from = parse_scale(arg.substr(7)); continue; }
        if (!opts_done && arg.starts_with("--to=")) { to = parse_scale(arg.substr(5)); continue; }
        if (!opts_done && arg.starts_with("--padding=")) {
            const std::string_view v = arg.substr(10);
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), padding);
            if (ec != std::errc{} || ptr != v.data() + v.size()) {
                std::println(stderr, "numfmt: invalid padding value '{}'", v);
                return 1;
            }
            continue;
        }
        numbers.push_back(arg);
    }

    auto emit = [&](std::string_view tok) -> bool {
        auto val = parse_human(tok, from);
        if (!val) { std::println(stderr, "numfmt: {}", val.error()); return false; }
        const std::string s = format_human(*val, to);
        if (padding > 0) std::println("{:>{}}", s, padding);
        else if (padding < 0) std::println("{:<{}}", s, -padding);
        else std::println("{}", s);
        return true;
    };

    int status = 0;
    if (numbers.empty()) {
        std::string tok;
        while (std::cin >> tok) {
            if (!emit(tok)) status = 1;
        }
    } else {
        for (std::string_view tok : numbers) {
            if (!emit(tok)) status = 1;
        }
    }
    return status;
}
