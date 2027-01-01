// fold — wrap each input line to fit in specified width.
// C++26 showcase: std::from_chars, std::string_view, space-aware wrapping.

#include <charconv>
#include <fstream>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::size_t advance_col(std::size_t col, char c, bool count_bytes) noexcept {
    if (count_bytes) return col + 1;
    if (c == '\b') return col > 0 ? col - 1 : 0;
    if (c == '\r') return 0;
    if (c == '\t') return col + (8 - (col % 8));
    return col + 1;
}

std::size_t measure(std::string_view s, bool count_bytes) noexcept {
    std::size_t col = 0;
    for (char c : s) col = advance_col(col, c, count_bytes);
    return col;
}

void fold_stream(std::istream& in, std::size_t width, bool break_spaces, bool count_bytes) {
    std::string line;
    std::string cur;
    std::string out;
    out.reserve(65536);
    while (std::getline(in, line)) {
        cur.clear();
        std::size_t col = 0;
        for (char c : line) {
            while (true) {
                const std::size_t next = advance_col(col, c, count_bytes);
                if (next <= width || cur.empty()) {
                    cur.push_back(c);
                    col = next;
                    break;
                }
                if (break_spaces) {
                    const auto sp = cur.find_last_of(" \t");
                    if (sp != std::string::npos) {
                        out.append(cur, 0, sp + 1);
                        out.push_back('\n');
                        cur.erase(0, sp + 1);
                        col = measure(cur, count_bytes);
                        continue;
                    }
                }
                out.append(cur);
                out.push_back('\n');
                cur.clear();
                col = 0;
            }
        }
        out.append(cur);
        if (!in.eof()) out.push_back('\n');
        if (out.size() >= 65536) {
            std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
            out.clear();
        }
    }
    if (!out.empty()) std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    std::size_t width = 80;
    bool break_spaces = false;
    bool count_bytes = false;
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: fold [-bs] [-w WIDTH] [FILE]...\nWrap input lines to fit in WIDTH columns.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("fold (coreutils-cpp C++26)"); return 0; }
        auto parse_width = [&](std::string_view v) -> bool {
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), width);
            if (ec != std::errc{} || ptr != v.data() + v.size() || width == 0) {
                std::println(stderr, "fold: invalid width '{}'", v);
                return false;
            }
            return true;
        };
        if (!opts_done && arg == "-b") { count_bytes = true; continue; }
        if (!opts_done && arg == "-s") { break_spaces = true; continue; }
        if (!opts_done && arg == "-w" && i + 1 < args.size()) {
            if (!parse_width(args[++i])) return 1;
            continue;
        }
        if (!opts_done && arg.starts_with("-w") && arg.size() > 2) {
            if (!parse_width(arg.substr(2))) return 1;
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (std::size_t k = 1; k < arg.size(); ++k) {
                if (arg[k] == 'b') count_bytes = true;
                else if (arg[k] == 's') break_spaces = true;
                else if (arg[k] == 'w' && k + 1 < arg.size()) {
                    if (!parse_width(arg.substr(k + 1))) return 1;
                    break;
                } else { std::println(stderr, "fold: invalid option -- '{}'", arg[k]); return 1; }
            }
            continue;
        }
        if (!opts_done && arg.starts_with("--")) {
            std::println(stderr, "fold: unrecognized option '{}'", arg);
            return 1;
        }
        files.push_back(arg);
    }
    if (files.empty()) files.push_back("-");
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    int status = 0;
    for (std::string_view path : files) {
        if (path == "-") {
            fold_stream(std::cin, width, break_spaces, count_bytes);
        } else {
            std::ifstream in{std::string(path)};
            if (!in) {
                std::println(stderr, "fold: {}: No such file or directory", path);
                status = 1;
                continue;
            }
            fold_stream(in, width, break_spaces, count_bytes);
        }
    }
    std::cout.flush();
    if (!std::cout) { std::println(stderr, "fold: write error"); return 1; }
    return status;
}
