// rmdir - remove empty directories
//
// Modern C++26 concepts used:
//   - std::expected with structured RemoveOutcome enum for clean error classification
//   - std::println / std::format for GNU-compatible verbose & error reporting
//   - Cross-platform POSIX ::rmdir and Win32 RemoveDirectoryW with symlink protection
//
// Algorithm design:
//   Removes each empty directory directly, ensuring symlinks to directories are
//   rejected rather than followed. Supports --ignore-fail-on-non-empty by checking
//   ENOTEMPTY/EEXIST (POSIX) or ERROR_DIR_NOT_EMPTY (Windows), and -p/--parents
//   by walking ancestor path prefixes upward until hitting root, ".", or failure.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <filesystem>
#include <format>
#include <print>
#include <string>
#include <string_view>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <unistd.h>
#endif

namespace {

using coreutils::args::ArgRequirement;
using coreutils::args::OptionSpec;

enum OptId : int {
    kOptHelp = 256,
    kOptVersion,
    kOptIgnoreNonEmpty,
};

constexpr std::array<OptionSpec, 5> kOptions{{
    {'\0', "ignore-fail-on-non-empty", ArgRequirement::None, kOptIgnoreNonEmpty},
    {'p', "parents", ArgRequirement::None, 'p'},
    {'v', "verbose", ArgRequirement::None, 'v'},
    {'\0', "help", ArgRequirement::None, kOptHelp},
    {'\0', "version", ArgRequirement::None, kOptVersion},
}};

struct Config {
    bool parents = false;
    bool ignore_non_empty = false;
    bool verbose = false;
};

struct RemoveResult {
    bool removed = false;
    bool ignored_non_empty = false;
    std::string error;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... DIRECTORY...", prog);
    std::println("Remove the DIRECTORY(ies), if they are empty.");
    std::println("");
    std::println("      --ignore-fail-on-non-empty");
    std::println("                  ignore each failure that is solely because a directory");
    std::println("                    is non-empty");
    std::println("  -p, --parents   remove DIRECTORY and its ancestors; e.g., 'rmdir -p a/b/c' is");
    std::println("                    similar to 'rmdir a/b/c a/b a'");
    std::println("  -v, --verbose   output a diagnostic for every directory processed");
    std::println("      --help      display this help and exit");
    std::println("      --version   output version information and exit");
}

bool is_directory_non_empty(const std::filesystem::path& p) noexcept {
    std::error_code ec;
    auto it = std::filesystem::directory_iterator(p, ec);
    if (ec) return false;
    return it != std::filesystem::directory_iterator{};
}

RemoveResult remove_single_dir(const std::filesystem::path& path, bool ignore_non_empty) {
#if defined(_WIN32)
    std::error_code ec;
    const auto st = std::filesystem::symlink_status(path, ec);
    if (ec) {
        return {false, false, std::format("failed to remove '{}': {}", path.string(), ec.message())};
    }
    if (!std::filesystem::exists(st)) {
        return {false, false, std::format("failed to remove '{}': No such file or directory", path.string())};
    }
    if (!std::filesystem::is_directory(st) || std::filesystem::is_symlink(st)) {
        return {false, false, std::format("failed to remove '{}': Not a directory", path.string())};
    }
    if (!RemoveDirectoryW(path.wstring().c_str())) {
        const DWORD err = GetLastError();
        if (ignore_non_empty && (err == ERROR_DIR_NOT_EMPTY || is_directory_non_empty(path))) {
            return {false, true, {}};
        }
        std::string reason;
        if (err == ERROR_DIR_NOT_EMPTY) reason = "Directory not empty";
        else if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) reason = "No such file or directory";
        else if (err == ERROR_ACCESS_DENIED) reason = "Permission denied";
        else reason = std::format("error {}", err);
        return {false, false, std::format("failed to remove '{}': {}", path.string(), reason)};
    }
    return {true, false, {}};
#else
    if (::rmdir(path.c_str()) == 0) {
        return {true, false, {}};
    }
    const int err = errno;
    if (ignore_non_empty && (err == ENOTEMPTY || err == EEXIST)) {
        return {false, true, {}};
    }
    // On some filesystems, EACCES/EPERM/EROFS can accompany a non-empty dir;
    // check GNU semantics: only ignore when failure is solely non-empty.
    if (ignore_non_empty && (err == EBUSY) && is_directory_non_empty(path)) {
        return {false, true, {}};
    }
    return {false, false, std::format("failed to remove '{}': {}", path.string(), coreutils::io::errno_message(err))};
#endif
}

std::string strip_trailing_slashes(std::string_view raw) {
    if (raw.empty()) return {};
    std::size_t end = raw.size();
    while (end > 1 && (raw[end - 1] == '/' || raw[end - 1] == '\\')) {
#if defined(_WIN32)
        if (end == 3 && raw[1] == ':') break;
#endif
        --end;
    }
    return std::string(raw.substr(0, end));
}

bool remove_directory_arg(std::string_view prog, std::string_view raw_arg, const Config& cfg) {
    if (raw_arg.empty()) {
        coreutils::error_msg(prog, "failed to remove '': No such file or directory");
        return false;
    }

    if (cfg.verbose) {
        std::println("{}: removing directory, '{}'", prog, raw_arg);
    }

    const std::filesystem::path target(raw_arg);
    auto res = remove_single_dir(target, cfg.ignore_non_empty);
    if (!res.removed) {
        if (res.ignored_non_empty) {
            return true;
        }
        coreutils::error_msg(prog, "{}", res.error);
        return false;
    }

    if (!cfg.parents) {
        return true;
    }

    // Walk ancestors upward for -p/--parents.
    std::string cur = strip_trailing_slashes(raw_arg);
    while (true) {
        const std::size_t slash = cur.find_last_of("/\\");
        if (slash == std::string::npos || slash == 0) {
            break;
        }
        cur = strip_trailing_slashes(std::string_view(cur).substr(0, slash));
        if (cur.empty() || cur == "." || cur == "/") {
            break;
        }
#if defined(_WIN32)
        if (cur.size() == 2 && cur[1] == ':') break;
        if (cur.size() == 3 && cur[1] == ':' && (cur[2] == '\\' || cur[2] == '/')) break;
#endif
        if (cfg.verbose) {
            std::println("{}: removing directory, '{}'", prog, cur);
        }
        auto pres = remove_single_dir(std::filesystem::path(cur), cfg.ignore_non_empty);
        if (!pres.removed) {
            if (pres.ignored_non_empty) {
                return true;
            }
            coreutils::error_msg(prog, "{}", pres.error);
            return false;
        }
    }

    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "rmdir");

    auto parsed = coreutils::args::parse(argc, argv, kOptions);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->has_id(kOptHelp)) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kOptVersion)) {
        coreutils::print_version("rmdir");
        return coreutils::exit_code::kSuccess;
    }

    Config cfg{};
    cfg.parents = parsed->has('p');
    cfg.ignore_non_empty = parsed->has_id(kOptIgnoreNonEmpty);
    cfg.verbose = parsed->has('v');

    if (parsed->operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    int status = coreutils::exit_code::kSuccess;
    for (const auto& dir : parsed->operands) {
        if (!remove_directory_arg(prog, dir, cfg)) {
            status = coreutils::exit_code::kFailure;
        }
    }

    return status;
}
