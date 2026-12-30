// chmod — change file mode bits.
//
// Key C++26 & design concepts:
//   - Custom pre-aware CLI parsing so symbolic modes beginning with '-'
//     (e.g., `chmod -x file`, `chmod -w -r file`, `chmod -v -rw file`) are
//     recognized cleanly without clashing with short options (-c, -f, -v, -R).
//   - std::expected for clean per-file error reporting and GNU exit status.
//   - Full octal and symbolic mode computation via coreutils::parse::apply_chmod_mode.
//   - Safe recursive directory traversal with --preserve-root (dev/ino check).
//
// Algorithm:
//   1. Parse options and mode specification (or --reference=RFILE).
//   2. Validate the mode specification up front before touching any files.
//   3. For each target file (and recursively for directories under -R, skipping
//      symlinks encountered during traversal), compute the new permission bits,
//      apply them via coreutils::platform::set_permissions, and emit -v/-c
//      diagnostics as requested.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct ChmodOptions {
    bool changes = false;
    bool quiet = false;
    bool verbose = false;
    bool recursive = false;
    bool preserve_root = false;
    std::optional<std::string> reference_file;
    std::string mode_spec;
    std::vector<std::string> files;
};

struct RootId {
    std::uint64_t dev = 0;
    std::uint64_t ino = 0;
    bool valid = false;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... MODE[,MODE]... FILE...", prog);
    std::println("  or:  {} [OPTION]... OCTAL-MODE FILE...", prog);
    std::println("  or:  {} [OPTION]... --reference=RFILE FILE...", prog);
    std::println("Change the mode of each FILE to MODE.");
    std::println("With --reference, change the mode of each FILE to that of RFILE.");
    std::println("");
    std::println("  -c, --changes          like verbose but report only when a change is made");
    std::println("  -f, --silent, --quiet  suppress most error messages");
    std::println("  -v, --verbose          output a diagnostic for every file processed");
    std::println("      --no-preserve-root do not treat '/' specially (the default)");
    std::println("      --preserve-root    fail to operate recursively on '/'");
    std::println("      --reference=RFILE  use RFILE's mode instead of specifying MODE values");
    std::println("  -R, --recursive        change files and directories recursively");
    std::println("      --help             display this help and exit");
    std::println("      --version          output version information and exit");
    std::println("");
    std::println("Each MODE is of the form '[ugoa]*([-+=]([rwxXst]*|[ugo]))+|[-+=][0-7]+'.");
}

std::string format_rwx_only(std::uint32_t mode) {
    // Strip the leading file-type character to get the 9-char rwxrwxrwx string.
    std::string full = coreutils::platform::format_mode_string(mode & 07777U);
    return full.size() >= 10 ? full.substr(1) : full;
}

bool is_root_dir(const coreutils::platform::FileStat& st, const RootId& root) noexcept {
    return root.valid && st.dev == root.dev && st.ino == root.ino;
}

bool looks_like_dash_mode(std::string_view arg) {
    if (arg.size() < 2 || arg[0] != '-' || arg[1] == '-') return false;
    // Short options of chmod are only -c, -f, -v, -R — completely disjoint
    // from symbolic mode permission letters (r, w, x, X, s, t, u, g, o).
    return coreutils::parse::apply_chmod_mode(arg, 0644U, false, 0022U).has_value();
}

enum class ParseOutcome {
    Ok,
    Help,
    Version,
    Error,
};

std::pair<ParseOutcome, std::string> parse_chmod_args(int argc, char* argv[], ChmodOptions& opts) {
    bool end_of_options = false;
    std::vector<std::string> mode_parts;
    std::vector<std::string> positional;

    auto match_long = [](std::string_view name) -> std::string_view {
        static constexpr std::string_view kLongNames[] = {
            "changes", "silent", "quiet", "verbose", "recursive",
            "preserve-root", "no-preserve-root", "reference", "help", "version",
        };
        std::string_view match;
        int count = 0;
        for (auto candidate : kLongNames) {
            if (candidate == name) return candidate;
            if (candidate.starts_with(name)) {
                match = candidate;
                ++count;
            }
        }
        return count == 1 ? match : std::string_view{};
    };

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (end_of_options) {
            positional.emplace_back(arg);
            continue;
        }
        if (arg == "--") {
            end_of_options = true;
            continue;
        }
        if (arg.starts_with("--")) {
            const std::string_view body = arg.substr(2);
            const std::size_t eq = body.find('=');
            const std::string_view name = (eq == std::string_view::npos) ? body : body.substr(0, eq);
            const bool has_eq = (eq != std::string_view::npos);
            const std::string_view val = has_eq ? body.substr(eq + 1) : std::string_view{};

            const std::string_view resolved = match_long(name);
            if (resolved.empty()) {
                return {ParseOutcome::Error, std::format("unrecognized option '--{}'", name)};
            }
            if (resolved == "help") {
                if (has_eq) return {ParseOutcome::Error, "option '--help' doesn't allow an argument"};
                return {ParseOutcome::Help, {}};
            }
            if (resolved == "version") {
                if (has_eq) return {ParseOutcome::Error, "option '--version' doesn't allow an argument"};
                return {ParseOutcome::Version, {}};
            }
            if (resolved == "reference") {
                if (has_eq) {
                    opts.reference_file = std::string(val);
                } else if (i + 1 < argc) {
                    opts.reference_file = argv[++i];
                } else {
                    return {ParseOutcome::Error, "option '--reference' requires an argument"};
                }
                continue;
            }
            if (has_eq) {
                return {ParseOutcome::Error, std::format("option '--{}' doesn't allow an argument", resolved)};
            }
            if (resolved == "changes") opts.changes = true;
            else if (resolved == "silent" || resolved == "quiet") opts.quiet = true;
            else if (resolved == "verbose") opts.verbose = true;
            else if (resolved == "recursive") opts.recursive = true;
            else if (resolved == "preserve-root") opts.preserve_root = true;
            else if (resolved == "no-preserve-root") opts.preserve_root = false;
            continue;
        }

        if (arg.size() >= 2 && arg[0] == '-') {
            // Check if this is a symbolic mode starting with '-' (e.g. -x, -w, -rw, -rwx, -t, -s).
            if (looks_like_dash_mode(arg)) {
                mode_parts.emplace_back(arg);
                continue;
            }
            // Otherwise parse as short option cluster (-c, -f, -v, -R).
            for (std::size_t j = 1; j < arg.size(); ++j) {
                switch (arg[j]) {
                    case 'c': opts.changes = true; break;
                    case 'f': opts.quiet = true; break;
                    case 'v': opts.verbose = true; break;
                    case 'R': opts.recursive = true; break;
                    default:
                        return {ParseOutcome::Error, std::format("invalid option -- '{}'", arg[j])};
                }
            }
            continue;
        }

        positional.emplace_back(arg);
    }

    if (opts.reference_file) {
        if (!mode_parts.empty()) {
            return {ParseOutcome::Error, "cannot specify both --reference and a mode"};
        }
        opts.files = std::move(positional);
    } else if (!mode_parts.empty()) {
        for (std::size_t k = 0; k < mode_parts.size(); ++k) {
            if (k > 0) opts.mode_spec.push_back(',');
            opts.mode_spec += mode_parts[k];
        }
        opts.files = std::move(positional);
    } else {
        if (positional.empty()) {
            return {ParseOutcome::Error, "missing operand"};
        }
        opts.mode_spec = std::move(positional[0]);
        opts.files.assign(positional.begin() + 1, positional.end());
    }

    if (opts.files.empty()) {
        if (opts.reference_file) {
            return {ParseOutcome::Error, "missing operand"};
        }
        return {ParseOutcome::Error, std::format("missing operand after '{}'", opts.mode_spec)};
    }

    return {ParseOutcome::Ok, {}};
}

bool process_entry(const std::filesystem::path& path,
                   const ChmodOptions& opts,
                   std::optional<std::uint32_t> ref_mode,
                   std::uint32_t umask_val,
                   const RootId& root,
                   std::string_view prog,
                   bool is_command_line_arg) {
    // When recursing into subdirectories, check lstat first so symlinks are skipped.
    auto lst = coreutils::platform::stat_file(path, false);
    if (!lst) {
        if (!opts.quiet) {
            coreutils::error_msg(prog, "cannot access '{}': {}", path.string(), lst.error());
        }
        return false;
    }

    if (lst->is_lnk()) {
        if (!is_command_line_arg) {
            // GNU chmod -R ignores symlinks encountered during recursion.
            if (opts.verbose) {
                std::println("neither symbolic link '{}' nor referent has been changed", path.string());
            }
            return true;
        }
        // On the command line, chmod dereferences symlinks (but does not fail on dangling? No, it fails).
        auto target_st = coreutils::platform::stat_file(path, true);
        if (!target_st) {
            if (!opts.quiet) {
                coreutils::error_msg(prog, "cannot operate on dangling symlink '{}'", path.string());
            }
            return false;
        }
        lst = *target_st;
    }

    if (opts.recursive && opts.preserve_root && is_root_dir(*lst, root)) {
        coreutils::error_msg(prog, "it is dangerous to operate recursively on '/'");
        coreutils::error_msg(prog, "use --no-preserve-root to override this failsafe");
        return false;
    }

    const std::uint32_t old_mode = lst->mode & 07777U;
    std::uint32_t new_mode = old_mode;
    if (ref_mode) {
        new_mode = *ref_mode;
    } else {
        auto computed = coreutils::parse::apply_chmod_mode(opts.mode_spec, old_mode, lst->is_dir(), umask_val);
        if (!computed) {
            if (!opts.quiet) coreutils::error_msg(prog, "{}", computed.error());
            return false;
        }
        new_mode = *computed;
    }

    bool ok = true;
    auto res = coreutils::platform::set_permissions(path, new_mode, true);
    if (!res) {
        if (!opts.quiet) {
            coreutils::error_msg(prog, "{}", res.error());
        }
        ok = false;
    } else {
        const bool changed = (new_mode != old_mode);
        if (changed && (opts.verbose || opts.changes)) {
            std::println("mode of '{}' changed from {:04o} ({}) to {:04o} ({})",
                         path.string(), old_mode, format_rwx_only(old_mode),
                         new_mode, format_rwx_only(new_mode));
        } else if (!changed && opts.verbose) {
            std::println("mode of '{}' retained as {:04o} ({})",
                         path.string(), old_mode, format_rwx_only(old_mode));
        }
    }

    if (opts.recursive && lst->is_dir()) {
        std::error_code ec;
        std::filesystem::directory_iterator it(path, std::filesystem::directory_options::skip_permission_denied, ec);
        if (ec) {
            if (!opts.quiet) {
                coreutils::error_msg(prog, "cannot read directory '{}': {}", path.string(), ec.message());
            }
            return false;
        }
        for (const auto& entry : it) {
            if (!process_entry(entry.path(), opts, ref_mode, umask_val, root, prog, false)) {
                ok = false;
            }
        }
    }

    return ok;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "chmod");

    ChmodOptions opts{};
    auto [outcome, err_msg] = parse_chmod_args(argc, argv, opts);
    if (outcome == ParseOutcome::Help) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (outcome == ParseOutcome::Version) {
        coreutils::print_version("chmod");
        return coreutils::exit_code::kSuccess;
    }
    if (outcome == ParseOutcome::Error) {
        coreutils::error_msg(prog, "{}", err_msg);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const std::uint32_t umask_val = coreutils::platform::get_umask();
    std::optional<std::uint32_t> ref_mode;

    if (opts.reference_file) {
        auto rst = coreutils::platform::stat_file(std::filesystem::path(*opts.reference_file), true);
        if (!rst) {
            coreutils::error_msg(prog, "failed to get attributes of '{}': {}", *opts.reference_file, rst.error());
            return coreutils::exit_code::kFailure;
        }
        ref_mode = rst->mode & 07777U;
    } else {
        // Validate mode syntax before modifying any files.
        auto check = coreutils::parse::apply_chmod_mode(opts.mode_spec, 0644U, false, umask_val);
        if (!check) {
            coreutils::error_msg(prog, "{}", check.error());
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
    }

    RootId root{};
    if (opts.preserve_root) {
        if (auto r = coreutils::platform::stat_file(std::filesystem::path("/"), true)) {
            root = RootId{.dev = r->dev, .ino = r->ino, .valid = true};
        }
    }

    int exit_status = coreutils::exit_code::kSuccess;
    for (const auto& f : opts.files) {
        if (!process_entry(std::filesystem::path(f), opts, ref_mode, umask_val, root, prog, true)) {
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
