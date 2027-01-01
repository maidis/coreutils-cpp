// nl — number lines of files.
// C++26 showcase: std::from_chars, std::println, std::ifstream.

#include <charconv>
#include <cstdint>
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

enum class Style { NonEmpty, All, None };

struct Options {
    Style style = Style::NonEmpty; // -b t|a|n
    int width = 6;                 // -w
    std::int64_t start = 1;        // -v
    std::int64_t step = 1;         // -i
    std::string_view sep = "\t";   // -s
};

void number_stream(std::istream& in, const Options& opts, std::int64_t& line_no) {
    std::string line;
    std::string out;
    out.reserve(65536);
    const int blank_pad = opts.width + static_cast<int>(opts.sep.size()) - 1;
    while (std::getline(in, line)) {
        const bool should_num = (opts.style == Style::All) ||
                                (opts.style == Style::NonEmpty && !line.empty());
        if (should_num) {
            std::format_to(std::back_inserter(out), "{:>{}}{}{}\n", line_no, opts.width, opts.sep, line);
            line_no += opts.step;
        } else {
            std::format_to(std::back_inserter(out), "{:{}} {}\n", "", blank_pad, line);
        }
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

    auto parse_i64 = [](std::string_view sv, std::int64_t& out) -> bool {
        auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), out);
        return ec == std::errc{} && ptr == sv.data() + sv.size();
    };

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: nl [-b a|t|n] [-w WIDTH] [-v START] [-i INCR] [-s SEP] [FILE]...");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("nl (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg == "-b" && i + 1 < args.size()) {
            const std::string_view v(args[++i]);
            if (v == "a") opts.style = Style::All;
            else if (v == "t") opts.style = Style::NonEmpty;
            else if (v == "n") opts.style = Style::None;
            else { std::println(stderr, "nl: invalid numbering style '{}'", v); return 1; }
            continue;
        }
        if (!opts_done && arg == "-w" && i + 1 < args.size()) {
            std::int64_t w = 0;
            if (!parse_i64(args[++i], w) || w <= 0) { std::println(stderr, "nl: invalid width"); return 1; }
            opts.width = static_cast<int>(w);
            continue;
        }
        if (!opts_done && arg == "-v" && i + 1 < args.size()) {
            if (!parse_i64(args[++i], opts.start)) { std::println(stderr, "nl: invalid start"); return 1; }
            continue;
        }
        if (!opts_done && arg == "-i" && i + 1 < args.size()) {
            if (!parse_i64(args[++i], opts.step)) { std::println(stderr, "nl: invalid increment"); return 1; }
            continue;
        }
        if (!opts_done && arg == "-s" && i + 1 < args.size()) {
            opts.sep = args[++i];
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-') { std::println(stderr, "nl: unrecognized option '{}'", arg); return 1; }
        files.push_back(arg);
    }
    if (files.empty()) files.push_back("-");
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    int status = 0;
    std::int64_t line_no = opts.start;
    for (std::string_view path : files) {
        if (path == "-") {
            number_stream(std::cin, opts, line_no);
        } else {
            std::ifstream in{std::string(path)};
            if (!in) {
                std::println(stderr, "nl: {}: No such file or directory", path);
                status = 1;
                continue;
            }
            number_stream(in, opts, line_no);
        }
    }
    std::cout.flush();
    if (!std::cout) { std::println(stderr, "nl: write error"); return 1; }
    return status;
}
