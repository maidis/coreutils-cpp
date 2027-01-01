// mkdir — make directories.
// C++26 showcase: std::filesystem::{create_directory, create_directories}, std::error_code.

#include <filesystem>
#include <print>
#include <span>
#include <string_view>
#include <vector>

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));

    bool parents = false;
    bool verbose = false;
    std::vector<fs::path> dirs;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: mkdir [-pv] DIRECTORY...\nCreate the DIRECTORY(ies), if they do not already exist.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("mkdir (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-p" || arg == "--parents")) { parents = true; continue; }
        if (!opts_done && (arg == "-v" || arg == "--verbose")) { verbose = true; continue; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'p') parents = true;
                else if (c == 'v') verbose = true;
                else {
                    std::println(stderr, "mkdir: invalid option -- '{}'", c);
                    return 1;
                }
            }
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-') { std::println(stderr, "mkdir: unrecognized option '{}'", arg); return 1; }
        dirs.emplace_back(arg);
    }

    if (dirs.empty()) {
        std::println(stderr, "mkdir: missing operand");
        return 1;
    }

    int status = 0;
    for (const auto& dir : dirs) {
        std::error_code ec;
        const bool created = parents ? fs::create_directories(dir, ec)
                                     : fs::create_directory(dir, ec);
        if (ec || (!created && !parents)) {
            const std::string msg = ec ? ec.message() : "File exists";
            std::println(stderr, "mkdir: cannot create directory '{}': {}", dir.string(), msg);
            status = 1;
        } else if (verbose && created) {
            std::println("mkdir: created directory '{}'", dir.string());
        }
    }
    return status;
}
