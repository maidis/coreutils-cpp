// cat — concatenate files and print on the standard output.
// C++26 showcase: std::ifstream, std::span, std::print, streaming line formatting.

#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct Options {
    bool number_all = false;      // -n
    bool number_nonblank = false; // -b
    bool squeeze_blank = false;   // -s
    bool show_ends = false;       // -E
    bool show_tabs = false;       // -T

    bool has_transforms() const noexcept {
        return number_all || number_nonblank || squeeze_blank || show_ends || show_tabs;
    }
};

void copy_stream(std::istream& in, const Options& opts, std::uint64_t& line_no, bool& prev_blank) {
    if (!opts.has_transforms()) {
        std::array<char, 65536> buf{};
        while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
            std::cout.write(buf.data(), in.gcount());
        }
        return;
    }

    std::string line;
    std::string out;
    out.reserve(65536);
    while (std::getline(in, line)) {
        const bool is_blank = line.empty();
        if (opts.squeeze_blank && is_blank && prev_blank) continue;
        prev_blank = is_blank;

        if (opts.number_nonblank) {
            if (!is_blank) std::format_to(std::back_inserter(out), "{:6}\t", line_no++);
        } else if (opts.number_all) {
            std::format_to(std::back_inserter(out), "{:6}\t", line_no++);
        }

        if (opts.show_tabs) {
            for (char c : line) {
                if (c == '\t') out.append("^I");
                else out.push_back(c);
            }
        } else {
            out.append(line);
        }

        if (opts.show_ends) out.push_back('$');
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
    Options opts{};
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: cat [-nbsET] [FILE]...\nConcatenate FILE(s) to standard output.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("cat (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'n') opts.number_all = true;
                else if (c == 'b') { opts.number_nonblank = true; opts.number_all = true; }
                else if (c == 's') opts.squeeze_blank = true;
                else if (c == 'E') opts.show_ends = true;
                else if (c == 'T') opts.show_tabs = true;
                else {
                    std::println(stderr, "cat: invalid option -- '{}'", c);
                    return 1;
                }
            }
            continue;
        }
        files.push_back(arg);
    }
    if (files.empty()) files.push_back("-");
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    int status = 0;
    std::uint64_t line_no = 1;
    bool prev_blank = false;
    for (std::string_view path : files) {
        if (path == "-") {
            copy_stream(std::cin, opts, line_no, prev_blank);
            if (std::cin.bad()) { std::println(stderr, "cat: -: read error"); status = 1; }
        } else {
            std::error_code ec;
            if (std::filesystem::is_directory(path, ec)) {
                std::println(stderr, "cat: {}: Is a directory", path);
                status = 1;
                continue;
            }
            std::ifstream in(std::string(path), std::ios::binary);
            if (!in) {
                std::println(stderr, "cat: {}: No such file or directory", path);
                status = 1;
                continue;
            }
            copy_stream(in, opts, line_no, prev_blank);
            if (in.bad()) { std::println(stderr, "cat: {}: read error", path); status = 1; }
        }
    }
    std::cout.flush();
    if (!std::cout) { std::println(stderr, "cat: write error"); return 1; }
    return status;
}
