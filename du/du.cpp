// du — estimate file space usage.
// C++26 showcase: std::filesystem::directory_iterator, recursion, std::format, std::println.

#include <array>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace {

struct Options {
    bool summary = false;   // -s
    bool all_files = false; // -a
    bool human = false;     // -h
    bool bytes = false;     // -b
    std::optional<std::size_t> max_depth;
};

std::string format_size(std::uint64_t raw_bytes, const Options& opts) {
    if (opts.bytes) return std::to_string(raw_bytes);
    if (!opts.human) return std::to_string((raw_bytes + 1023ULL) / 1024ULL);

    constexpr std::array units{"B", "K", "M", "G", "T", "P"};
    double val = static_cast<double>(raw_bytes);
    std::size_t idx = 0;
    while (val >= 1024.0 && idx + 1 < units.size()) {
        val /= 1024.0;
        ++idx;
    }
    if (idx == 0) return std::format("{}", raw_bytes);
    return (val < 10.0) ? std::format("{:.1f}{}", val, units[idx])
                        : std::format("{:.0f}{}", val, units[idx]);
}

std::uint64_t walk(const fs::path& path, const Options& opts, std::size_t depth, int& status) {
    std::error_code ec;
    const auto st = fs::symlink_status(path, ec);
    if (ec || !fs::exists(st)) {
        std::println(stderr, "du: cannot access '{}': No such file or directory", path.string());
        status = 1;
        return 0;
    }

    if (!fs::is_directory(st)) {
        const std::uint64_t sz = fs::is_regular_file(st) ? fs::file_size(path, ec) : 0;
        if (depth == 0 || (opts.all_files && !opts.summary && (!opts.max_depth || depth <= *opts.max_depth))) {
            std::println("{}\t{}", format_size(sz, opts), path.string());
        }
        return sz;
    }

    std::uint64_t total = 0;
    for (const auto& entry : fs::directory_iterator(path, ec)) {
        total += walk(entry.path(), opts, depth + 1, status);
    }
    if (ec) {
        std::println(stderr, "du: cannot read directory '{}': {}", path.string(), ec.message());
        status = 1;
    }

    const bool should_print = (depth == 0) || (!opts.summary && (!opts.max_depth || depth <= *opts.max_depth));
    if (should_print) {
        std::println("{}\t{}", format_size(total, opts), path.string());
    }
    return total;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    Options opts{};
    std::vector<fs::path> targets;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: du [-sahb] [-d DEPTH] [FILE]...\nSummarize disk usage of the set of FILEs.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("du (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg == "-d" && i + 1 < args.size()) {
            const std::string_view val(args[++i]);
            std::size_t d = 0;
            auto [ptr, ec] = std::from_chars(val.data(), val.data() + val.size(), d);
            if (ec != std::errc{} || ptr != val.data() + val.size()) {
                std::println(stderr, "du: invalid max depth '{}'", val);
                return 1;
            }
            opts.max_depth = d;
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 's') opts.summary = true;
                else if (c == 'a') opts.all_files = true;
                else if (c == 'h') opts.human = true;
                else if (c == 'b') opts.bytes = true;
                else {
                    std::println(stderr, "du: invalid option -- '{}'", c);
                    return 1;
                }
            }
            continue;
        }
        targets.emplace_back(arg);
    }

    if (targets.empty()) targets.emplace_back(".");

    int status = 0;
    for (const auto& t : targets) {
        (void)walk(t, opts, 0, status);
    }
    return status;
}
