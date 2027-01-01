// head — output the first part of files.
// C++26 showcase: std::deque (sliding window for negative -n/-c), std::from_chars, std::expected.

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <deque>
#include <expected>
#include <format>
#include <fstream>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct CountSpec {
    std::uint64_t count = 10;
    bool all_but_last = false;
};

std::expected<CountSpec, std::string> parse_count(std::string_view s) {
    CountSpec spec{};
    if (s.starts_with('-')) {
        spec.all_but_last = true;
        s.remove_prefix(1);
    }
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), spec.count);
    if (ec != std::errc{} || ptr != s.data() + s.size()) {
        return std::unexpected(std::format("invalid count '{}'", s));
    }
    return spec;
}

void head_lines(std::istream& in, CountSpec spec) {
    if (!spec.all_but_last) {
        std::string line;
        for (std::uint64_t n = 0; n < spec.count && std::getline(in, line); ++n) {
            std::print("{}{}", line, in.eof() ? "" : "\n");
        }
        return;
    }

    // Emit everything except the last `spec.count` lines using an O(K) ring queue.
    std::deque<std::string> window;
    std::string line;
    while (std::getline(in, line)) {
        if (!in.eof()) line.push_back('\n');
        window.push_back(std::move(line));
        if (window.size() > spec.count) {
            std::print("{}", window.front());
            window.pop_front();
        }
    }
}

void head_bytes(std::istream& in, CountSpec spec) {
    std::array<char, 65536> buf{};
    if (!spec.all_but_last) {
        std::uint64_t left = spec.count;
        while (left > 0 && in) {
            const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(left, buf.size()));
            in.read(buf.data(), static_cast<std::streamsize>(want));
            const auto got = in.gcount();
            if (got <= 0) break;
            std::cout.write(buf.data(), got);
            left -= static_cast<std::uint64_t>(got);
        }
        return;
    }

    std::string data;
    while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
        data.append(buf.data(), static_cast<std::size_t>(in.gcount()));
    }
    if (data.size() > spec.count) {
        std::cout.write(data.data(), static_cast<std::streamsize>(data.size() - spec.count));
    }
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool byte_mode = false;
    CountSpec spec{10, false};
    bool quiet = false;
    bool verbose = false;
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: head [-n [-]LINES | -c [-]BYTES] [-qv] [FILE]...");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("head (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-n" || arg == "-c") && i + 1 < args.size()) {
            byte_mode = (arg == "-c");
            auto parsed = parse_count(args[++i]);
            if (!parsed) { std::println(stderr, "head: {}", parsed.error()); return 1; }
            spec = *parsed;
            continue;
        }
        if (!opts_done && (arg.starts_with("-n") || arg.starts_with("-c")) && arg.size() > 2) {
            byte_mode = (arg[1] == 'c');
            auto parsed = parse_count(arg.substr(2));
            if (!parsed) { std::println(stderr, "head: {}", parsed.error()); return 1; }
            spec = *parsed;
            continue;
        }
        if (!opts_done && arg == "-q") { quiet = true; verbose = false; continue; }
        if (!opts_done && arg == "-v") { verbose = true; quiet = false; continue; }
        if (!opts_done && arg.starts_with("-") && arg.size() > 1) {
            std::println(stderr, "head: unrecognized option '{}'", arg);
            return 1;
        }
        files.push_back(arg);
    }
    if (files.empty()) files.push_back("-");

    const bool show_headers = verbose || (!quiet && files.size() > 1);
    int status = 0;
    for (std::size_t idx = 0; idx < files.size(); ++idx) {
        const std::string_view path = files[idx];
        auto run_on = [&](std::istream& in, std::string_view label) {
            if (show_headers) {
                if (idx > 0) std::println("");
                std::println("==> {} <==", label);
            }
            if (byte_mode) head_bytes(in, spec);
            else head_lines(in, spec);
        };

        if (path == "-") {
            run_on(std::cin, "standard input");
        } else {
            std::ifstream in(std::string(path), std::ios::binary);
            if (!in) {
                std::println(stderr, "head: cannot open '{}' for reading", path);
                status = 1;
                continue;
            }
            run_on(in, path);
        }
    }
    return status;
}
