/**
 * @file echo.cpp
 * @brief GNU Coreutils `echo` — display a line of text.
 *
 * Key C++26 concepts & idioms:
 *  - `std::string_view` and `std::ranges::all_of` for declarative option
 *    cluster validation without allocations.
 *  - `constexpr` helpers for hex and octal digit decoding.
 *  - Buffered binary-safe output via `coreutils::io::write_all` so embedded
 *    NUL bytes (`\0`, `\x00`) are emitted accurately.
 *
 * Algorithm & GNU compliance:
 *  - Recognizes `--help` and `--version` only when `argc == 2`.
 *  - Parses leading flag clusters starting with `'-'` ONLY if every character
 *    in the cluster is in `{'n', 'e', 'E'}` (e.g., `-ne`, `-E`). Any other
 *    argument (such as `-z`, `-`, or `--`) immediately terminates option parsing
 *    and is printed literally, matching GNU Coreutils `src/echo.c`.
 *  - When `-e` is active, interprets GNU escape sequences:
 *      `\\`, `\a`, `\b`, `\c` (stop all further output), `\e`, `\f`, `\n`,
 *      `\r`, `\t`, `\v`, `\0NNN` (0..3 octal digits after `0`), `\xHH` (1..2
 *      hex digits). Unrecognized escapes are emitted verbatim with their `\`.
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <cstdio>
#include <print>
#include <ranges>
#include <string>
#include <string_view>

namespace {

void print_help(std::string_view prog) {
    std::println(
        "Usage: {} [SHORT-OPTION]... [STRING]...\n"
        "  or:  {} LONG-OPTION\n"
        "Echo the STRING(s) to standard output.\n"
        "\n"
        "  -n             do not output the trailing newline\n"
        "  -e             enable interpretation of backslash escapes\n"
        "  -E             disable interpretation of backslash escapes (default)\n"
        "      --help        display this help and exit\n"
        "      --version     output version information and exit\n"
        "\n"
        "If -e is in effect, the following sequences are recognized:\n"
        "\n"
        "  \\\\      backslash\n"
        "  \\a      alert (BEL)\n"
        "  \\b      backspace\n"
        "  \\c      produce no further output\n"
        "  \\e      escape\n"
        "  \\f      form feed\n"
        "  \\n      new line\n"
        "  \\r      carriage return\n"
        "  \\t      horizontal tab\n"
        "  \\v      vertical tab\n"
        "  \\0NNN   byte with octal value NNN (1 to 3 digits)\n"
        "  \\xHH    byte with hexadecimal value HH (1 to 2 digits)",
        prog, prog);
}

[[nodiscard]] constexpr int hex_digit_value(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

[[nodiscard]] constexpr bool is_octal_digit(char c) noexcept {
    return c >= '0' && c <= '7';
}

[[nodiscard]] bool is_valid_echo_flag_cluster(std::string_view arg) noexcept {
    if (arg.size() < 2 || arg[0] != '-') {
        return false;
    }
    return std::ranges::all_of(arg.substr(1), [](char c) noexcept {
        return c == 'n' || c == 'e' || c == 'E';
    });
}

/// Append `arg` to `out` while interpreting GNU `echo -e` backslash escapes.
/// Returns true if `\c` was encountered and all further output must cease.
[[nodiscard]] bool append_escaped(std::string& out, std::string_view arg) {
    for (std::size_t i = 0; i < arg.size(); ++i) {
        if (arg[i] != '\\' || i + 1 >= arg.size()) {
            out.push_back(arg[i]);
            continue;
        }

        const char next = arg[++i];
        switch (next) {
            case '\\': out.push_back('\\'); break;
            case 'a':  out.push_back('\a'); break;
            case 'b':  out.push_back('\b'); break;
            case 'c':  return true;
            case 'e':  out.push_back('\x1B'); break;
            case 'f':  out.push_back('\f'); break;
            case 'n':  out.push_back('\n'); break;
            case 'r':  out.push_back('\r'); break;
            case 't':  out.push_back('\t'); break;
            case 'v':  out.push_back('\v'); break;
            case '0': {
                int val = 0;
                int digits = 0;
                while (digits < 3 && i + 1 < arg.size() && is_octal_digit(arg[i + 1])) {
                    val = (val << 3) | (arg[++i] - '0');
                    ++digits;
                }
                out.push_back(static_cast<char>(val & 0xFF));
                break;
            }
            case 'x': {
                int val = 0;
                int digits = 0;
                while (digits < 2 && i + 1 < arg.size()) {
                    const int h = hex_digit_value(arg[i + 1]);
                    if (h < 0) break;
                    val = (val << 4) | h;
                    ++i;
                    ++digits;
                }
                if (digits > 0) {
                    out.push_back(static_cast<char>(val & 0xFF));
                } else {
                    out.push_back('\\');
                    out.push_back('x');
                }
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
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "echo");

    if (argc == 2) {
        const std::string_view arg(argv[1]);
        if (arg == "--help") {
            print_help(prog);
            return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                            : coreutils::exit_code::kFailure;
        }
        if (arg == "--version") {
            coreutils::print_version("echo");
            return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                            : coreutils::exit_code::kFailure;
        }
    }

    bool suppress_newline = false;
    bool interpret_escapes = false;

    int idx = 1;
    while (idx < argc) {
        const std::string_view arg(argv[idx]);
        if (!is_valid_echo_flag_cluster(arg)) {
            break;
        }
        for (const char flag : arg.substr(1)) {
            if (flag == 'n') suppress_newline = true;
            else if (flag == 'e') interpret_escapes = true;
            else if (flag == 'E') interpret_escapes = false;
        }
        ++idx;
    }

    std::string out;
    out.reserve(256);

    bool stopped = false;
    for (int i = idx; i < argc; ++i) {
        if (i > idx) {
            out.push_back(' ');
        }
        const std::string_view arg(argv[i]);
        if (interpret_escapes) {
            if (append_escaped(out, arg)) {
                stopped = true;
                break;
            }
        } else {
            out.append(arg);
        }
    }

    if (!stopped && !suppress_newline) {
        out.push_back('\n');
    }

    if (!out.empty()) {
        if (auto res = coreutils::io::write_all(stdout, out); !res) {
            coreutils::error_msg(prog, "write error: {}", res.error());
            return coreutils::exit_code::kFailure;
        }
    }

    if (std::fflush(stdout) != 0) {
        coreutils::error_msg(prog, "write error");
        return coreutils::exit_code::kFailure;
    }
    return coreutils::exit_code::kSuccess;
}
