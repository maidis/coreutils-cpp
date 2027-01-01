// ln — make links between files (hard links & symbolic links).
// C++26 showcase: std::filesystem::{create_hard_link, create_symlink, create_directory_symlink}.

#include <filesystem>
#include <print>
#include <span>
#include <string_view>
#include <vector>

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));

    bool symbolic = false;
    bool force = false;
    bool verbose = false;
    std::vector<fs::path> operands;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: ln [-sfv] TARGET LINK_NAME\n  or:  ln [-sfv] TARGET... DIRECTORY");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("ln (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 's') symbolic = true;
                else if (c == 'f') force = true;
                else if (c == 'v') verbose = true;
                else {
                    std::println(stderr, "ln: invalid option -- '{}'", c);
                    return 1;
                }
            }
            continue;
        }
        operands.emplace_back(arg);
    }

    if (operands.size() < 2) {
        std::println(stderr, "ln: missing file operand");
        return 1;
    }

    auto make_link = [&](const fs::path& target, const fs::path& link_path) -> bool {
        std::error_code ec;
        if (force && fs::exists(fs::symlink_status(link_path, ec))) {
            fs::remove(link_path, ec);
            ec.clear();
        }
        if (symbolic) {
            if (fs::is_directory(target, ec) && !ec) {
                fs::create_directory_symlink(target, link_path, ec);
            } else {
                ec.clear();
                fs::create_symlink(target, link_path, ec);
            }
        } else {
            fs::create_hard_link(target, link_path, ec);
        }
        if (ec) {
            std::println(stderr, "ln: failed to create link '{}' -> '{}': {}",
                         link_path.string(), target.string(), ec.message());
            return false;
        }
        if (verbose) std::println("'{}' -> '{}'", link_path.string(), target.string());
        return true;
    };

    const fs::path& dest = operands.back();
    std::error_code ec;
    const bool dest_is_dir = fs::is_directory(dest, ec) && !ec;

    if (operands.size() > 2 && !dest_is_dir) {
        std::println(stderr, "ln: target '{}' is not a directory", dest.string());
        return 1;
    }

    int status = 0;
    if (dest_is_dir) {
        for (std::size_t i = 0; i + 1 < operands.size(); ++i) {
            if (!make_link(operands[i], dest / operands[i].filename())) status = 1;
        }
    } else {
        if (!make_link(operands[0], dest)) status = 1;
    }
    return status;
}
