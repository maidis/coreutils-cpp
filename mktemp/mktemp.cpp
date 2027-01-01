// mktemp — create a temporary file or directory safely.
// C++26 showcase: std::filesystem::temp_directory_path, std::random_device, std::mt19937_64.

#include <filesystem>
#include <fstream>
#include <optional>
#include <print>
#include <random>
#include <span>
#include <string>
#include <string_view>

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));

    bool make_dir = false;
    bool dry_run = false;
    std::optional<fs::path> tmpdir;
    std::string tmpl = "tmp.XXXXXXXXXX";
    bool has_tmpl = false;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: mktemp [-du] [-p DIR] [TEMPLATE]\nCreate a temporary file or directory.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("mktemp (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-d" || arg == "--directory")) { make_dir = true; continue; }
        if (!opts_done && (arg == "-u" || arg == "--dry-run")) { dry_run = true; continue; }
        if (!opts_done && (arg == "-p" || arg == "--tmpdir") && i + 1 < args.size()) {
            tmpdir = args[++i];
            continue;
        }
        tmpl = std::string(arg);
        has_tmpl = true;
    }

    const std::size_t x_end = tmpl.find_last_of('X');
    if (x_end == std::string::npos) {
        std::println(stderr, "mktemp: too few X's in template '{}'", tmpl);
        return 1;
    }
    std::size_t x_start = x_end;
    while (x_start > 0 && tmpl[x_start - 1] == 'X') --x_start;
    if (x_end - x_start + 1 < 3) {
        std::println(stderr, "mktemp: too few X's in template '{}'", tmpl);
        return 1;
    }

    std::error_code ec;
    const fs::path base = tmpdir ? *tmpdir : (has_tmpl && fs::path(tmpl).has_parent_path() ? fs::path{} : fs::temp_directory_path(ec));

    constexpr std::string_view kChars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    std::mt19937_64 rng(std::random_device{}());
    std::uniform_int_distribution<std::size_t> dist(0, kChars.size() - 1);

    for (int attempt = 0; attempt < 256; ++attempt) {
        std::string name = tmpl;
        for (std::size_t k = x_start; k <= x_end; ++k) name[k] = kChars[dist(rng)];
        const fs::path candidate = base.empty() ? fs::path(name) : (base / name);

        if (fs::exists(candidate, ec)) continue;
        if (dry_run) {
            std::println("{}", candidate.string());
            return 0;
        }
        if (make_dir) {
            if (fs::create_directory(candidate, ec) && !ec) {
                std::println("{}", candidate.string());
                return 0;
            }
        } else {
            std::ofstream out(candidate, std::ios::binary);
            if (out) {
                std::println("{}", candidate.string());
                return 0;
            }
        }
    }

    std::println(stderr, "mktemp: failed to create temporary entry from template '{}'", tmpl);
    return 1;
}
