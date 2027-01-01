// tail — output the last part of files.
// C++26 showcase: std::deque O(K) ring buffer, std::from_chars, std::expected.

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <deque>
#include <expected>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct CountSpec {
    std::uint64_t count = 10;
    bool from_start = false; // +N (1-based)
};

std::expected<CountSpec, std::string> parse_count(std::string_view s) {
    CountSpec spec{};
    if (s.starts_with('+')) {
        spec.from_start = true;
        s.remove_prefix(1);
    } else if (s.starts_with('-')) {
        s.remove_prefix(1);
    }
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), spec.count);
    if (ec != std::errc{} || ptr != s.data() + s.size()) {
        return std::unexpected(std::format("invalid count '{}'", s));
    }
    return spec;
}

void tail_lines(std::istream& in, CountSpec spec) {
    std::string line;
    if (spec.from_start) {
        std::uint64_t line_no = 1;
        while (std::getline(in, line)) {
            if (line_no >= spec.count) {
                std::print("{}{}", line, in.eof() ? "" : "\n");
            }
            ++line_no;
        }
        return;
    }

    if (spec.count == 0) return;
    std::deque<std::string> ring;
    while (std::getline(in, line)) {
        if (!in.eof()) line.push_back('\n');
        if (ring.size() == spec.count) ring.pop_front();
        ring.push_back(std::move(line));
    }
    for (const auto& l : ring) std::print("{}", l);
}

void tail_bytes(std::istream& in, CountSpec spec) {
    std::array<char, 65536> buf{};
    if (spec.from_start) {
        // O(1) memory streaming skip for -c +N
        std::uint64_t skip = (spec.count <= 1) ? 0 : (spec.count - 1);
        while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
            const auto n = static_cast<std::uint64_t>(in.gcount());
            if (skip >= n) {
                skip -= n;
                continue;
            }
            std::cout.write(buf.data() + skip, static_cast<std::streamsize>(n - skip));
            skip = 0;
        }
        return;
    }

    if (spec.count == 0) return;
    // O(K) circular ring buffer for -c N (never buffers whole file)
    const auto cap = static_cast<std::size_t>(spec.count);
    std::vector<char> ring(cap);
    std::size_t pos = 0;
    std::uint64_t total = 0;
    while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
        const auto n = static_cast<std::size_t>(in.gcount());
        total += n;
        if (n >= cap) {
            std::copy_n(buf.data() + (n - cap), cap, ring.data());
            pos = 0;
        } else {
            const std::size_t first = std::min(n, cap - pos);
            std::copy_n(buf.data(), first, ring.data() + pos);
            if (n > first) std::copy_n(buf.data() + first, n - first, ring.data());
            pos = (pos + n) % cap;
        }
    }
    if (total <= cap) {
        std::cout.write(ring.data(), static_cast<std::streamsize>(total));
    } else {
        std::cout.write(ring.data() + pos, static_cast<std::streamsize>(cap - pos));
        if (pos > 0) std::cout.write(ring.data(), static_cast<std::streamsize>(pos));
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
            std::println("Usage: tail [-n [+]LINES | -c [+]BYTES] [-qv] [FILE]...");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("tail (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-n" || arg == "-c") && i + 1 < args.size()) {
            byte_mode = (arg == "-c");
            auto parsed = parse_count(args[++i]);
            if (!parsed) { std::println(stderr, "tail: {}", parsed.error()); return 1; }
            spec = *parsed;
            continue;
        }
        if (!opts_done && (arg.starts_with("-n") || arg.starts_with("-c")) && arg.size() > 2) {
            byte_mode = (arg[1] == 'c');
            auto parsed = parse_count(arg.substr(2));
            if (!parsed) { std::println(stderr, "tail: {}", parsed.error()); return 1; }
            spec = *parsed;
            continue;
        }
        if (!opts_done && arg == "-q") { quiet = true; verbose = false; continue; }
        if (!opts_done && arg == "-v") { verbose = true; quiet = false; continue; }
        if (!opts_done && arg.starts_with("-") && arg.size() > 1) {
            std::println(stderr, "tail: unrecognized option '{}'", arg);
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
            if (byte_mode) tail_bytes(in, spec);
            else tail_lines(in, spec);
        };

        if (path == "-") {
            run_on(std::cin, "standard input");
        } else {
            std::ifstream in(std::string(path), std::ios::binary);
            if (!in) {
                std::println(stderr, "tail: cannot open '{}' for reading", path);
                status = 1;
                continue;
            }
            run_on(in, path);
        }
    }
    return status;
}
