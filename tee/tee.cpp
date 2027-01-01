// tee — read from standard input and write to standard output and files.
// C++26 showcase: std::array 64 KiB streaming fan-out, std::ofstream, std::span.

#include <array>
#include <fstream>
#include <iostream>
#include <memory>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool append = false;
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: tee [-a] [FILE]...\nCopy standard input to each FILE, and also to standard output.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("tee (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-a" || arg == "--append")) { append = true; continue; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-') { std::println(stderr, "tee: unrecognized option '{}'", arg); return 1; }
        files.push_back(arg);
    }

    int status = 0;
    std::vector<std::unique_ptr<std::ofstream>> outputs;
    const auto open_mode = std::ios::binary | (append ? std::ios::app : std::ios::trunc);
    for (std::string_view path : files) {
        auto out = std::make_unique<std::ofstream>(std::string(path), open_mode);
        if (!*out) {
            std::println(stderr, "tee: {}: cannot open for writing", path);
            status = 1;
            continue;
        }
        outputs.push_back(std::move(out));
    }

    std::array<char, 65536> buf{};
    while (std::cin.read(buf.data(), static_cast<std::streamsize>(buf.size())) || std::cin.gcount() > 0) {
        const auto n = std::cin.gcount();
        std::cout.write(buf.data(), n);
        for (auto& out : outputs) out->write(buf.data(), n);
    }
    return status;
}
