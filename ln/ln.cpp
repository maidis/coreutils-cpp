// ln - make links between files
//
// Modern C++26 concepts used:
//   - std::expected / std::optional for structured backup & link creation flows
//   - std::filesystem::weakly_canonical & std::filesystem::relative for -r/--relative
//   - Declarative constexpr OptionSpec table with GNU last-one-wins flag semantics
//
// Algorithm design:
//   Supports all four GNU operand forms (TARGET, TARGET LINK_NAME, TARGET... DIR,
//   and -t DIR TARGET...), hard and symbolic links, -n/--no-dereference on existing
//   directory symlinks, -r/--relative symlink path computation, interactive (-i)
//   and forced (-f) replacement, and simple/numbered destination backups (-b/--backup).

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <iostream>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#  include <unistd.h>
#endif

namespace {

using coreutils::args::ArgRequirement;
using coreutils::args::OptionSpec;

enum OptId : int {
    kOptHelp = 256,
    kOptVersion,
    kOptBackup,
};

constexpr std::array<OptionSpec, 15> kOptions{{
    {'b', {}, ArgRequirement::None, 'b'},
    {'\0', "backup", ArgRequirement::Optional, kOptBackup},
    {'f', "force", ArgRequirement::None, 'f'},
    {'i', "interactive", ArgRequirement::None, 'i'},
    {'L', "logical", ArgRequirement::None, 'L'},
    {'n', "no-dereference", ArgRequirement::None, 'n'},
    {'P', "physical", ArgRequirement::None, 'P'},
    {'r', "relative", ArgRequirement::None, 'r'},
    {'s', "symbolic", ArgRequirement::None, 's'},
    {'S', "suffix", ArgRequirement::Required, 'S'},
    {'t', "target-directory", ArgRequirement::Required, 't'},
    {'T', "no-target-directory", ArgRequirement::None, 'T'},
    {'v', "verbose", ArgRequirement::None, 'v'},
    {'\0', "help", ArgRequirement::None, kOptHelp},
    {'\0', "version", ArgRequirement::None, kOptVersion},
}};

enum class BackupMode {
    None,
    Simple,
    Numbered,
    Existing,
};

struct Config {
    bool symbolic = false;
    bool force = false;
    bool interactive = false;
    bool no_deref = false;
    bool relative = false;
    bool verbose = false;
    bool logical = false;
    bool no_target_dir = false;
    std::optional<std::string> target_dir;
    BackupMode backup = BackupMode::None;
    std::string backup_suffix = "~";
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [-T] TARGET LINK_NAME", prog);
    std::println("  or:  {} [OPTION]... TARGET", prog);
    std::println("  or:  {} [OPTION]... TARGET... DIRECTORY", prog);
    std::println("  or:  {} [OPTION]... -t DIRECTORY TARGET...", prog);
    std::println("In the 1st form, create a link to TARGET with the name LINK_NAME.");
    std::println("In the 2nd form, create a link to TARGET in the current directory.");
    std::println("In the 3rd and 4th forms, create links to each TARGET in DIRECTORY.");
    std::println("Create hard links by default, symbolic links with --symbolic.");
    std::println("");
    std::println("      --backup[=CONTROL]      make a backup of each existing destination file");
    std::println("  -b                          like --backup but does not accept an argument");
    std::println("  -f, --force                 remove existing destination files");
    std::println("  -i, --interactive           prompt whether to remove destinations");
    std::println("  -L, --logical               dereference TARGETs that are symbolic links");
    std::println("  -n, --no-dereference        treat LINK_NAME as a normal file if it is a");
    std::println("                                symbolic link to a directory");
    std::println("  -P, --physical              make hard links directly to symbolic links");
    std::println("  -r, --relative              with -s, create links relative to link location");
    std::println("  -s, --symbolic              make symbolic links instead of hard links");
    std::println("  -S, --suffix=SUFFIX         override the usual backup suffix");
    std::println("  -t, --target-directory=DIRECTORY  specify the DIRECTORY in which to create the links");
    std::println("  -T, --no-target-directory   treat LINK_NAME as a normal file always");
    std::println("  -v, --verbose               print name of each linked file");
    std::println("      --help                  display this help and exit");
    std::println("      --version               output version information and exit");
}

std::optional<BackupMode> parse_backup_control(std::string_view val) {
    if (val.empty() || val == "existing" || val == "nil") return BackupMode::Existing;
    if (val == "none" || val == "off") return BackupMode::None;
    if (val == "numbered" || val == "t") return BackupMode::Numbered;
    if (val == "simple" || val == "never") return BackupMode::Simple;
    return std::nullopt;
}

bool prompt_yes(std::string_view prompt) {
    std::print(stderr, "{}", prompt);
    std::fflush(stderr);
    std::string line;
    if (!std::getline(std::cin, line)) return false;
    return !line.empty() && (line[0] == 'y' || line[0] == 'Y');
}

bool path_exists_lstat(const std::filesystem::path& p) noexcept {
    std::error_code ec;
    const auto st = std::filesystem::symlink_status(p, ec);
    return !ec && std::filesystem::status_known(st) && st.type() != std::filesystem::file_type::not_found;
}

bool is_target_directory(const std::filesystem::path& p, bool no_deref) noexcept {
    std::error_code ec;
    const auto st = no_deref ? std::filesystem::symlink_status(p, ec) : std::filesystem::status(p, ec);
    return !ec && std::filesystem::is_directory(st);
}

std::filesystem::path compute_backup_path(const std::filesystem::path& dest,
                                          BackupMode mode,
                                          std::string_view suffix) {
    const std::string base = dest.string();
    auto find_next_numbered = [&]() -> std::filesystem::path {
        for (std::uint64_t n = 1;; ++n) {
            std::filesystem::path candidate(std::format("{}.~{}~", base, n));
            if (!path_exists_lstat(candidate)) return candidate;
        }
    };

    if (mode == BackupMode::Numbered) {
        return find_next_numbered();
    }
    if (mode == BackupMode::Existing) {
        std::filesystem::path first_numbered(std::format("{}.~1~", base));
        if (path_exists_lstat(first_numbered)) {
            return find_next_numbered();
        }
    }
    return std::filesystem::path(base + std::string(suffix));
}

std::string basename_of(std::string_view raw) {
    std::size_t end = raw.size();
    while (end > 1 && (raw[end - 1] == '/' || raw[end - 1] == '\\')) {
        --end;
    }
    const std::filesystem::path p(raw.substr(0, end));
    auto name = p.filename().string();
    if (name.empty()) return std::string(raw.substr(0, end));
    return name;
}

bool same_file_entry(const std::filesystem::path& a, const std::filesystem::path& b, bool follow_a) {
    auto sa = coreutils::platform::stat_file(a, follow_a);
    auto sb = coreutils::platform::stat_file(b, false);
    if (!sa || !sb) return false;
#if defined(_WIN32)
    std::error_code ec;
    return std::filesystem::equivalent(a, b, ec) && !ec;
#else
    return sa->dev == sb->dev && sa->ino == sb->ino;
#endif
}

std::expected<void, std::string> make_hard_link(const std::filesystem::path& target,
                                                const std::filesystem::path& link_path,
                                                bool logical) {
#if !defined(_WIN32)
    if (logical) {
        // Dereference symlink target when -L is requested.
        std::error_code ec;
        auto resolved = std::filesystem::canonical(target, ec);
        if (!ec) {
            return coreutils::platform::create_hard_link(resolved, link_path);
        }
    }
#else
    (void)logical;
#endif
    return coreutils::platform::create_hard_link(target, link_path);
}

bool create_one_link(std::string_view prog,
                     const std::filesystem::path& raw_target,
                     const std::filesystem::path& link_path,
                     const Config& cfg) {
    std::filesystem::path effective_target = raw_target;

    if (cfg.symbolic && cfg.relative) {
        std::error_code ec;
        std::filesystem::path link_dir = link_path.parent_path();
        if (link_dir.empty()) link_dir = ".";
        const auto abs_link_dir = std::filesystem::weakly_canonical(std::filesystem::absolute(link_dir, ec), ec);
        const auto abs_target = std::filesystem::weakly_canonical(std::filesystem::absolute(raw_target, ec), ec);
        if (!ec) {
            const auto rel = std::filesystem::relative(abs_target, abs_link_dir, ec);
            if (!ec && !rel.empty()) {
                effective_target = rel;
            }
        }
    }

    const bool dest_exists = path_exists_lstat(link_path);
    std::optional<std::filesystem::path> backup_path;

    if (dest_exists) {
        // Refuse linking a file onto itself (for hard links).
        if (!cfg.symbolic && same_file_entry(raw_target, link_path, cfg.logical)) {
            coreutils::error_msg(prog, "'{}' and '{}' are the same file", raw_target.string(), link_path.string());
            return false;
        }

        // Check if destination is an existing real directory (cannot be unlinked).
        std::error_code ec;
        const auto dst_st = std::filesystem::symlink_status(link_path, ec);
        if (!ec && std::filesystem::is_directory(dst_st) && !std::filesystem::is_symlink(dst_st)) {
            coreutils::error_msg(prog, "'{}': cannot overwrite directory", link_path.string());
            return false;
        }

        if (cfg.interactive) {
            if (!prompt_yes(std::format("{}: replace '{}'? ", prog, link_path.string()))) {
                return true;
            }
        } else if (!cfg.force && cfg.backup == BackupMode::None) {
            coreutils::error_msg(prog, "failed to create {} link '{}': File exists",
                                 cfg.symbolic ? "symbolic" : "hard", link_path.string());
            return false;
        }

        if (cfg.backup != BackupMode::None) {
            backup_path = compute_backup_path(link_path, cfg.backup, cfg.backup_suffix);
            std::filesystem::rename(link_path, *backup_path, ec);
            if (ec) {
                coreutils::error_msg(prog, "cannot backup '{}': {}", link_path.string(), ec.message());
                return false;
            }
        } else {
#if defined(_WIN32)
            std::filesystem::remove(link_path, ec);
            if (ec) {
                coreutils::error_msg(prog, "cannot remove '{}': {}", link_path.string(), ec.message());
                return false;
            }
#else
            if (::unlink(link_path.c_str()) != 0) {
                coreutils::error_msg(prog, "cannot remove '{}': {}", link_path.string(),
                                     coreutils::io::errno_message(errno));
                return false;
            }
#endif
        }
    }

    auto res = cfg.symbolic
        ? coreutils::platform::create_sym_link(effective_target, link_path)
        : make_hard_link(effective_target, link_path, cfg.logical);

    if (!res) {
        // Attempt to restore backup if link creation failed.
        if (backup_path) {
            std::error_code rec;
            std::filesystem::rename(*backup_path, link_path, rec);
        }
        coreutils::error_msg(prog, "{}", res.error());
        return false;
    }

    if (cfg.verbose) {
        const std::string_view arrow = cfg.symbolic ? "->" : "=>";
        if (backup_path) {
            std::println("'{}' {} '{}' (backup: '{}')",
                         link_path.string(), arrow, effective_target.string(), backup_path->string());
        } else {
            std::println("'{}' {} '{}'", link_path.string(), arrow, effective_target.string());
        }
    }
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "ln");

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
        coreutils::print_version("ln");
        return coreutils::exit_code::kSuccess;
    }

    Config cfg{};
    if (auto env_suffix = coreutils::platform::get_env_var("SIMPLE_BACKUP_SUFFIX");
        env_suffix && !env_suffix->empty()) {
        cfg.backup_suffix = *env_suffix;
    }

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 's': cfg.symbolic = true; break;
            case 'f': cfg.force = true; cfg.interactive = false; break;
            case 'i': cfg.interactive = true; cfg.force = false; break;
            case 'n': cfg.no_deref = true; break;
            case 'r': cfg.relative = true; break;
            case 'v': cfg.verbose = true; break;
            case 'L': cfg.logical = true; break;
            case 'P': cfg.logical = false; break;
            case 't': cfg.target_dir = opt.value; break;
            case 'T': cfg.no_target_dir = true; break;
            case 'S':
                if (opt.value) cfg.backup_suffix = *opt.value;
                break;
            case 'b': {
                auto ctrl = coreutils::platform::get_env_var("VERSION_CONTROL");
                cfg.backup = parse_backup_control(ctrl.value_or("")).value_or(BackupMode::Existing);
                break;
            }
            case kOptBackup: {
                const std::string_view val = opt.value ? std::string_view(*opt.value) : std::string_view{};
                auto mode = parse_backup_control(val);
                if (!mode) {
                    coreutils::error_msg(prog, "invalid argument '{}' for 'backup type'", val);
                    coreutils::print_try_help(prog);
                    return coreutils::exit_code::kFailure;
                }
                cfg.backup = *mode;
                break;
            }
            default: break;
        }
    }

    if (cfg.relative && !cfg.symbolic) {
        coreutils::error_msg(prog, "cannot do --relative without --symbolic");
        return coreutils::exit_code::kFailure;
    }

    if (cfg.target_dir && cfg.no_target_dir) {
        coreutils::error_msg(prog, "cannot combine --target-directory (-t) and --no-target-directory (-T)");
        return coreutils::exit_code::kFailure;
    }

    const auto& ops = parsed->operands;
    if (ops.empty()) {
        coreutils::error_msg(prog, "missing file operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    int status = coreutils::exit_code::kSuccess;

    if (cfg.target_dir) {
        const std::filesystem::path dir(*cfg.target_dir);
        if (!is_target_directory(dir, false)) {
            coreutils::error_msg(prog, "target '{}': Not a directory", *cfg.target_dir);
            return coreutils::exit_code::kFailure;
        }
        for (const auto& target : ops) {
            const std::filesystem::path link_path = dir / basename_of(target);
            if (!create_one_link(prog, std::filesystem::path(target), link_path, cfg)) {
                status = coreutils::exit_code::kFailure;
            }
        }
        return status;
    }

    if (cfg.no_target_dir) {
        if (ops.size() < 2) {
            coreutils::error_msg(prog, "missing destination file operand after '{}'", ops[0]);
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        if (ops.size() > 2) {
            coreutils::error_msg(prog, "extra operand '{}'", ops[2]);
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        return create_one_link(prog, std::filesystem::path(ops[0]), std::filesystem::path(ops[1]), cfg)
            ? coreutils::exit_code::kSuccess
            : coreutils::exit_code::kFailure;
    }

    if (ops.size() == 1) {
        const std::filesystem::path link_path(basename_of(ops[0]));
        return create_one_link(prog, std::filesystem::path(ops[0]), link_path, cfg)
            ? coreutils::exit_code::kSuccess
            : coreutils::exit_code::kFailure;
    }

    if (ops.size() == 2) {
        const std::filesystem::path dst(ops[1]);
        if (is_target_directory(dst, cfg.no_deref)) {
            const std::filesystem::path link_path = dst / basename_of(ops[0]);
            return create_one_link(prog, std::filesystem::path(ops[0]), link_path, cfg)
                ? coreutils::exit_code::kSuccess
                : coreutils::exit_code::kFailure;
        }
        return create_one_link(prog, std::filesystem::path(ops[0]), dst, cfg)
            ? coreutils::exit_code::kSuccess
            : coreutils::exit_code::kFailure;
    }

    // 3+ operands: last operand must be a directory.
    const std::filesystem::path dir(ops.back());
    if (!is_target_directory(dir, cfg.no_deref)) {
        coreutils::error_msg(prog, "target '{}' is not a directory", ops.back());
        return coreutils::exit_code::kFailure;
    }
    for (std::size_t i = 0; i + 1 < ops.size(); ++i) {
        const std::filesystem::path link_path = dir / basename_of(ops[i]);
        if (!create_one_link(prog, std::filesystem::path(ops[i]), link_path, cfg)) {
            status = coreutils::exit_code::kFailure;
        }
    }
    return status;
}
