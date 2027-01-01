// unexpand — convert spaces to tabs.
// C++26 showcase: std::from_chars, std::string_view, column-aligned tab compression.

#include <charconv>
#include <fstream>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

void unexpand_stream(std::istream& in, std::size_t tab_stop, bool convert_all) {
    std::string line;
    while (std::getline(in, line)) {
        std::size_t col = 0;
        std::size_t pending_spaces = 0;
        bool in_leading = true;

        auto flush_spaces = [&](bool emit_tabs) {
            if (!emit_tabs || pending_spaces == 0) {
                if (pending_spaces > 0) std::print("{:>{}}", "", pending_spaces);
                pending_spaces = 0;
                return;
            }
            const std::size_t start_col = col - pending_spaces;
            std::size_t cur = start_col;
            while (pending_spaces > 0) {
                const std::size_t to_stop = tab_stop - (cur % tab_stop);
                if (pending_spaces >= to_stop && (to_stop > 1 || pending_spaces > 1)) {
                    std::print("\t");
                    cur += to_stop;
                    pending_spaces -= to_stop;
                } else {
                    std::print(" ");
                    ++cur;
                    --pending_spaces;
                }
            }
        };

        for (char c : line) {
            const bool active = convert_all || in_leading;
            if (c == ' ' && active) {
                ++pending_spaces;
                ++col;
            } else if (c == '\t' && active) {
                const std::size_t adv = tab_stop - (col % tab_stop);
                pending_spaces = 0;
                std::print("\t");
                col += adv;
            } else {
                flush_spaces(active);
                in_leading = false;
                std::print("{}", c);
                col = (c == '\t') ? (col + (tab_stop - (col % tab_stop))) : (col + 1);
            }
        }
        flush_spaces(convert_all || in_leading);
        if (!in.eof()) std::cout.put('\n');
    }
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    std::size_t tab_stop = 8;
    bool convert_all = false;
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: unexpand [-a] [-t N] [FILE]...\nConvert spaces in each FILE to tabs.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("unexpand (coreutils-cpp C++26)"); return 0; }
        auto parse_tab = [&](std::string_view v) -> bool {
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), tab_stop);
            if (ec != std::errc{} || ptr != v.data() + v.size() || tab_stop == 0) {
                std::println(stderr, "unexpand: invalid tab size '{}'", v);
                return false;
            }
            convert_all = true;
            return true;
        };
        if (!opts_done && (arg == "-a" || arg == "--all")) { convert_all = true; continue; }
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
                if (arg[k] == 'a') convert_all = true;
                else if (arg[k] == 't' && k + 1 < arg.size()) {
                    if (!parse_tab(arg.substr(k + 1))) return 1;
                    break;
                } else { std::println(stderr, "unexpand: invalid option -- '{}'", arg[k]); return 1; }
            }
            continue;
        }
        if (!opts_done && arg.starts_with("--")) {
            std::println(stderr, "unexpand: unrecognized option '{}'", arg);
            return 1;
        }
        files.push_back(arg);
    }
    if (files.empty()) files.push_back("-");

    int status = 0;
    for (std::string_view path : files) {
        if (path == "-") {
            unexpand_stream(std::cin, tab_stop, convert_all);
        } else {
            std::ifstream in{std::string(path)};
            if (!in) {
                std::println(stderr, "unexpand: {}: No such file or directory", path);
                status = 1;
                continue;
            }
            unexpand_stream(in, tab_stop, convert_all);
        }
    }
    return status;
}
