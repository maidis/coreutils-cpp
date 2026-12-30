#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

namespace coreutils::parse {

/// Parse a signed 64-bit integer strictly (rejecting trailing garbage or overflow).
[[nodiscard]] std::expected<std::int64_t, std::string>
parse_int64(std::string_view s, int base = 10);

/// Parse an unsigned 64-bit integer strictly.
[[nodiscard]] std::expected<std::uint64_t, std::string>
parse_uint64(std::string_view s, int base = 10);

/// Parse a double strictly (accepts standard decimal, hex float, inf, nan).
[[nodiscard]] std::expected<double, std::string>
parse_double(std::string_view s);

/// Parse a GNU size specification with optional suffixes:
///   b (512), c (1), w (2),
///   kB (1000), K/KiB (1024), MB (1000^2), M/MiB (1024^2),
///   GB (1000^3), G/GiB (1024^3), TB (1000^4), T/TiB (1024^4),
///   PB (1000^5), P/PiB (1024^5), EB (1000^6), E/EiB (1024^6).
[[nodiscard]] std::expected<std::uint64_t, std::string>
parse_size(std::string_view s);

/// Parse a GNU duration string like "1.5", "2s", "3.5m", "1h", "0.5d", "inf".
/// Returns duration in seconds as double (non-negative).
[[nodiscard]] std::expected<double, std::string>
parse_duration_seconds(std::string_view s);

/// Parse a POSIX/GNU chmod mode string (either octal like "0755" or symbolic like "u+rwx,go-w,a=rX")
/// and apply it to `current_mode`.
/// `is_dir` controls the behavior of capital 'X' (execute only if dir or already executable).
/// `umask_val` is used when no who-specifier ([ugoa]) is given.
[[nodiscard]] std::expected<std::uint32_t, std::string>
apply_chmod_mode(std::string_view mode_spec, std::uint32_t current_mode, bool is_dir, std::uint32_t umask_val = 0022);

/// Parse a flexible GNU date/time string (ISO 8601, @epoch, RFC 2822, relative like "yesterday",
/// "+2 days", "next monday", etc.) into a Unix timestamp (seconds + nanoseconds).
struct Timestamp {
    std::int64_t seconds = 0;
    std::int32_t nanoseconds = 0;
};

[[nodiscard]] std::expected<Timestamp, std::string>
parse_date_string(std::string_view s, std::optional<Timestamp> now = std::nullopt);

/// Parse backslash escapes as used by printf / echo -e / tr (e.g., \n, \t, \0nnn, \xHH, \uHHHH, \UHHHHHHHH).
/// If `stop_on_backslash_c` is true, sets `*stopped = true` and halts upon encountering `\c`.
[[nodiscard]] std::string
unescape_string(std::string_view s, bool octal_zero_prefix = false, bool* stopped = nullptr);

} // namespace coreutils::parse
