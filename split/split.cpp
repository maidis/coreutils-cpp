// split — split a file into pieces by lines (-l) or bytes (-b).
// C++26 showcase: std::from_chars, std::format, suffix odometer generation, std::ofstream.

#include <charconv>
#include <cstdint>
#include <format>
#include <fstream>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::string make_suffix(std::size_t idx, std::size_t width, bool numeric) {
    const std::size_t base = numeric ? 10 : 26;
    const char zero = numeric ? '0' : 'a';
    std::string s(width, zero);
    for (std::size_t i = width; i-- > 0;) {
        s[i] = static_cast<char>(zero + (idx % base));
        idx /= base;
    }
    return s;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool byte_mode = false;
    std::uint64_t chunk_size = 1000;
    std::size_t suffix_len = 2;
    bool numeric_suffix = false;
    std::string extra_suffix;
    std::vector<std::string_view> pos_args;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: split [-l LINES | -b BYTES] [-d] [-a LEN] [FILE [PREFIX]]");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("split (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg == "-d") { numeric_suffix = true; continue; }
        if (!opts_done && arg.starts_with("--additional-suffix=")) { extra_suffix = std::string(arg.substr(20)); continue; }
        if (!opts_done && (arg == "-l" || arg == "-b" || arg == "-a") && i + 1 < args.size()) {
            const std::string_view v(args[++i]);
            std::uint64_t n = 0;
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), n);
            if (ec != std::errc{} || ptr != v.data() + v.size() || n == 0) {
                std::println(stderr, "split: invalid number '{}'", v);
                return 1;
            }
            if (arg == "-a") suffix_len = static_cast<std::size_t>(n);
            else { byte_mode = (arg == "-b"); chunk_size = n; }
            continue;
        }
        pos_args.push_back(arg);
    }

    const std::string_view input_path = pos_args.empty() ? "-" : pos_args[0];
    const std::string prefix = (pos_args.size() >= 2) ? std::string(pos_args[1]) : "x";

    std::ifstream fin;
    std::istream* in = &std::cin;
    if (input_path != "-") {
        fin.open(std::string(input_path), std::ios::binary);
        if (!fin) { std::println(stderr, "split: cannot open '{}'", input_path); return 1; }
        in = &fin;
    }

    std::size_t piece = 0;
    auto open_piece = [&]() {
        const std::string name = prefix + make_suffix(piece++, suffix_len, numeric_suffix) + extra_suffix;
        return std::ofstream(name, std::ios::binary);
    };

    if (byte_mode) {
        std::vector<char> buf(static_cast<std::size_t>(chunk_size));
        while (in->read(buf.data(), static_cast<std::streamsize>(buf.size())) || in->gcount() > 0) {
            auto out = open_piece();
            out.write(buf.data(), in->gcount());
        }
    } else {
        std::string line;
        std::uint64_t count = 0;
        std::ofstream out;
        while (std::getline(*in, line)) {
            if (count == 0) out = open_piece();
            out << line;
            if (!in->eof()) out << '\n';
            if (++count == chunk_size) count = 0;
        }
    }
    return 0;
}
