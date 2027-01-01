// printf — format and print data using pure C++26 std::vformat.
// C++26 showcase: std::vformat + std::make_format_args (zero C snprintf!), std::from_chars, std::span.

#include <algorithm>
#include <charconv>
#include <concepts>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>

namespace {

constexpr int hex_val(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool decode_escapes(std::string_view s, std::string& out, bool allow_c_stop) {
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 >= s.size()) {
            out.push_back(s[i]);
            continue;
        }
        switch (const char next = s[++i]) {
            case '\\': out.push_back('\\'); break;
            case 'a':  out.push_back('\a'); break;
            case 'b':  out.push_back('\b'); break;
            case 'c':  if (allow_c_stop) return true; out += "\\c"; break;
            case 'e':  out.push_back('\x1B'); break;
            case 'f':  out.push_back('\f'); break;
            case 'n':  out.push_back('\n'); break;
            case 'r':  out.push_back('\r'); break;
            case 't':  out.push_back('\t'); break;
            case 'v':  out.push_back('\v'); break;
            case 'x': {
                int v = 0, d = 0;
                while (d < 2 && i + 1 < s.size() && hex_val(s[i + 1]) >= 0) {
                    v = v * 16 + hex_val(s[++i]);
                    ++d;
                }
                if (d > 0) out.push_back(static_cast<char>(v));
                else out += "\\x";
                break;
            }
            default:
                if (next >= '0' && next <= '7') {
                    int v = next - '0';
                    for (int d = 1; d < 3 && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '7'; ++d) {
                        v = v * 8 + (s[++i] - '0');
                    }
                    out.push_back(static_cast<char>(v & 0xFF));
                } else {
                    out.push_back('\\');
                    out.push_back(next);
                }
                break;
        }
    }
    return false;
}

std::int64_t parse_int_arg(std::string_view s) {
    if (s.empty()) return 0;
    if ((s[0] == '\'' || s[0] == '"') && s.size() >= 2) {
        return static_cast<unsigned char>(s[1]);
    }
    std::int64_t v = 0;
    int base = 10;
    std::string_view work = s;
    bool neg = false;
    if (work.starts_with('-')) { neg = true; work.remove_prefix(1); }
    else if (work.starts_with('+')) { work.remove_prefix(1); }
    if (work.starts_with("0x") || work.starts_with("0X")) { base = 16; work.remove_prefix(2); }
    else if (work.size() > 1 && work.starts_with('0')) { base = 8; }
    std::from_chars(work.data(), work.data() + work.size(), v, base);
    return neg ? -v : v;
}

template <typename T>
concept HasFloatFromChars = std::floating_point<T> && requires(const char* p, T& v) {
    std::from_chars(p, p, v, std::chars_format::general);
};

template <std::floating_point T>
T parse_float_arg(std::string_view s) {
    if (s.empty()) return T{0};
    if ((s[0] == '\'' || s[0] == '"') && s.size() >= 2) {
        return static_cast<T>(static_cast<unsigned char>(s[1]));
    }
    T val = 0;
    if constexpr (HasFloatFromChars<T>) {
        if (s.starts_with('+')) s.remove_prefix(1);
        std::from_chars(s.data(), s.data() + s.size(), val, std::chars_format::general);
    } else {
        const std::string tmp(s);
        val = static_cast<T>(std::strtod(tmp.c_str(), nullptr));
    }
    return val;
}

double parse_double_arg(std::string_view s) { return parse_float_arg<double>(s); }

std::string build_std_spec(std::string_view flags, std::string_view width, std::string_view prec, char conv) {
    const bool left = flags.find('-') != std::string_view::npos;
    const bool plus = flags.find('+') != std::string_view::npos;
    const bool space = flags.find(' ') != std::string_view::npos;
    const bool alt = flags.find('#') != std::string_view::npos;
    const bool zero = !left && flags.find('0') != std::string_view::npos;

    std::string s = "{:";
    if (conv == 's') {
        if (left) s.push_back('<');
        else if (!width.empty()) s.push_back('>');
        s += width;
        s += prec;
        s.push_back('s');
        s.push_back('}');
        return s;
    }

    const bool is_unsigned = (conv == 'u' || conv == 'o' || conv == 'x' || conv == 'X');
    const bool is_float = (conv == 'f' || conv == 'F' || conv == 'e' || conv == 'E' || conv == 'g' || conv == 'G');

    if (left) s.push_back('<');
    if (!is_unsigned) {
        if (plus) s.push_back('+');
        else if (space) s.push_back(' ');
    }
    if (alt && (conv == 'o' || conv == 'x' || conv == 'X' || is_float)) s.push_back('#');
    if (zero) s.push_back('0');
    s += width;
    if (is_float) s += prec;
    s.push_back((conv == 'i' || conv == 'u') ? 'd' : conv);
    s.push_back('}');
    return s;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    if (argc == 2 && std::string_view(args[1]) == "--help") {
        std::println("Usage: printf FORMAT [ARGUMENT]...\nFormat and print ARGUMENT(s) according to FORMAT.");
        return 0;
    }
    if (argc == 2 && std::string_view(args[1]) == "--version") { std::println("printf (coreutils-cpp C++26)"); return 0; }
    if (argc < 2) {
        std::println(stderr, "printf: missing operand");
        return 1;
    }

    const std::string_view fmt(args[1]);
    std::size_t arg_idx = 2;
    auto next_arg = [&]() -> std::string_view {
        return (arg_idx < args.size()) ? std::string_view(args[arg_idx++]) : std::string_view{};
    };

    std::string out;
    bool stopped = false;

    do {
        const std::size_t start_arg = arg_idx;
        for (std::size_t i = 0; i < fmt.size() && !stopped; ++i) {
            if (fmt[i] == '\\') {
                std::size_t end = i + 1;
                if (end < fmt.size()) {
                    if (fmt[end] == 'x') end = std::min(fmt.size(), end + 3);
                    else if (fmt[end] >= '0' && fmt[end] <= '7') {
                        while (end < fmt.size() && end < i + 4 && fmt[end] >= '0' && fmt[end] <= '7') ++end;
                    } else {
                        ++end;
                    }
                }
                decode_escapes(fmt.substr(i, end - i), out, false);
                i = end - 1;
                continue;
            }
            if (fmt[i] != '%') {
                out.push_back(fmt[i]);
                continue;
            }
            if (i + 1 < fmt.size() && fmt[i + 1] == '%') {
                out.push_back('%');
                ++i;
                continue;
            }

            // Parse POSIX printf specifier: %[flags][width][.prec]conv -> std::vformat spec
            ++i;
            const std::size_t f_start = i;
            while (i < fmt.size() && std::string_view("-+ #0").find(fmt[i]) != std::string_view::npos) ++i;
            const std::string_view flags = fmt.substr(f_start, i - f_start);

            const std::size_t w_start = i;
            while (i < fmt.size() && fmt[i] >= '0' && fmt[i] <= '9') ++i;
            const std::string_view width = fmt.substr(w_start, i - w_start);

            std::string_view prec;
            if (i < fmt.size() && fmt[i] == '.') {
                const std::size_t p_start = i++;
                while (i < fmt.size() && fmt[i] >= '0' && fmt[i] <= '9') ++i;
                prec = fmt.substr(p_start, i - p_start);
            }
            if (i >= fmt.size()) break;

            const char conv = fmt[i];
            const std::string_view val = next_arg();
            try {
                switch (conv) {
                    case 's': {
                        const std::string spec = build_std_spec(flags, width, prec, 's');
                        out += std::vformat(spec, std::make_format_args(val));
                        break;
                    }
                    case 'b':
                        if (decode_escapes(val, out, true)) stopped = true;
                        break;
                    case 'c':
                        out.push_back(val.empty() ? '\0' : val[0]);
                        break;
                    case 'd': case 'i': {
                        const std::int64_t n = parse_int_arg(val);
                        const std::string spec = build_std_spec(flags, width, prec, conv);
                        out += std::vformat(spec, std::make_format_args(n));
                        break;
                    }
                    case 'u': case 'o': case 'x': case 'X': {
                        const auto u = static_cast<std::uint64_t>(parse_int_arg(val));
                        const std::string spec = build_std_spec(flags, width, prec, conv);
                        out += std::vformat(spec, std::make_format_args(u));
                        break;
                    }
                    case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': {
                        const double d = parse_double_arg(val);
                        const std::string spec = build_std_spec(flags, width, prec, conv);
                        out += std::vformat(spec, std::make_format_args(d));
                        break;
                    }
                    default:
                        out.push_back('%');
                        out.push_back(conv);
                        break;
                }
            } catch (const std::format_error&) {
                out += val;
            }
        }
        if (arg_idx == start_arg) break; // No arguments consumed -> don't loop forever.
    } while (!stopped && arg_idx < args.size());

    std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
    return 0;
}
