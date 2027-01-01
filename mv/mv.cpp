// mv — move (rename) files with cross-filesystem copy+remove fallback.
// C++26 showcase: std::filesystem::{rename, copy, remove_all}, std::error_code.

#include <filesystem>
#include <print>
#include <span>
#include <string_view>
#include <vector>

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));

    bool no_clobber = false;
    bool verbose = false;
    std::vector<fs::path> operands;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: mv [-fnv] SOURCE... DEST\nRename SOURCE to DEST, or move SOURCE(s) to DIRECTORY.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("mv (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'n') no_clobber = true;
                else if (c == 'f') no_clobber = false;
                else if (c == 'v') verbose = true;
                else {
                    std::println(stderr, "mv: invalid option -- '{}'", c);
                    return 1;
                }
            }
            continue;
        }
        operands.emplace_back(arg);
    }

    if (operands.size() < 2) {
        std::println(stderr, "mv: missing file operand");
        return 1;
    }

    auto move_one = [&](const fs::path& src, const fs::path& dst) -> bool {
        std::error_code ec;
        if (!fs::exists(fs::symlink_status(src, ec))) {
            std::println(stderr, "mv: cannot stat '{}': No such file or directory", src.string());
            return false;
        }
        if (no_clobber && fs::exists(fs::symlink_status(dst, ec))) {
            return true;
        }
        if (fs::exists(fs::symlink_status(dst, ec)) && !ec && fs::equivalent(src, dst, ec) && !ec) {
            std::println(stderr, "mv: '{}' and '{}' are the same file", src.string(), dst.string());
            return false;
        }
        ec.clear();
        fs::rename(src, dst, ec);
        if (ec == std::errc::cross_device_link) {
            ec.clear();
            fs::copy(src, dst,
                     fs::copy_options::recursive | fs::copy_options::overwrite_existing | fs::copy_options::copy_symlinks,
                     ec);
            if (!ec) fs::remove_all(src, ec);
        }
        if (ec) {
            std::println(stderr, "mv: cannot move '{}' to '{}': {}", src.string(), dst.string(), ec.message());
            return false;
        }
        if (verbose) std::println("renamed '{}' -> '{}'", src.string(), dst.string());
        return true;
    };

    const fs::path& dest = operands.back();
    std::error_code ec;
    const bool dest_is_dir = fs::is_directory(dest, ec) && !ec;

    if (operands.size() > 2 && !dest_is_dir) {
        std::println(stderr, "mv: target '{}' is not a directory", dest.string());
        return 1;
    }

    auto leaf_name = [](const fs::path& p) -> fs::path {
        const fs::path clean = p.lexically_normal();
        return clean.filename().empty() ? clean.parent_path().filename() : clean.filename();
    };

    int status = 0;
    if (dest_is_dir) {
        for (std::size_t i = 0; i + 1 < operands.size(); ++i) {
            if (!move_one(operands[i], dest / leaf_name(operands[i]))) status = 1;
        }
    } else {
        if (!move_one(operands[0], dest)) status = 1;
    }
    return status;
}
