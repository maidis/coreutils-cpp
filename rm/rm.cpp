// rm — remove files or directories.
// C++26 showcase: std::filesystem::{symlink_status, remove, remove_all}, root preservation guard.

#include <filesystem>
#include <print>
#include <span>
#include <string_view>
#include <vector>

namespace {

bool is_root_path(const std::filesystem::path& p) {
    std::error_code ec;
    const auto canon = std::filesystem::weakly_canonical(p, ec);
    return !ec && canon == canon.root_path();
}

bool is_dot_or_dotdot(const std::filesystem::path& p) {
    const auto fn = p.filename();
    return fn == "." || fn == "..";
}

} // namespace

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));

    bool force = false;
    bool recursive = false;
    bool remove_empty_dirs = false;
    bool verbose = false;
    std::vector<fs::path> targets;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: rm [-fdrRv] FILE...\nRemove (unlink) the FILE(s).");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("rm (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'f') force = true;
                else if (c == 'r' || c == 'R') recursive = true;
                else if (c == 'd') remove_empty_dirs = true;
                else if (c == 'v') verbose = true;
                else {
                    std::println(stderr, "rm: invalid option -- '{}'", c);
                    return 1;
                }
            }
            continue;
        }
        targets.emplace_back(arg);
    }

    if (targets.empty()) {
        if (force) return 0;
        std::println(stderr, "rm: missing operand");
        return 1;
    }

    int status = 0;
    for (const auto& target : targets) {
        if (is_dot_or_dotdot(target)) {
            std::println(stderr, "rm: refusing to remove '.' or '..' directory: skipping '{}'", target.string());
            status = 1;
            continue;
        }
        if (is_root_path(target)) {
            std::println(stderr, "rm: refusing to operate recursively on root '{}'", target.string());
            status = 1;
            continue;
        }

        std::error_code ec;
        const auto st = fs::symlink_status(target, ec);
        if (ec || !fs::exists(st)) {
            if (!force) {
                std::println(stderr, "rm: cannot remove '{}': No such file or directory", target.string());
                status = 1;
            }
            continue;
        }

        if (fs::is_directory(st)) {
            if (recursive) {
                fs::remove_all(target, ec);
            } else if (remove_empty_dirs) {
                if (!fs::is_empty(target, ec)) {
                    std::println(stderr, "rm: cannot remove '{}': Directory not empty", target.string());
                    status = 1;
                    continue;
                }
                fs::remove(target, ec);
            } else {
                std::println(stderr, "rm: cannot remove '{}': Is a directory", target.string());
                status = 1;
                continue;
            }
        } else {
            fs::remove(target, ec);
        }

        if (ec) {
            std::println(stderr, "rm: cannot remove '{}': {}", target.string(), ec.message());
            status = 1;
        } else if (verbose) {
            std::println("removed '{}'", target.string());
        }
    }
    return status;
}
