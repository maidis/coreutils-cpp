// expand — convert tabs to spaces.
// C++26 showcase: std::from_chars, std::string_view, column tracking.

#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

void expand_stream(std::istream& in, std::size_t tab_stop, bool initial_only) {
    std::string line;
    std::string out;
    out.reserve(65536);
    while (std::getline(in, line)) {
        std::size_t col = 0;
        bool in_leading = true;
        for (char c : line) {
            if (c == '\t' && (!initial_only || in_leading)) {
                const std::size_t spaces = tab_stop - (col % tab_stop);
                out.append(spaces, ' ');
                col += spaces;
            } else {
                if (c != ' ' && c != '\t') in_leading = false;
                out.push_back(c);
                col = (c == '\b' && col > 0) ? (col - 1) : (col + 1);
            }
        }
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
    std::size_t tab_stop = 8;
    bool initial_only = false;
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: expand [-i] [-t N] [FILE]...\nConvert tabs in each FILE to spaces.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("expand (coreutils-cpp C++26)"); return 0; }
        auto parse_tab = [&](std::string_view v) -> bool {
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), tab_stop);
            if (ec != std::errc{} || ptr != v.data() + v.size() || tab_stop == 0) {
                std::println(stderr, "expand: invalid tab size '{}'", v);
                return false;
            }
            return true;
        };
        if (!opts_done && (arg == "-i" || arg == "--initial")) { initial_only = true; continue; }
        if (!opts_done && arg == "-t" && i + 1 < args.size()) {
            if (!parse_tab(args[++i])) return 1;
            continue;
        }
        if (!opts_done && arg.starts_with("-t") && arg.size() > 2) {
            if (!parse_tab(arg.substr(2))) return 1;
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (std::size_t k = 1; k < arg.size(); ++k) {
                if (arg[k] == 'i') initial_only = true;
                else if (arg[k] == 't' && k + 1 < arg.size()) {
                    if (!parse_tab(arg.substr(k + 1))) return 1;
                    break;
                } else { std::println(stderr, "expand: invalid option -- '{}'", arg[k]); return 1; }
            }
            continue;
        }
        if (!opts_done && arg.starts_with("--")) {
            std::println(stderr, "expand: unrecognized option '{}'", arg);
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
            expand_stream(std::cin, tab_stop, initial_only);
        } else {
            std::ifstream in{std::string(path)};
            if (!in) {
                std::println(stderr, "expand: {}: No such file or directory", path);
                status = 1;
                continue;
            }
            expand_stream(in, tab_stop, initial_only);
        }
    }
    std::cout.flush();
    if (!std::cout) { std::println(stderr, "expand: write error"); return 1; }
    return status;
}
