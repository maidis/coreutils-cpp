// touch — change file timestamps or create empty files.
// C++26 showcase: std::filesystem::{last_write_time, file_time_type}, std::ofstream.

#include <filesystem>
#include <fstream>
#include <optional>
#include <print>
#include <span>
#include <string_view>
#include <vector>

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));

    bool no_create = false;
    std::optional<fs::path> ref_file;
    std::vector<fs::path> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: touch [-c] [-r REF_FILE] FILE...\nUpdate modification time of each FILE.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("touch (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-c" || arg == "--no-create")) { no_create = true; continue; }
        if (!opts_done && (arg == "-r" || arg == "--reference") && i + 1 < args.size()) {
            ref_file = args[++i];
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-') { std::println(stderr, "touch: unrecognized option '{}'", arg); return 1; }
        files.emplace_back(arg);
    }

    if (files.empty()) {
        std::println(stderr, "touch: missing file operand");
        return 1;
    }

    std::error_code ec;
    fs::file_time_type target_time = fs::file_time_type::clock::now();
    if (ref_file) {
        target_time = fs::last_write_time(*ref_file, ec);
        if (ec) {
            std::println(stderr, "touch: failed to get attributes of '{}': {}", ref_file->string(), ec.message());
            return 1;
        }
    }

    int status = 0;
    for (const auto& path : files) {
        ec.clear();
        if (!fs::exists(path, ec)) {
            if (no_create) continue;
            std::ofstream create(path, std::ios::binary | std::ios::app);
            if (!create) {
                std::println(stderr, "touch: cannot touch '{}': cannot create file", path.string());
                status = 1;
                continue;
            }
        }
        fs::last_write_time(path, target_time, ec);
        if (ec) {
            std::println(stderr, "touch: setting times of '{}': {}", path.string(), ec.message());
            status = 1;
        }
    }
    return status;
}
