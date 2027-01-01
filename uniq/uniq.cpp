// uniq — report or omit repeated adjacent lines.
// C++26 showcase: std::string_view, std::ranges::equal, std::from_chars, std::println.

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <print>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct Options {
    bool count = false;       // -c
    bool repeated = false;    // -d
    bool unique_only = false; // -u
    bool ignore_case = false; // -i
    std::size_t skip_fields = 0; // -f
    std::size_t skip_chars = 0;  // -s
};

std::string_view extract_key(std::string_view line, const Options& opts) noexcept {
    std::size_t pos = 0;
    for (std::size_t f = 0; f < opts.skip_fields && pos < line.size(); ++f) {
        while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
        while (pos < line.size() && line[pos] != ' ' && line[pos] != '\t') ++pos;
    }
    pos = std::min(line.size(), pos + opts.skip_chars);
    return line.substr(pos);
}

bool keys_equal(std::string_view a, std::string_view b, const Options& opts) noexcept {
    const auto ka = extract_key(a, opts);
    const auto kb = extract_key(b, opts);
    if (!opts.ignore_case) return ka == kb;
    return std::ranges::equal(ka, kb, [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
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
            std::println("Usage: uniq [-cduif N] [-s N] [INPUT [OUTPUT]]\nFilter adjacent matching lines.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("uniq (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-f" || arg == "-s") && i + 1 < args.size()) {
            const std::string_view v(args[++i]);
            std::size_t& dst = (arg == "-f") ? opts.skip_fields : opts.skip_chars;
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), dst);
            if (ec != std::errc{} || ptr != v.data() + v.size()) {
                std::println(stderr, "uniq: invalid count '{}'", v);
                return 1;
            }
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'c') opts.count = true;
                else if (c == 'd') opts.repeated = true;
                else if (c == 'u') opts.unique_only = true;
                else if (c == 'i') opts.ignore_case = true;
                else { std::println(stderr, "uniq: invalid option -- '{}'", c); return 1; }
            }
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-') { std::println(stderr, "uniq: unrecognized option '{}'", arg); return 1; }
        files.push_back(arg);
    }

    std::ifstream fin;
    std::istream* in = &std::cin;
    if (!files.empty() && files[0] != "-") {
        fin.open(std::string(files[0]));
        if (!fin) { std::println(stderr, "uniq: {}: No such file", files[0]); return 1; }
        in = &fin;
    }

    std::ofstream fout;
    std::ostream* out = &std::cout;
    if (files.size() >= 2 && files[1] != "-") {
        fout.open(std::string(files[1]));
        if (!fout) { std::println(stderr, "uniq: cannot open '{}'", files[1]); return 1; }
        out = &fout;
    }

    std::string prev, line;
    std::uint64_t run = 0;
    auto emit = [&]() {
        if (run == 0) return;
        if (opts.repeated && run < 2) return;
        if (opts.unique_only && run > 1) return;
        if (opts.count) *out << std::format("{:7} {}\n", run, prev);
        else *out << prev << '\n';
    };

    while (std::getline(*in, line)) {
        if (run == 0) {
            prev = std::move(line);
            run = 1;
        } else if (keys_equal(prev, line, opts)) {
            ++run;
        } else {
            emit();
            prev = std::move(line);
            run = 1;
        }
    }
    emit();
    return 0;
}
