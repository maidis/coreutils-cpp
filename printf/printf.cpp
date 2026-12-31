// printf — format and print data.
// C++26 showcase: std::span, std::string_view, std::from_chars, std::format, escape decoding.

#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <print>
#include <span>
#include <string>
#include <string_view>

namespace {

int hex_val(char c) noexcept {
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

double parse_double_arg(std::string_view s) {
    if (s.empty()) return 0.0;
    if ((s[0] == '\'' || s[0] == '"') && s.size() >= 2) {
        return static_cast<double>(static_cast<unsigned char>(s[1]));
    }
    const std::string tmp(s);
    return std::strtod(tmp.c_str(), nullptr);
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    if (argc == 2 && std::string_view(args[1]) == "--help") {
        std::println("Usage: printf FORMAT [ARGUMENT]...\nFormat and print ARGUMENT(s) according to FORMAT.");
        return 0;
    }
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

            // Collect standard C printf specifier: %[flags][width][.prec]spec
            std::string spec = "%";
            ++i;
            while (i < fmt.size() && std::string_view("-+ #0").find(fmt[i]) != std::string_view::npos) {
                spec.push_back(fmt[i++]);
            }
            while (i < fmt.size() && fmt[i] >= '0' && fmt[i] <= '9') spec.push_back(fmt[i++]);
            if (i < fmt.size() && fmt[i] == '.') {
                spec.push_back(fmt[i++]);
                while (i < fmt.size() && fmt[i] >= '0' && fmt[i] <= '9') spec.push_back(fmt[i++]);
            }
            if (i >= fmt.size()) break;

            const char conv = fmt[i];
            const std::string_view val = next_arg();
            char buf[256]{};
            switch (conv) {
                case 's': {
                    const std::string s(val);
                    spec.push_back('s');
                    const int n = std::snprintf(nullptr, 0, spec.c_str(), s.c_str());
                    if (n > 0) {
                        std::string tmp(static_cast<std::size_t>(n), '\0');
                        std::snprintf(tmp.data(), tmp.size() + 1, spec.c_str(), s.c_str());
                        out += tmp;
                    }
                    break;
                }
                case 'b':
                    if (decode_escapes(val, out, true)) stopped = true;
                    break;
                case 'c':
                    out.push_back(val.empty() ? '\0' : val[0]);
                    break;
                case 'd': case 'i':
                    spec += "lld";
                    std::snprintf(buf, sizeof(buf), spec.c_str(), static_cast<long long>(parse_int_arg(val)));
                    out += buf;
                    break;
                case 'u': case 'o': case 'x': case 'X':
                    spec += "ll";
                    spec.push_back(conv);
                    std::snprintf(buf, sizeof(buf), spec.c_str(), static_cast<unsigned long long>(parse_int_arg(val)));
                    out += buf;
                    break;
                case 'f': case 'F': case 'e': case 'E': case 'g': case 'G':
                    spec.push_back(conv);
                    std::snprintf(buf, sizeof(buf), spec.c_str(), parse_double_arg(val));
                    out += buf;
                    break;
                default:
                    out.push_back('%');
                    out.push_back(conv);
                    break;
            }
        }
        if (arg_idx == start_arg) break; // No arguments consumed -> don't loop forever.
    } while (!stopped && arg_idx < args.size());

    std::fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
