// wc — print newline, word, character, byte, and max line length counts.
// C++26 showcase: single-pass streaming scanner, UTF-8 lead-byte counting, std::format, std::println.

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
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

struct Options {
    bool lines = false; // -l
    bool words = false; // -w
    bool chars = false; // -m
    bool bytes = false; // -c
    bool max_len = false; // -L
};

struct Counts {
    std::uint64_t lines = 0;
    std::uint64_t words = 0;
    std::uint64_t chars = 0;
    std::uint64_t bytes = 0;
    std::uint64_t max_line = 0;
};

Counts count_stream(std::istream& in) {
    Counts c{};
    bool in_word = false;
    std::uint64_t cur_line = 0;
    std::array<char, 65536> buf{};

    while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
        const auto n = static_cast<std::size_t>(in.gcount());
        c.bytes += n;
        for (std::size_t i = 0; i < n; ++i) {
            const unsigned char b = static_cast<unsigned char>(buf[i]);
            // Count UTF-8 codepoints (any byte that is not a continuation byte 10xxxxxx).
            if ((b & 0xC0U) != 0x80U) {
                ++c.chars;
                if (b != '\n' && b != '\r') {
                    if (b == '\t') cur_line += 8 - (cur_line % 8);
                    else ++cur_line;
                }
            }
            if (b == '\n') {
                ++c.lines;
                c.max_line = std::max(c.max_line, cur_line);
                cur_line = 0;
                in_word = false;
            } else if (std::isspace(b)) {
                in_word = false;
            } else if (!in_word) {
                ++c.words;
                in_word = true;
            }
        }
    }
    c.max_line = std::max(c.max_line, cur_line);
    return c;
}

void print_row(const Counts& c, const Options& opts, int width, std::string_view label) {
    std::string out;
    auto push = [&](std::uint64_t v) {
        if (!out.empty()) out.push_back(' ');
        out += std::format("{:>{}}", v, width);
    };
    if (opts.lines) push(c.lines);
    if (opts.words) push(c.words);
    if (opts.chars) push(c.chars);
    if (opts.bytes) push(c.bytes);
    if (opts.max_len) push(c.max_line);
    if (!label.empty()) {
        out.push_back(' ');
        out += label;
    }
    std::println("{}", out);
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    Options opts{};
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: wc [-lwmcL] [FILE]...\nPrint newline, word, character, and byte counts.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("wc (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'l') opts.lines = true;
                else if (c == 'w') opts.words = true;
                else if (c == 'm') opts.chars = true;
                else if (c == 'c') opts.bytes = true;
                else if (c == 'L') opts.max_len = true;
                else {
                    std::println(stderr, "wc: invalid option -- '{}'", c);
                    return 1;
                }
            }
            continue;
        }
        files.push_back(arg);
    }

    if (!opts.lines && !opts.words && !opts.chars && !opts.bytes && !opts.max_len) {
        opts.lines = opts.words = opts.bytes = true;
    }

    const bool implicit_stdin = files.empty();
    if (implicit_stdin) files.push_back("-");

    int status = 0;
    Counts total{};
    std::vector<std::pair<Counts, std::string_view>> rows;

    for (std::string_view path : files) {
        if (path == "-") {
            const Counts c = count_stream(std::cin);
            total.lines += c.lines; total.words += c.words; total.chars += c.chars;
            total.bytes += c.bytes; total.max_line = std::max(total.max_line, c.max_line);
            rows.emplace_back(c, implicit_stdin ? std::string_view{} : path);
        } else {
            std::error_code ec;
            if (std::filesystem::is_directory(path, ec)) {
                std::println(stderr, "wc: {}: Is a directory", path);
                status = 1;
                continue;
            }
            std::ifstream in(std::string(path), std::ios::binary);
            if (!in) {
                std::println(stderr, "wc: {}: No such file or directory", path);
                status = 1;
                continue;
            }
            const Counts c = count_stream(in);
            if (in.bad()) {
                std::println(stderr, "wc: {}: read error", path);
                status = 1;
                continue;
            }
            total.lines += c.lines; total.words += c.words; total.chars += c.chars;
            total.bytes += c.bytes; total.max_line = std::max(total.max_line, c.max_line);
            rows.emplace_back(c, path);
        }
    }

    const int active = opts.lines + opts.words + opts.chars + opts.bytes + opts.max_len;
    const int width = (active == 1 && rows.size() <= 1) ? 1 : 7;
    for (const auto& [c, label] : rows) print_row(c, opts, width, label);
    if (files.size() > 1) print_row(total, opts, width, "total");
    return status;
}
