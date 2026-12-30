// sync — synchronize cached writes to persistent storage.
#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <filesystem>
#include <print>

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "sync");

    constexpr std::array<coreutils::args::OptionSpec, 4> kOpts = {{
        {'d', "data", coreutils::args::ArgRequirement::None, 'd'},
        {'f', "file-system", coreutils::args::ArgRequirement::None, 'f'},
        {'\0', "help", coreutils::args::ArgRequirement::None, 1000},
        {'\0', "version", coreutils::args::ArgRequirement::None, 1001},
    }};

    auto parsed = coreutils::args::parse(argc, argv, kOpts);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (parsed->has_id(1000)) {
        std::println("Usage: {} [OPTION] [FILE]...", prog);
        std::println("Synchronize cached writes to persistent storage.\n");
        std::println("  -d, --data             sync only file data, no unneeded metadata");
        std::println("  -f, --file-system      sync the file systems that contain the files");
        std::println("      --help             display this help and exit");
        std::println("      --version          output version information and exit");
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(1001)) {
        coreutils::print_version("sync");
        return coreutils::exit_code::kSuccess;
    }

    const bool data_only = parsed->has('d');
    const bool file_system = parsed->has('f');
    if (data_only && file_system) {
        coreutils::error_msg(prog, "cannot specify both --data and --file-system");
        return coreutils::exit_code::kFailure;
    }
    if (data_only && parsed->operands.empty()) {
        coreutils::error_msg(prog, "--data needs at least one argument");
        return coreutils::exit_code::kFailure;
    }

    if (parsed->operands.empty()) {
        coreutils::platform::sync_filesystems();
        return coreutils::exit_code::kSuccess;
    }

    int rc = coreutils::exit_code::kSuccess;
    for (const auto& op : parsed->operands) {
        if (auto res = coreutils::platform::sync_path(std::filesystem::path(op), data_only, file_system); !res) {
            coreutils::error_msg(prog, "{}", res.error());
            rc = coreutils::exit_code::kFailure;
        }
    }
    return rc;
}
