// comm — compare two sorted files line by line.
// C++26 showcase: O(N + M) two-pointer merge scan over two streams, std::println.

#include <fstream>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool hide1 = false, hide2 = false, hide3 = false;
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: comm [-123] FILE1 FILE2\nCompare sorted files FILE1 and FILE2 line by line.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("comm (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == '1') hide1 = true;
                else if (c == '2') hide2 = true;
                else if (c == '3') hide3 = true;
                else { std::println(stderr, "comm: invalid option -- '{}'", c); return 1; }
            }
            continue;
        }
        files.push_back(arg);
    }

    if (files.size() != 2) {
        std::println(stderr, "comm: expected exactly two file operands");
        return 1;
    }

    std::ifstream f1, f2;
    std::istream* s1 = &std::cin;
    std::istream* s2 = &std::cin;
    if (files[0] != "-") {
        f1.open(std::string(files[0]));
        if (!f1) { std::println(stderr, "comm: {}: No such file", files[0]); return 1; }
        s1 = &f1;
    }
    if (files[1] != "-") {
        f2.open(std::string(files[1]));
        if (!f2) { std::println(stderr, "comm: {}: No such file", files[1]); return 1; }
        s2 = &f2;
    }

    const std::string pref2 = hide1 ? "" : "\t";
    const std::string pref3 = std::string(hide1 ? "" : "\t") + (hide2 ? "" : "\t");

    std::string a, b;
    bool has_a = static_cast<bool>(std::getline(*s1, a));
    bool has_b = static_cast<bool>(std::getline(*s2, b));

    while (has_a || has_b) {
        if (has_a && (!has_b || a < b)) {
            if (!hide1) std::println("{}", a);
            has_a = static_cast<bool>(std::getline(*s1, a));
        } else if (has_b && (!has_a || b < a)) {
            if (!hide2) std::println("{}{}", pref2, b);
            has_b = static_cast<bool>(std::getline(*s2, b));
        } else {
            if (!hide3) std::println("{}{}", pref3, a);
            has_a = static_cast<bool>(std::getline(*s1, a));
            has_b = static_cast<bool>(std::getline(*s2, b));
        }
    }
    return 0;
}
