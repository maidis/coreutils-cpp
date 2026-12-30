/**
 * @file printf.cpp
 * @brief GNU Coreutils `printf` — format and print data.
 *
 * Key C++26 concepts & idioms:
 *  - `std::string_view` scanning with zero-copy slicing of format directives.
 *  - `std::expected` / structured result structs for clean numeric & escape parsing.
 *  - `std::span` for passing argument lists safely without pointer arithmetic.
 *  - `constexpr` character-classification and UTF-8 encoding helpers.
 *  - Buffered binary-safe emission via `coreutils::io::write_all` so NUL bytes
 *    produced by `\0`, `%c`, or `%b` are preserved accurately.
 *
 * Algorithm & GNU compliance:
 *  - Supports `--help` and `--version` as sole arguments, and `--` to separate
 *    options from a format string starting with `-`.
 *  - Repeats the format string as many times as needed until all positional
 *    arguments are consumed (stopping after one pass if the format consumes
 *    no arguments, preventing infinite loops).
 *  - Full conversion specifier support:
 *      `%s`, `%b` (escape expansion with `\c` immediate termination),
 *      `%q` (POSIX / ANSI-C `$'...'` shell quoting), `%c`,
 *      `%d`/`%i`, `%u`, `%o`, `%x`/`%X`,
 *      `%f`/`%F`, `%e`/`%E`, `%g`/`%G`, `%a`/`%A`, `%%`.
 *  - Supports flags (`-`, `+`, `' '`, `#`, `0`), static and dynamic (`*`) field
 *    widths and precisions, and character constants (`'a` or `"a`, including
 *    multi-byte UTF-8 code points) for numeric conversions.
 *  - Supports `\\`, `\"`, `\a`, `\b`, `\e`, `\f`, `\n`, `\r`, `\t`, `\v`,
 *    `\NNN` (format) / `\0NNN` (`%b`), `\xHH`, `\uHHHH`, and `\UHHHHHHHH`.
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <cctype>
#include <cerrno>
#include <cinttypes>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <limits>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

void print_help(std::string_view prog) {
    std::println(
        "Usage: {} FORMAT [ARGUMENT]...\n"
        "  or:  {} OPTION\n"
        "Print ARGUMENT(s) according to FORMAT, or execute according to OPTION:\n"
        "\n"
        "      --help        display this help and exit\n"
        "      --version     output version information and exit\n"
        "\n"
        "FORMAT controls the output as in C printf.  Interpreted sequences are:\n"
        "\n"
        "  \\\"      double quote\n"
        "  \\\\      backslash\n"
        "  \\a      alert (BEL)\n"
        "  \\b      backspace\n"
        "  \\c      produce no further output (in %b)\n"
        "  \\e      escape\n"
        "  \\f      form feed\n"
        "  \\n      new line\n"
        "  \\r      carriage return\n"
        "  \\t      horizontal tab\n"
        "  \\v      vertical tab\n"
        "  \\NNN    byte with octal value NNN (1 to 3 digits)\n"
        "  \\xHH    byte with hexadecimal value HH (1 to 2 digits)\n"
        "  \\uHHHH  Unicode (ISO/IEC 10646) character with hex value HHHH (4 digits)\n"
        "  \\UHHHHHHHH  Unicode character with hex value HHHHHHHH (8 digits)\n"
        "  %%      a single %\n"
        "  %b      ARGUMENT as a string with '\\' escapes interpreted\n"
        "  %q      ARGUMENT is printed in a format that can be reused as shell input\n"
        "\n"
        "and all C format specifications ending with one of diouxXfeEgGaAcs, with\n"
        "ARGUMENTs converted to proper type first.  Variable widths are handled.",
        prog, prog);
}

[[nodiscard]] constexpr int hex_val(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

[[nodiscard]] constexpr bool is_octal(char c) noexcept {
    return c >= '0' && c <= '7';
}

/// Encode a Unicode scalar value into UTF-8 bytes.
void append_utf8(std::string& out, std::uint32_t cp) {
    if (cp <= 0x7FU) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFU) {
        out.push_back(static_cast<char>(0xC0U | ((cp >> 6) & 0x1FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp <= 0xFFFFU) {
        out.push_back(static_cast<char>(0xE0U | ((cp >> 12) & 0x0FU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp <= 0x10FFFFU) {
        out.push_back(static_cast<char>(0xF0U | ((cp >> 18) & 0x07U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 12) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    }
}

/// Decode one UTF-8 code point from `s` starting at index 0.
/// Returns `{code_point, bytes_consumed}`. Falls back to raw byte if invalid UTF-8.
[[nodiscard]] std::pair<std::uint32_t, std::size_t> decode_utf8_char(std::string_view s) noexcept {
    if (s.empty()) {
        return {0U, 0U};
    }
    const auto b0 = static_cast<unsigned char>(s[0]);
    if (b0 < 0x80U) {
        return {b0, 1U};
    }
    if ((b0 & 0xE0U) == 0xC0U && s.size() >= 2) {
        const auto b1 = static_cast<unsigned char>(s[1]);
        if ((b1 & 0xC0U) == 0x80U) {
            const std::uint32_t cp = ((static_cast<std::uint32_t>(b0 & 0x1FU)) << 6) | (b1 & 0x3FU);
            if (cp >= 0x80U) return {cp, 2U};
        }
    } else if ((b0 & 0xF0U) == 0xE0U && s.size() >= 3) {
        const auto b1 = static_cast<unsigned char>(s[1]);
        const auto b2 = static_cast<unsigned char>(s[2]);
        if ((b1 & 0xC0U) == 0x80U && (b2 & 0xC0U) == 0x80U) {
            const std::uint32_t cp =
                (static_cast<std::uint32_t>(b0 & 0x0FU) << 12) |
                (static_cast<std::uint32_t>(b1 & 0x3FU) << 6) |
                (b2 & 0x3FU);
            if (cp >= 0x800U && !(cp >= 0xD800U && cp <= 0xDFFFU)) return {cp, 3U};
        }
    } else if ((b0 & 0xF8U) == 0xF0U && s.size() >= 4) {
        const auto b1 = static_cast<unsigned char>(s[1]);
        const auto b2 = static_cast<unsigned char>(s[2]);
        const auto b3 = static_cast<unsigned char>(s[3]);
        if ((b1 & 0xC0U) == 0x80U && (b2 & 0xC0U) == 0x80U && (b3 & 0xC0U) == 0x80U) {
            const std::uint32_t cp =
                (static_cast<std::uint32_t>(b0 & 0x07U) << 18) |
                (static_cast<std::uint32_t>(b1 & 0x3FU) << 12) |
                (static_cast<std::uint32_t>(b2 & 0x3FU) << 6) |
                (b3 & 0x3FU);
            if (cp >= 0x10000U && cp <= 0x10FFFFU) return {cp, 4U};
        }
    }
    return {b0, 1U};
}

/// Shell-quote `s` per GNU `printf '%q'`.
[[nodiscard]] std::string shell_quote(std::string_view s) {
    if (s.empty()) {
        return "''";
    }

    auto is_safe_unquoted = [](unsigned char c) noexcept -> bool {
        return (c >= 'a' && c <= 'z') ||
               (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') ||
               c == '_' || c == '/' || c == '.' || c == '-' ||
               c == '+' || c == ',' || c == ':' || c == '@' || c == '%';
    };

    bool all_safe = true;
    bool needs_ansi_c = false;
    for (const char ch : s) {
        const auto uc = static_cast<unsigned char>(ch);
        if (!is_safe_unquoted(uc)) {
            all_safe = false;
        }
        if (uc < 0x20U || uc >= 0x7FU) {
            needs_ansi_c = true;
        }
    }

    if (all_safe) {
        return std::string(s);
    }

    if (!needs_ansi_c) {
        // Pure printable ASCII: single-quote, escaping internal single quotes as '\''.
        std::string out;
        out.reserve(s.size() + 4);
        out.push_back('\'');
        for (const char ch : s) {
            if (ch == '\'') {
                out.append("'\\''");
            } else {
                out.push_back(ch);
            }
        }
        out.push_back('\'');
        return out;
    }

    // Contains control characters or non-ASCII bytes: ANSI-C $'...' quoting.
    std::string out;
    out.reserve(s.size() * 2 + 4);
    out.append("$'");
    for (const char ch : s) {
        const auto uc = static_cast<unsigned char>(ch);
        switch (ch) {
            case '\\': out.append("\\\\"); break;
            case '\'': out.append("\\'"); break;
            case '\a': out.append("\\a"); break;
            case '\b': out.append("\\b"); break;
            case '\x1B': out.append("\\e"); break;
            case '\f': out.append("\\f"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            case '\v': out.append("\\v"); break;
            default:
                if (uc >= 0x20U && uc < 0x7FU) {
                    out.push_back(ch);
                } else {
                    out.append(std::format("\\{:03o}", static_cast<unsigned int>(uc)));
                }
                break;
        }
    }
    out.push_back('\'');
    return out;
}

/// Execution context for a GNU `printf` run.
struct PrintfEngine {
    std::string_view prog;
    std::span<const std::string_view> args;
    std::size_t arg_idx = 0;
    std::string output = {};
    int exit_status = coreutils::exit_code::kSuccess;
    bool stopped = false;

    /// Consume the next positional argument, or return empty string if exhausted.
    [[nodiscard]] std::string_view next_arg() noexcept {
        if (arg_idx < args.size()) {
            return args[arg_idx++];
        }
        return {};
    }

    /// Parse a single backslash escape sequence starting at `s[i] == '\\'`.
    /// Advances `i` to the last consumed index of the escape.
    void process_escape(std::string_view s, std::size_t& i, bool is_percent_b, std::string& dst) {
        if (i + 1 >= s.size()) {
            dst.push_back('\\');
            return;
        }

        const char next = s[++i];
        switch (next) {
            case '\\': dst.push_back('\\'); return;
            case '"':  dst.push_back('"'); return;
            case 'a':  dst.push_back('\a'); return;
            case 'b':  dst.push_back('\b'); return;
            case 'e':  dst.push_back('\x1B'); return;
            case 'f':  dst.push_back('\f'); return;
            case 'n':  dst.push_back('\n'); return;
            case 'r':  dst.push_back('\r'); return;
            case 't':  dst.push_back('\t'); return;
            case 'v':  dst.push_back('\v'); return;
            case 'c':
                if (is_percent_b) {
                    stopped = true;
                } else {
                    dst.push_back('\\');
                    dst.push_back('c');
                }
                return;
            case 'x': {
                int val = 0;
                int digits = 0;
                while (digits < 2 && i + 1 < s.size()) {
                    const int h = hex_val(s[i + 1]);
                    if (h < 0) break;
                    val = (val << 4) | h;
                    ++i;
                    ++digits;
                }
                if (digits == 0) {
                    coreutils::error_msg(prog, "missing hexadecimal number in escape");
                    exit_status = coreutils::exit_code::kFailure;
                    dst.push_back('\\');
                    dst.push_back('x');
                } else {
                    dst.push_back(static_cast<char>(val & 0xFF));
                }
                return;
            }
            case 'u':
            case 'U': {
                const int need = (next == 'u') ? 4 : 8;
                std::uint32_t cp = 0;
                int digits = 0;
                while (digits < need && i + 1 < s.size()) {
                    const int h = hex_val(s[i + 1]);
                    if (h < 0) break;
                    cp = (cp << 4) | static_cast<std::uint32_t>(h);
                    ++i;
                    ++digits;
                }
                if (digits < need) {
                    coreutils::error_msg(prog, "missing hexadecimal number in escape");
                    exit_status = coreutils::exit_code::kFailure;
                    return;
                }
                if ((cp >= 0xD800U && cp <= 0xDFFFU) || cp > 0x10FFFFU) {
                    coreutils::error_msg(prog, "invalid universal character name \\{}{:0{}X}",
                                         next, cp, need);
                    exit_status = coreutils::exit_code::kFailure;
                    return;
                }
                append_utf8(dst, cp);
                return;
            }
            default:
                if (is_octal(next)) {
                    int val = 0;
                    int digits = 0;
                    if (is_percent_b && next == '0') {
                        // In %b, \0NNN skips the leading '0' and reads up to 3 octal digits.
                        while (digits < 3 && i + 1 < s.size() && is_octal(s[i + 1])) {
                            val = (val << 3) | (s[++i] - '0');
                            ++digits;
                        }
                    } else {
                        val = next - '0';
                        digits = 1;
                        while (digits < 3 && i + 1 < s.size() && is_octal(s[i + 1])) {
                            val = (val << 3) | (s[++i] - '0');
                            ++digits;
                        }
                    }
                    dst.push_back(static_cast<char>(val & 0xFF));
                } else {
                    dst.push_back('\\');
                    dst.push_back(next);
                }
                return;
        }
    }

    void verify_numeric(std::string_view raw, const char* start, const char* endptr, int err) {
        if (endptr == start) {
            coreutils::error_msg(prog, "'{}': expected a numeric value", raw);
            exit_status = coreutils::exit_code::kFailure;
        } else if (err != 0) {
            coreutils::error_msg(prog, "'{}': {}", raw, coreutils::io::errno_message(err));
            exit_status = coreutils::exit_code::kFailure;
        } else if (*endptr != '\0') {
            coreutils::error_msg(prog, "'{}': value not completely converted", raw);
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    [[nodiscard]] std::int64_t parse_signed(std::string_view raw) {
        if (raw.empty()) return 0;
        if ((raw[0] == '\'' || raw[0] == '"') && raw.size() >= 2) {
            const auto [cp, consumed] = decode_utf8_char(raw.substr(1));
            if (1 + consumed < raw.size()) {
                coreutils::error_msg(prog, "warning: {}: character(s) following character constant have been ignored",
                                     raw.substr(1 + consumed));
            }
            return static_cast<std::int64_t>(cp);
        }

        std::string copy(raw);
        char* endptr = nullptr;
        errno = 0;
        const long long val = std::strtoll(copy.c_str(), &endptr, 0);
        verify_numeric(raw, copy.c_str(), endptr, errno);
        return static_cast<std::int64_t>(val);
    }

    [[nodiscard]] std::uint64_t parse_unsigned(std::string_view raw) {
        if (raw.empty()) return 0;
        if ((raw[0] == '\'' || raw[0] == '"') && raw.size() >= 2) {
            const auto [cp, consumed] = decode_utf8_char(raw.substr(1));
            if (1 + consumed < raw.size()) {
                coreutils::error_msg(prog, "warning: {}: character(s) following character constant have been ignored",
                                     raw.substr(1 + consumed));
            }
            return static_cast<std::uint64_t>(cp);
        }

        std::string copy(raw);
        char* endptr = nullptr;
        errno = 0;
        const unsigned long long val = std::strtoull(copy.c_str(), &endptr, 0);
        verify_numeric(raw, copy.c_str(), endptr, errno);
        return static_cast<std::uint64_t>(val);
    }

    [[nodiscard]] long double parse_float(std::string_view raw) {
        if (raw.empty()) return 0.0L;
        if ((raw[0] == '\'' || raw[0] == '"') && raw.size() >= 2) {
            const auto [cp, consumed] = decode_utf8_char(raw.substr(1));
            if (1 + consumed < raw.size()) {
                coreutils::error_msg(prog, "warning: {}: character(s) following character constant have been ignored",
                                     raw.substr(1 + consumed));
            }
            return static_cast<long double>(cp);
        }

        std::string copy(raw);
        char* endptr = nullptr;
        errno = 0;
        const long double val = std::strtold(copy.c_str(), &endptr);
        verify_numeric(raw, copy.c_str(), endptr, errno);
        return val;
    }

    /// Parse a dynamic `*` width or precision argument, clamped safely to `int`.
    [[nodiscard]] int parse_star_int(std::string_view kind) {
        if (arg_idx >= args.size()) {
            return 0;
        }
        const std::string_view raw = next_arg();
        const std::int64_t v = parse_signed(raw);
        if (v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max()) {
            coreutils::error_msg(prog, "invalid {}: '{}'", kind, raw);
            exit_status = coreutils::exit_code::kFailure;
            return v < 0 ? std::numeric_limits<int>::min() : std::numeric_limits<int>::max();
        }
        return static_cast<int>(v);
    }

    /// Format a string value with optional width, precision, and left-alignment.
    void append_formatted_string(std::string_view sv, bool left_align, int width, std::optional<int> precision) {
        if (precision && *precision >= 0 && static_cast<std::size_t>(*precision) < sv.size()) {
            sv = sv.substr(0, static_cast<std::size_t>(*precision));
        }
        const std::size_t pad = (width > 0 && static_cast<std::size_t>(width) > sv.size())
                                    ? (static_cast<std::size_t>(width) - sv.size())
                                    : 0;
        if (!left_align && pad > 0) {
            output.append(pad, ' ');
        }
        output.append(sv);
        if (left_align && pad > 0) {
            output.append(pad, ' ');
        }
    }

    /// Invoke `std::snprintf` safely with a dynamically sized buffer.
    template <typename Value>
    void append_snprintf(const std::string& c_fmt, Value val) {
        char stack_buf[128];
        const int needed = std::snprintf(stack_buf, sizeof(stack_buf), c_fmt.c_str(), val);
        if (needed < 0) {
            exit_status = coreutils::exit_code::kFailure;
            return;
        }
        const auto len = static_cast<std::size_t>(needed);
        if (len < sizeof(stack_buf)) {
            output.append(stack_buf, len);
        } else {
            std::string heap_buf(len + 1, '\0');
            const int written = std::snprintf(heap_buf.data(), heap_buf.size(), c_fmt.c_str(), val);
            if (written > 0) {
                output.append(heap_buf.data(), static_cast<std::size_t>(written));
            }
        }
    }

    /// Execute one pass over `fmt`. Returns false on fatal invalid directive.
    [[nodiscard]] bool run_pass(std::string_view fmt) {
        for (std::size_t i = 0; i < fmt.size() && !stopped; ++i) {
            const char ch = fmt[i];
            if (ch == '\\') {
                process_escape(fmt, i, false, output);
                continue;
            }
            if (ch != '%') {
                output.push_back(ch);
                continue;
            }

            const std::size_t spec_start = i;
            if (i + 1 >= fmt.size()) {
                coreutils::error_msg(prog, "{}: invalid conversion specification", fmt.substr(spec_start));
                exit_status = coreutils::exit_code::kFailure;
                return false;
            }

            if (fmt[i + 1] == '%') {
                output.push_back('%');
                ++i;
                continue;
            }

            ++i; // move past '%'

            // 1. Flags: -, +, ' ', #, 0, '
            bool flag_minus = false;
            bool flag_plus = false;
            bool flag_space = false;
            bool flag_hash = false;
            bool flag_zero = false;
            while (i < fmt.size()) {
                const char f = fmt[i];
                if (f == '-') flag_minus = true;
                else if (f == '+') flag_plus = true;
                else if (f == ' ') flag_space = true;
                else if (f == '#') flag_hash = true;
                else if (f == '0') flag_zero = true;
                else if (f == '\'') { /* accepted GNU thousands-grouping flag */ }
                else break;
                ++i;
            }

            // 2. Field width: '*' or digits
            int width = 0;
            bool has_width = false;
            if (i < fmt.size() && fmt[i] == '*') {
                has_width = true;
                ++i;
                width = parse_star_int("field width");
                if (width < 0) {
                    flag_minus = true;
                    width = (width == std::numeric_limits<int>::min()) ? std::numeric_limits<int>::max() : -width;
                }
            } else {
                while (i < fmt.size() && fmt[i] >= '0' && fmt[i] <= '9') {
                    has_width = true;
                    if (width < 100'000'000) {
                        width = width * 10 + (fmt[i] - '0');
                    }
                    ++i;
                }
            }

            // 3. Precision: '.' followed by '*' or digits
            std::optional<int> precision;
            if (i < fmt.size() && fmt[i] == '.') {
                ++i;
                if (i < fmt.size() && fmt[i] == '*') {
                    ++i;
                    const int p = parse_star_int("precision");
                    if (p >= 0) {
                        precision = p;
                    }
                } else {
                    int p = 0;
                    while (i < fmt.size() && fmt[i] >= '0' && fmt[i] <= '9') {
                        if (p < 100'000'000) {
                            p = p * 10 + (fmt[i] - '0');
                        }
                        ++i;
                    }
                    precision = p;
                }
            }

            // 4. Optional C length modifiers (accepted silently if someone writes %lld, %zu, etc.)
            while (i < fmt.size() && (fmt[i] == 'l' || fmt[i] == 'h' || fmt[i] == 'j' ||
                                      fmt[i] == 'z' || fmt[i] == 't' || fmt[i] == 'L')) {
                ++i;
            }

            if (i >= fmt.size()) {
                coreutils::error_msg(prog, "{}: invalid conversion specification", fmt.substr(spec_start));
                exit_status = coreutils::exit_code::kFailure;
                return false;
            }

            const char conv = fmt[i];

            // Build sanitized C format string for numeric conversions.
            auto make_numeric_fmt = [&](bool allow_plus_space, bool allow_hash,
                                        bool is_int, const char* len_mod, char spec_char) -> std::string {
                std::string f = "%";
                if (flag_minus) f.push_back('-');
                if (allow_plus_space) {
                    if (flag_plus) f.push_back('+');
                    else if (flag_space) f.push_back(' ');
                }
                if (allow_hash && flag_hash) f.push_back('#');
                if (flag_zero && !flag_minus && !(is_int && precision.has_value())) {
                    f.push_back('0');
                }
                if (has_width) {
                    f.append(std::to_string(width));
                }
                if (precision.has_value()) {
                    f.push_back('.');
                    f.append(std::to_string(*precision));
                }
                f.append(len_mod);
                f.push_back(spec_char);
                return f;
            };

            switch (conv) {
                case 's': {
                    const std::string_view arg = next_arg();
                    append_formatted_string(arg, flag_minus, has_width ? width : 0, precision);
                    break;
                }
                case 'b': {
                    const std::string_view arg = next_arg();
                    std::string expanded;
                    expanded.reserve(arg.size());
                    for (std::size_t k = 0; k < arg.size() && !stopped; ++k) {
                        if (arg[k] == '\\') {
                            process_escape(arg, k, true, expanded);
                        } else {
                            expanded.push_back(arg[k]);
                        }
                    }
                    append_formatted_string(expanded, flag_minus, has_width ? width : 0, precision);
                    break;
                }
                case 'q': {
                    const std::string_view arg = next_arg();
                    const std::string quoted = shell_quote(arg);
                    append_formatted_string(quoted, flag_minus, has_width ? width : 0, precision);
                    break;
                }
                case 'c': {
                    const std::string_view arg = next_arg();
                    const char c = arg.empty() ? '\0' : arg[0];
                    const std::size_t pad = (has_width && width > 1) ? static_cast<std::size_t>(width - 1) : 0;
                    if (!flag_minus && pad > 0) output.append(pad, ' ');
                    output.push_back(c);
                    if (flag_minus && pad > 0) output.append(pad, ' ');
                    break;
                }
                case 'd':
                case 'i': {
                    const std::string_view arg = next_arg();
                    const auto val = static_cast<long long>(parse_signed(arg));
                    const std::string c_fmt = make_numeric_fmt(true, false, true, "ll", conv);
                    append_snprintf(c_fmt, val);
                    break;
                }
                case 'u': {
                    const std::string_view arg = next_arg();
                    const auto val = static_cast<unsigned long long>(parse_unsigned(arg));
                    const std::string c_fmt = make_numeric_fmt(false, false, true, "ll", 'u');
                    append_snprintf(c_fmt, val);
                    break;
                }
                case 'o':
                case 'x':
                case 'X': {
                    const std::string_view arg = next_arg();
                    const auto val = static_cast<unsigned long long>(parse_unsigned(arg));
                    const std::string c_fmt = make_numeric_fmt(false, true, true, "ll", conv);
                    append_snprintf(c_fmt, val);
                    break;
                }
                case 'f':
                case 'F':
                case 'e':
                case 'E':
                case 'g':
                case 'G':
                case 'a':
                case 'A': {
                    const std::string_view arg = next_arg();
                    const long double val = parse_float(arg);
                    const std::string c_fmt = make_numeric_fmt(true, true, false, "L", conv);
                    append_snprintf(c_fmt, val);
                    break;
                }
                default: {
                    coreutils::error_msg(prog, "{}: invalid conversion specification",
                                         fmt.substr(spec_start, i - spec_start + 1));
                    exit_status = coreutils::exit_code::kFailure;
                    return false;
                }
            }
        }
        return true;
    }
};

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "printf");

    if (argc == 2) {
        const std::string_view arg(argv[1]);
        if (arg == "--help") {
            print_help(prog);
            return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                            : coreutils::exit_code::kFailure;
        }
        if (arg == "--version") {
            coreutils::print_version("printf");
            return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                            : coreutils::exit_code::kFailure;
        }
    }

    int idx = 1;
    if (idx < argc && std::string_view(argv[idx]) == "--") {
        ++idx;
    }

    if (idx >= argc) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const std::string_view format_str(argv[idx++]);
    std::vector<std::string_view> arg_list;
    arg_list.reserve(static_cast<std::size_t>(argc - idx));
    for (int i = idx; i < argc; ++i) {
        arg_list.emplace_back(argv[i]);
    }

    PrintfEngine engine{
        .prog = prog,
        .args = arg_list,
    };
    engine.output.reserve(256);

    // Repeat the format string until all arguments are consumed (or until a pass consumes none).
    do {
        const std::size_t prev_idx = engine.arg_idx;
        if (!engine.run_pass(format_str)) {
            break;
        }
        if (engine.stopped || engine.arg_idx == prev_idx) {
            break;
        }
    } while (engine.arg_idx < engine.args.size());

    if (!engine.output.empty()) {
        if (auto res = coreutils::io::write_all(stdout, engine.output); !res) {
            coreutils::error_msg(prog, "write error: {}", res.error());
            return coreutils::exit_code::kFailure;
        }
    }

    if (std::fflush(stdout) != 0) {
        coreutils::error_msg(prog, "write error");
        return coreutils::exit_code::kFailure;
    }
    return engine.exit_status;
}
