#pragma once

#include <cstdint>
#include <string>

namespace coreutils::human {

/// Options controlling human-readable byte size formatting (GNU human_readable).
struct FormatOptions {
    bool si = false;           ///< Use powers of 1000 instead of 1024 (--si).
    bool round_up = true;      ///< GNU df/du/ls round up by default.
    bool space_before_unit = false;
    bool suffix_i = false;     ///< Append 'i' for binary units (Ki, Mi, ...).
    bool suffix_B = false;     ///< Append 'B' (KB, KiB, ...).
    std::uint64_t block_size = 1; ///< Scale input blocks by this multiplier.
};

/// Format a byte count into a compact human-readable string (e.g., "4.0K", "12M", "1.5G").
[[nodiscard]] std::string format_size(std::uint64_t value, FormatOptions opts = {});

/// Format an unsigned integer scaled by block_size (rounded up when round_up is true).
[[nodiscard]] std::uint64_t scale_blocks(std::uint64_t bytes, std::uint64_t block_size, bool round_up = true) noexcept;

} // namespace coreutils::human
