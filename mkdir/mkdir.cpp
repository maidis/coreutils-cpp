// mkdir - make directories
//
// Modern C++26 concepts used:
//   - std::expected / std::optional for clean error handling and optional modes
//   - std::filesystem::path component traversal for portable -p/--parents
//   - coreutils::parse::apply_chmod_mode for full symbolic & octal -m/--mode support
//
// Algorithm design:
//   Without -p, creates each directory directly and applies any explicit -m mode
//   (bypassing umask for the specified mode, matching POSIX/GNU).
//   With -p, iterates over path prefixes from root to leaf, creating missing
//   intermediate directories with (0777 & ~umask) | 0300 so nested subdirectories
//   can always be created even under restrictive umasks, and applies -m only to
//   the final target directory.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#  include <sys/stat.h>
#endif

namespace {

using coreutils::args::ArgRequirement;
using coreutils::args::OptionSpec;

enum OptId : int {
    kOptHelp = 256,
    kOptVersion,
};

constexpr std::array<OptionSpec, 5> kOptions{{
    {'m', "mode", ArgRequirement::Required, 'm'},
    {'p', "parents", ArgRequirement::None, 'p'},
    {'v', "verbose", ArgRequirement::None, 'v'},
    {'\0', "help", ArgRequirement::None, kOptHelp},
    {'\0', "version", ArgRequirement::None, kOptVersion},
}};

struct Config {
    bool parents = false;
    bool verbose = false;
    std::optional<std::uint32_t> mode = std::nullopt;
    std::uint32_t umask_val = 0022;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... DIRECTORY...", prog);
    std::println("Create the DIRECTORY(ies), if they do not already exist.");
    std::println("");
    std::println("  -m, --mode=MODE   set file mode (as in chmod), not a=rwx - umask");
    std::println("  -p, --parents     no error if existing, make parent directories as needed");
    std::println("  -v, --verbose     print a message for each created directory");
    std::println("      --help        display this help and exit");
    std::println("      --version     output version information and exit");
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

std::expected<void, std::string> create_single_dir(const std::filesystem::path& dir,
                                                   std::optional<std::uint32_t> explicit_mode,
                                                   bool is_intermediate,
                                                   std::uint32_t umask_val) {
#if defined(_WIN32)
    (void)is_intermediate;
    (void)umask_val;
    std::error_code ec;
    const bool created = std::filesystem::create_directory(dir, ec);
    if (ec) {
        return std::unexpected(std::format("cannot create directory '{}': {}", dir.string(), ec.message()));
    }
    if (!created) {
        return std::unexpected(std::format("cannot create directory '{}': File exists", dir.string()));
    }
    if (explicit_mode) {
        if (auto perm = coreutils::platform::set_permissions(dir, *explicit_mode); !perm) {
            return std::unexpected(perm.error());
        }
    }
    return {};
#else
    const mode_t initial_mode = is_intermediate
        ? static_cast<mode_t>((0777U & ~umask_val) | 0300U)
        : static_cast<mode_t>(0777U);
    if (::mkdir(dir.c_str(), initial_mode) != 0) {
        return std::unexpected(std::format("cannot create directory '{}': {}", dir.string(), coreutils::io::errno_message(errno)));
    }
    if (explicit_mode) {
        if (auto perm = coreutils::platform::set_permissions(dir, *explicit_mode); !perm) {
            return std::unexpected(perm.error());
        }
    } else if (is_intermediate) {
        // Ensure owner write/exec if umask stripped them so children can be created.
        const std::uint32_t desired = (0777U & ~umask_val) | 0300U;
        if ((0777U & ~umask_val) != desired) {
            (void)coreutils::platform::set_permissions(dir, desired);
        }
    }
    return {};
#endif
}

bool make_dir_with_parents(std::string_view prog, std::string_view raw_arg, const Config& cfg) {
    if (raw_arg.empty()) {
        coreutils::error_msg(prog, "cannot create directory '': No such file or directory");
        return false;
    }

    const std::string cleaned = strip_trailing_slashes(raw_arg);
    const std::filesystem::path target(cleaned);

    // Collect progressive prefixes for each path component.
    std::vector<std::filesystem::path> prefixes;
    std::filesystem::path current;
    for (const auto& part : target) {
        if (part.empty()) continue;
        current /= part;
        if (part == ".") continue;
        if (part == target.root_name() || part == target.root_directory()) continue;
        prefixes.push_back(current);
    }

    if (prefixes.empty()) {
        // Path was "." or "/" or root; verify it exists as a directory.
        auto st = coreutils::platform::stat_file(target, true);
        if (!st || !st->is_dir()) {
            coreutils::error_msg(prog, "cannot create directory '{}': File exists", raw_arg);
            return false;
        }
        return true;
    }

    // Track intermediate dirs whose permissions were widened by 0300 so we can restore them.
    std::vector<std::filesystem::path> widened_intermediates;
    const std::uint32_t default_dir_mode = 0777U & ~cfg.umask_val;
    const bool need_widen = (default_dir_mode & 0300U) != 0300U;

    bool ok = true;
    for (std::size_t i = 0; i < prefixes.size(); ++i) {
        const bool is_last = (i + 1 == prefixes.size());
        const auto& p = prefixes[i];

        std::error_code ec;
        const auto status = std::filesystem::status(p, ec);
        if (!ec && std::filesystem::exists(status)) {
            if (!std::filesystem::is_directory(status)) {
                coreutils::error_msg(prog, "cannot create directory '{}': File exists", p.string());
                ok = false;
                break;
            }
            continue;
        }

        const auto mode_to_apply = is_last ? cfg.mode : std::nullopt;
        if (auto res = create_single_dir(p, mode_to_apply, !is_last, cfg.umask_val); !res) {
            // Re-check in case of concurrent creation under -p.
            std::error_code rec;
            if (std::filesystem::is_directory(p, rec)) {
                continue;
            }
            coreutils::error_msg(prog, "{}", res.error());
            ok = false;
            break;
        }

        if (!is_last && need_widen) {
            widened_intermediates.push_back(p);
        }
        if (cfg.verbose) {
            std::println("{}: created directory '{}'", prog, p.string());
        }
    }

    // Restore original umask-derived mode on widened intermediate directories from deepest to shallowest.
    for (auto it = widened_intermediates.rbegin(); it != widened_intermediates.rend(); ++it) {
        (void)coreutils::platform::set_permissions(*it, default_dir_mode);
    }

    return ok;
}

bool make_dir_direct(std::string_view prog, std::string_view raw_arg, const Config& cfg) {
    if (raw_arg.empty()) {
        coreutils::error_msg(prog, "cannot create directory '': No such file or directory");
        return false;
    }

    const std::string cleaned = strip_trailing_slashes(raw_arg);
    const std::filesystem::path target(cleaned);

    if (auto res = create_single_dir(target, cfg.mode, false, cfg.umask_val); !res) {
        coreutils::error_msg(prog, "{}", res.error());
        return false;
    }
    if (cfg.verbose) {
        std::println("{}: created directory '{}'", prog, raw_arg);
    }
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "mkdir");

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
        coreutils::print_version("mkdir");
        return coreutils::exit_code::kSuccess;
    }

    Config cfg{};
    cfg.parents = parsed->has('p');
    cfg.verbose = parsed->has('v');
    cfg.umask_val = coreutils::platform::get_umask();

    if (auto mode_str = parsed->last_value('m')) {
        // POSIX/GNU mkdir evaluates symbolic modes starting from a=rwx (0777).
        auto resolved = coreutils::parse::apply_chmod_mode(*mode_str, 0777U, true, cfg.umask_val);
        if (!resolved) {
            coreutils::error_msg(prog, "{}", resolved.error());
            return coreutils::exit_code::kFailure;
        }
        cfg.mode = *resolved;
    }

    if (parsed->operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    int status = coreutils::exit_code::kSuccess;
    for (const auto& dir : parsed->operands) {
        const bool ok = cfg.parents
            ? make_dir_with_parents(prog, dir, cfg)
            : make_dir_direct(prog, dir, cfg);
        if (!ok) {
            status = coreutils::exit_code::kFailure;
        }
    }

    return status;
}
