#include "coreutils/human.hpp"

#include <cmath>
#include <format>

namespace coreutils::human {

std::uint64_t scale_blocks(std::uint64_t bytes, std::uint64_t block_size, bool round_up) noexcept {
    if (block_size <= 1) return bytes;
    if (round_up) {
        return (bytes + block_size - 1) / block_size;
    }
    return bytes / block_size;
}

std::string format_size(std::uint64_t value, FormatOptions opts) {
    const double base = opts.si ? 1000.0 : 1024.0;
    static constexpr const char* kBinaryUnits[] = {"", "K", "M", "G", "T", "P", "E", "Z", "Y"};
    static constexpr const char* kSiUnits[]     = {"", "k", "M", "G", "T", "P", "E", "Z", "Y"};
    const auto* units = opts.si ? kSiUnits : kBinaryUnits;

    double scaled = static_cast<double>(value) * static_cast<double>(opts.block_size);
    int exp = 0;
    while (scaled >= base && exp < 8) {
        scaled /= base;
        ++exp;
    }

    if (exp == 0) {
        return std::format("{}", static_cast<std::uint64_t>(scaled));
    }

    std::string suffix = units[exp];
    if (opts.suffix_i && !opts.si) suffix.push_back('i');
    if (opts.suffix_B) suffix.push_back('B');
    std::string sep = opts.space_before_unit ? " " : "";

    if (scaled < 10.0) {
        double rounded = opts.round_up ? std::ceil(scaled * 10.0) / 10.0 : std::round(scaled * 10.0) / 10.0;
        if (rounded >= 10.0) {
            return std::format("{:.0f}{}{}", rounded, sep, suffix);
        }
        return std::format("{:.1f}{}{}", rounded, sep, suffix);
    }

    double rounded = opts.round_up ? std::ceil(scaled) : std::round(scaled);
    if (rounded >= base && exp < 8) {
        rounded /= base;
        ++exp;
        suffix = units[exp];
        if (opts.suffix_i && !opts.si) suffix.push_back('i');
        if (opts.suffix_B) suffix.push_back('B');
        return std::format("{:.1f}{}{}", rounded, sep, suffix);
    }
    return std::format("{:.0f}{}{}", rounded, sep, suffix);
}

} // namespace coreutils::human
