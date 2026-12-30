#include "coreutils/unicode.hpp"

#include <algorithm>
#include <array>

namespace coreutils::unicode {

namespace {

struct Range {
    char32_t lo;
    char32_t hi;
};

// Compact Unicode combining / zero-width ranges (sorted for binary search)
constexpr std::array<Range, 28> kZeroWidthRanges = {{
    {0x0300, 0x036F}, // Combining Diacritical Marks
    {0x0483, 0x0489}, // Cyrillic combining
    {0x0591, 0x05BD}, // Hebrew accents
    {0x0610, 0x061A}, // Arabic combining
    {0x064B, 0x065F}, // Arabic harakat
    {0x0670, 0x0670},
    {0x06D6, 0x06DC},
    {0x06DF, 0x06E4},
    {0x06E7, 0x06E8},
    {0x06EA, 0x06ED},
    {0x0730, 0x074A},
    {0x0900, 0x0902},
    {0x093C, 0x093C},
    {0x0941, 0x0948},
    {0x094D, 0x094D},
    {0x1AB0, 0x1AFF}, // Combining Diacritical Marks Extended
    {0x1DC0, 0x1DFF}, // Combining Diacritical Marks Supplement
    {0x200B, 0x200F}, // Zero-width space, ZWNJ, ZWJ, LRM, RLM
    {0x202A, 0x202E}, // Bidi controls
    {0x2060, 0x206F}, // Word joiner & invisible operators
    {0x20D0, 0x20FF}, // Combining Marks for Symbols
    {0xFE00, 0xFE0F}, // Variation Selectors
    {0xFE20, 0xFE2F}, // Combining Half Marks
    {0xFEFF, 0xFEFF}, // BOM / ZWNBSP
    {0xE0100, 0xE01EF}, // Variation Selectors Supplement
    {0x1D167, 0x1D169},
    {0x1D17B, 0x1D182},
    {0x1D185, 0x1D18B},
}};

// East Asian Wide / Fullwidth + Emoji presentation blocks (sorted)
constexpr std::array<Range, 22> kWideRanges = {{
    {0x1100, 0x115F}, // Hangul Jamo init. consonants
    {0x231A, 0x231B}, // Watch, Hourglass
    {0x2329, 0x232A}, // Angle brackets
    {0x23E9, 0x23F3}, // Media/timer symbols
    {0x25FD, 0x25FE},
    {0x2614, 0x2615},
    {0x2648, 0x2653},
    {0x267F, 0x267F},
    {0x2693, 0x2693},
    {0x26A1, 0x26A1},
    {0x26AA, 0x26AB},
    {0x26BD, 0x26BE},
    {0x26C4, 0x26C5},
    {0x26CE, 0x26CE},
    {0x26D4, 0x26D4},
    {0x26EA, 0x26EA},
    {0x26F2, 0x26F3},
    {0x26F5, 0x26F5},
    {0x26FA, 0x26FA},
    {0x26FD, 0x26FD},
    {0x2705, 0x2705},
    {0x270A, 0x270B},
}};

template <std::size_t N>
[[nodiscard]] constexpr bool in_ranges(const std::array<Range, N>& ranges, char32_t cp) noexcept {
    for (const auto& r : ranges) {
        if (cp >= r.lo && cp <= r.hi) return true;
    }
    return false;
}

} // namespace

char32_t decode_utf8_next(std::string_view s, std::size_t& pos) noexcept {
    if (pos >= s.size()) return 0;
    const unsigned char b0 = static_cast<unsigned char>(s[pos]);
    if (b0 < 0x80) {
        ++pos;
        return static_cast<char32_t>(b0);
    }
    if ((b0 & 0xE0) == 0xC0 && pos + 1 < s.size()) {
        const unsigned char b1 = static_cast<unsigned char>(s[pos + 1]);
        if ((b1 & 0xC0) == 0x80) {
            const char32_t cp = (static_cast<char32_t>(b0 & 0x1F) << 6) | static_cast<char32_t>(b1 & 0x3F);
            if (cp >= 0x80) {
                pos += 2;
                return cp;
            }
        }
    } else if ((b0 & 0xF0) == 0xE0 && pos + 2 < s.size()) {
        const unsigned char b1 = static_cast<unsigned char>(s[pos + 1]);
        const unsigned char b2 = static_cast<unsigned char>(s[pos + 2]);
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80) {
            const char32_t cp = (static_cast<char32_t>(b0 & 0x0F) << 12) |
                                (static_cast<char32_t>(b1 & 0x3F) << 6) |
                                static_cast<char32_t>(b2 & 0x3F);
            if (cp >= 0x800 && !(cp >= 0xD800 && cp <= 0xDFFF)) {
                pos += 3;
                return cp;
            }
        }
    } else if ((b0 & 0xF8) == 0xF0 && pos + 3 < s.size()) {
        const unsigned char b1 = static_cast<unsigned char>(s[pos + 1]);
        const unsigned char b2 = static_cast<unsigned char>(s[pos + 2]);
        const unsigned char b3 = static_cast<unsigned char>(s[pos + 3]);
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80 && (b3 & 0xC0) == 0x80) {
            const char32_t cp = (static_cast<char32_t>(b0 & 0x07) << 18) |
                                (static_cast<char32_t>(b1 & 0x3F) << 12) |
                                (static_cast<char32_t>(b2 & 0x3F) << 6) |
                                static_cast<char32_t>(b3 & 0x3F);
            if (cp >= 0x10000 && cp <= 0x10FFFF) {
                pos += 4;
                return cp;
            }
        }
    }
    ++pos;
    return 0xFFFD;
}

int codepoint_width(char32_t cp) noexcept {
    if (cp == 0) return 0;
    if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) return -1;
    if (cp < 0x0300) return 1; // Fast path for ASCII + Latin + Greek/Cyrillic base letters
    if (in_ranges(kZeroWidthRanges, cp)) return 0;
    // Major CJK / Hangul / Fullwidth / Emoji wide blocks
    if ((cp >= 0x2E80 && cp <= 0xA4CF && cp != 0x303F) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) ||
        (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0xFE10 && cp <= 0xFE19) ||
        (cp >= 0xFE30 && cp <= 0xFE6F) ||
        (cp >= 0xFF00 && cp <= 0xFF60) ||
        (cp >= 0xFFE0 && cp <= 0xFFE6) ||
        (cp >= 0x1F300 && cp <= 0x1FAFF) ||
        (cp >= 0x20000 && cp <= 0x3FFFD) ||
        in_ranges(kWideRanges, cp)) {
        return 2;
    }
    return 1;
}

std::size_t utf8_display_width(std::string_view s, std::size_t tab_width) noexcept {
    std::size_t col = 0;
    std::size_t pos = 0;
    while (pos < s.size()) {
        const char32_t cp = decode_utf8_next(s, pos);
        if (cp == '\t') {
            col += tab_width - (col % tab_width);
        } else if (cp == '\b') {
            if (col > 0) --col;
        } else {
            const int w = codepoint_width(cp);
            if (w > 0) col += static_cast<std::size_t>(w);
        }
    }
    return col;
}

std::size_t utf8_char_count(std::string_view s) noexcept {
    std::size_t count = 0;
    std::size_t pos = 0;
    while (pos < s.size()) {
        (void)decode_utf8_next(s, pos);
        ++count;
    }
    return count;
}

} // namespace coreutils::unicode
