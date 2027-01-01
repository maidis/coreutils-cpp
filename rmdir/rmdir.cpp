// rmdir — remove empty directories.
// C++26 showcase: std::filesystem::{is_directory, is_empty, remove}, path::parent_path.

#include <filesystem>
#include <print>
#include <span>
#include <string_view>
#include <vector>

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));

    bool parents = false;
    bool ignore_non_empty = false;
    bool verbose = false;
    std::vector<fs::path> dirs;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: rmdir [-pv] [--ignore-fail-on-non-empty] DIRECTORY...");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("rmdir (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg == "--ignore-fail-on-non-empty") { ignore_non_empty = true; continue; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'p') parents = true;
                else if (c == 'v') verbose = true;
                else {
                    std::println(stderr, "rmdir: invalid option -- '{}'", c);
                    return 1;
                }
            }
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-') { std::println(stderr, "rmdir: unrecognized option '{}'", arg); return 1; }
        dirs.emplace_back(arg);
    }

    if (dirs.empty()) {
        std::println(stderr, "rmdir: missing operand");
        return 1;
    }

    auto remove_empty = [&](const fs::path& p) -> bool {
        std::error_code ec;
        if (!fs::is_directory(fs::symlink_status(p, ec))) {
            std::println(stderr, "rmdir: failed to remove '{}': Not a directory", p.string());
            return false;
        }
        if (!fs::is_empty(p, ec) || ec) {
            if (ignore_non_empty && !ec) return true;
            std::println(stderr, "rmdir: failed to remove '{}': Directory not empty", p.string());
            return false;
        }
        if (!fs::remove(p, ec) || ec) {
            std::println(stderr, "rmdir: failed to remove '{}': {}", p.string(), ec.message());
            return false;
        }
        if (verbose) std::println("rmdir: removing directory, '{}'", p.string());
        return true;
    };

    int status = 0;
    for (fs::path p : dirs) {
        if (!remove_empty(p)) {
            status = 1;
            continue;
        }
        if (parents) {
            for (fs::path cur = p.parent_path(); !cur.empty() && cur != cur.root_path(); cur = cur.parent_path()) {
                if (!remove_empty(cur)) break;
            }
        }
    }
    return status;
}
