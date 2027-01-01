// cp — copy files and directories.
// C++26 showcase: std::filesystem::{copy, copy_file, copy_options}, std::error_code.

#include <filesystem>
#include <print>
#include <span>
#include <string_view>
#include <vector>

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));

    bool recursive = false;
    bool no_clobber = false;
    bool update = false;
    bool verbose = false;
    std::vector<fs::path> operands;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: cp [-rRnuv] SOURCE... DEST\nCopy SOURCE to DEST, or multiple SOURCE(s) to DIRECTORY.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("cp (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'r' || c == 'R') recursive = true;
                else if (c == 'n') no_clobber = true;
                else if (c == 'u') update = true;
                else if (c == 'v') verbose = true;
                else if (c == 'f') no_clobber = false;
                else {
                    std::println(stderr, "cp: invalid option -- '{}'", c);
                    return 1;
                }
            }
            continue;
        }
        operands.emplace_back(arg);
    }

    if (operands.size() < 2) {
        std::println(stderr, "cp: missing file operand");
        return 1;
    }

    fs::copy_options copts = fs::copy_options::overwrite_existing;
    if (no_clobber) copts = fs::copy_options::skip_existing;
    else if (update) copts = fs::copy_options::update_existing;
    if (recursive) copts |= fs::copy_options::recursive;

    auto copy_one = [&](const fs::path& src, const fs::path& dst) -> bool {
        std::error_code ec;
        if (!fs::exists(src, ec)) {
            std::println(stderr, "cp: cannot stat '{}': No such file or directory", src.string());
            return false;
        }
        if (fs::exists(dst, ec) && !ec && fs::equivalent(src, dst, ec) && !ec) {
            std::println(stderr, "cp: '{}' and '{}' are the same file", src.string(), dst.string());
            return false;
        }
        ec.clear();
        if (fs::is_directory(src, ec) && !recursive) {
            std::println(stderr, "cp: -r not specified; omitting directory '{}'", src.string());
            return false;
        }
        if (fs::is_directory(src, ec)) {
            fs::create_directories(dst, ec);
            fs::copy(src, dst, copts, ec);
        } else {
            fs::copy_file(src, dst, copts, ec);
        }
        if (ec) {
            std::println(stderr, "cp: cannot copy '{}' to '{}': {}", src.string(), dst.string(), ec.message());
            return false;
        }
        if (verbose) std::println("'{}' -> '{}'", src.string(), dst.string());
        return true;
    };

    const fs::path& dest = operands.back();
    std::error_code ec;
    const bool dest_is_dir = fs::is_directory(dest, ec) && !ec;

    if (operands.size() > 2 && !dest_is_dir) {
        std::println(stderr, "cp: target '{}' is not a directory", dest.string());
        return 1;
    }

    auto leaf_name = [](const fs::path& p) -> fs::path {
        const fs::path clean = p.lexically_normal();
        return clean.filename().empty() ? clean.parent_path().filename() : clean.filename();
    };

    int status = 0;
    if (dest_is_dir) {
        for (std::size_t i = 0; i + 1 < operands.size(); ++i) {
            if (!copy_one(operands[i], dest / leaf_name(operands[i]))) status = 1;
        }
    } else {
        if (!copy_one(operands[0], dest)) status = 1;
    }
    return status;
}
