// tac — concatenate and print files in reverse.
// C++26 showcase: std::ranges::views::reverse, std::string_view, std::ifstream.

#include <array>
#include <fstream>
#include <iostream>
#include <print>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

void tac_stream(std::istream& in, std::string_view sep) {
    std::string data;
    std::array<char, 65536> buf{};
    while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
        data.append(buf.data(), static_cast<std::size_t>(in.gcount()));
    }
    if (data.empty()) return;

    std::vector<std::string_view> records;
    std::size_t pos = 0;
    while (pos < data.size()) {
        const std::size_t hit = data.find(sep, pos);
        if (hit == std::string::npos) {
            records.emplace_back(data.data() + pos, data.size() - pos);
            break;
        }
        const std::size_t end = hit + sep.size();
        records.emplace_back(data.data() + pos, end - pos);
        pos = end;
    }

    for (std::string_view rec : records | std::views::reverse) {
        std::cout.write(rec.data(), static_cast<std::streamsize>(rec.size()));
    }
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    std::string_view sep = "\n";
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: tac [-s SEPARATOR] [FILE]...\nWrite each FILE to stdout, last line first.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("tac (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-s" || arg == "--separator") && i + 1 < args.size()) {
            sep = args[++i];
            if (sep.empty()) { std::println(stderr, "tac: separator cannot be empty"); return 1; }
            continue;
        }
        files.push_back(arg);
    }
    if (files.empty()) files.push_back("-");

    int status = 0;
    for (std::string_view path : files) {
        if (path == "-") {
            tac_stream(std::cin, sep);
        } else {
            std::ifstream in(std::string(path), std::ios::binary);
            if (!in) {
                std::println(stderr, "tac: failed to open '{}'", path);
                status = 1;
                continue;
            }
            tac_stream(in, sep);
        }
    }
    return status;
}
