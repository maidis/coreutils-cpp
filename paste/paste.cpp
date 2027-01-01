// paste — merge lines of files.
// C++26 showcase: std::unique_ptr<std::istream>, parallel & serial (-s) stream merging.

#include <fstream>
#include <iostream>
#include <memory>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

std::string unescape_delims(std::string_view raw) {
    std::string out;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            switch (raw[++i]) {
                case 'n': out.push_back('\n'); break;
                case 't': out.push_back('\t'); break;
                case '0': out.push_back('\0'); break;
                case '\\': out.push_back('\\'); break;
                default: out.push_back(raw[i]); break;
            }
        } else {
            out.push_back(raw[i]);
        }
    }
    if (out.empty()) out.push_back('\t');
    return out;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool serial = false;
    std::string delims = "\t";
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: paste [-s] [-d LIST] [FILE]...\nMerge lines of files.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("paste (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-s" || arg == "--serial")) { serial = true; continue; }
        if (!opts_done && arg == "-d" && i + 1 < args.size()) { delims = unescape_delims(args[++i]); continue; }
        if (!opts_done && arg.starts_with("-d") && arg.size() > 2) { delims = unescape_delims(arg.substr(2)); continue; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-') { std::println(stderr, "paste: unrecognized option '{}'", arg); return 1; }
        files.push_back(arg);
    }
    if (files.empty()) files.push_back("-");

    if (serial) {
        int status = 0;
        for (std::string_view path : files) {
            std::ifstream file_in;
            std::istream* in = &std::cin;
            if (path != "-") {
                file_in.open(std::string(path));
                if (!file_in) { std::println(stderr, "paste: {}: No such file", path); status = 1; continue; }
                in = &file_in;
            }
            std::string line;
            std::size_t idx = 0;
            while (std::getline(*in, line)) {
                if (idx > 0) std::print("{}", delims[(idx - 1) % delims.size()]);
                std::print("{}", line);
                ++idx;
            }
            if (idx > 0) std::println("");
        }
        return status;
    }

    // Parallel merge: one line from each input stream per output row.
    std::vector<std::unique_ptr<std::ifstream>> owned;
    std::vector<std::istream*> streams;
    for (std::string_view path : files) {
        if (path == "-") {
            streams.push_back(&std::cin);
        } else {
            auto f = std::make_unique<std::ifstream>(std::string(path));
            if (!*f) { std::println(stderr, "paste: {}: No such file", path); return 1; }
            streams.push_back(f.get());
            owned.push_back(std::move(f));
        }
    }

    while (true) {
        std::vector<std::string> row(streams.size());
        bool any_read = false;
        for (std::size_t i = 0; i < streams.size(); ++i) {
            if (std::getline(*streams[i], row[i])) any_read = true;
        }
        if (!any_read) break;
        for (std::size_t i = 0; i < row.size(); ++i) {
            if (i > 0) std::print("{}", delims[(i - 1) % delims.size()]);
            std::print("{}", row[i]);
        }
        std::println("");
    }
    return 0;
}
