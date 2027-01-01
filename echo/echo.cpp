// echo — display a line of text.
// C++26 showcase: std::span, std::string_view, std::print, backslash escape decoding.

#include <cstdio>
#include <print>
#include <span>
#include <string>
#include <string_view>

namespace {

int hex_digit(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool write_escaped(std::string_view s, std::string& out) {
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 >= s.size()) {
            out.push_back(s[i]);
            continue;
        }
        switch (const char next = s[++i]) {
            case '\\': out.push_back('\\'); break;
            case 'a':  out.push_back('\a'); break;
            case 'b':  out.push_back('\b'); break;
            case 'c':  return true; // Stop further output immediately.
            case 'e':  out.push_back('\x1B'); break;
            case 'f':  out.push_back('\f'); break;
            case 'n':  out.push_back('\n'); break;
            case 'r':  out.push_back('\r'); break;
            case 't':  out.push_back('\t'); break;
            case 'v':  out.push_back('\v'); break;
            case 'x': {
                int val = 0, digits = 0;
                while (digits < 2 && i + 1 < s.size()) {
                    const int d = hex_digit(s[i + 1]);
                    if (d < 0) break;
                    val = val * 16 + d;
                    ++i;
                    ++digits;
                }
                if (digits > 0) out.push_back(static_cast<char>(val));
                else out += "\\x";
                break;
            }
            case '0': {
                int val = 0, digits = 0;
                while (digits < 3 && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '7') {
                    val = val * 8 + (s[++i] - '0');
                    ++digits;
                }
                out.push_back(static_cast<char>(val & 0xFF));
                break;
            }
            default:
                out.push_back('\\');
                out.push_back(next);
                break;
        }
    }
    return false;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    if (argc == 2 && std::string_view(args[1]) == "--help") {
        std::println("Usage: echo [-neE] [STRING]...\nDisplay a line of text.");
        return 0;
    }
    if (argc == 2 && std::string_view(args[1]) == "--version") { std::println("echo (coreutils-cpp C++26)"); return 0; }

    bool trailing_newline = true;
    bool interpret_escapes = false;
    std::size_t first = 1;

    while (first < args.size()) {
        const std::string_view arg(args[first]);
        if (arg.size() < 2 || arg[0] != '-') break;
        const bool valid_flags = arg.substr(1).find_first_not_of("neE") == std::string_view::npos;
        if (!valid_flags) break;
        for (char f : arg.substr(1)) {
            if (f == 'n') trailing_newline = false;
            else if (f == 'e') interpret_escapes = true;
            else if (f == 'E') interpret_escapes = false;
        }
        ++first;
    }

    std::string out;
    bool stopped = false;
    for (std::size_t i = first; i < args.size(); ++i) {
        if (i > first) out.push_back(' ');
        if (interpret_escapes) {
            if (write_escaped(args[i], out)) {
                stopped = true;
                break;
            }
        } else {
            out += args[i];
        }
    }
    if (trailing_newline && !stopped) out.push_back('\n');

    std::fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
