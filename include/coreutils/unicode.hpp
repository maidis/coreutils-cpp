#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace coreutils::unicode {

/// Decode one UTF-8 code point starting at `s[pos]` and advance `pos`.
/// Returns U+FFFD on malformed byte sequences (advancing by 1 byte).
[[nodiscard]] char32_t decode_utf8_next(std::string_view s, std::size_t& pos) noexcept;

/// Return terminal display column width of a Unicode code point (POSIX wcwidth semantics):
///   0 for combining marks / zero-width characters,
///   2 for East Asian Wide / Fullwidth and standard Emoji blocks,
///   1 for printable narrow characters,
///  -1 for control characters.
[[nodiscard]] int codepoint_width(char32_t cp) noexcept;

/// Compute total terminal display width of a UTF-8 string (handling tabs as `tab_width`).
[[nodiscard]] std::size_t utf8_display_width(std::string_view s, std::size_t tab_width = 8) noexcept;

/// Count Unicode scalar values (characters) in a UTF-8 byte sequence.
[[nodiscard]] std::size_t utf8_char_count(std::string_view s) noexcept;

} // namespace coreutils::unicode
