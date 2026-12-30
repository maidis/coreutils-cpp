// chgrp — change group ownership of files.
//
// Key C++26 & design concepts:
//   - std::expected / std::optional for group resolution and error propagation
//   - Cycle-safe recursive traversal (-R with -H, -L, -P) using (dev, ino) tracking
//   - Full GNU --reference=RFILE, --preserve-root, -h/--no-dereference, -v/-c/-f
//
// Algorithm:
//   1. Parse options and resolve target GID from GROUP name/numeric ID or --reference.
//   2. Traverse each file operand (recursively if -R), honoring -H/-L/-P and -h/--dereference.
//   3. Invoke coreutils::platform::change_owner(path, std::nullopt, gid, follow) and emit
//      GNU-compliant verbose/changes diagnostics.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <limits>
#include <optional>
#include <print>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

enum OptId : int {
    kOptHelp = 1000,
    kOptVersion,
    kOptDereference,
    kOptPreserveRoot,
    kOptNoPreserveRoot,
    kOptReference,
};

enum class SymlinkTraversal {
    Physical,
    CmdLine,
    Logical,
};

struct ChgrpOptions {
    bool changes = false;
    bool quiet = false;
    bool verbose = false;
    bool recursive = false;
    bool preserve_root = false;
    std::optional<bool> explicit_deref;
    SymlinkTraversal traversal = SymlinkTraversal::Physical;
    std::optional<std::string> reference_file;
};

struct RootId {
    std::uint64_t dev = 0;
    std::uint64_t ino = 0;
    bool valid = false;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... GROUP FILE...", prog);
    std::println("  or:  {} [OPTION]... --reference=RFILE FILE...", prog);
    std::println("Change the group of each FILE to GROUP.");
    std::println("With --reference, change the group of each FILE to that of RFILE.");
    std::println("");
    std::println("  -c, --changes          like verbose but report only when a change is made");
    std::println("  -f, --silent, --quiet  suppress most error messages");
    std::println("  -v, --verbose          output a diagnostic for every file processed");
    std::println("      --dereference      affect the referent of each symbolic link (default),");
    std::println("                         rather than the symbolic link itself");
    std::println("  -h, --no-dereference   affect symbolic links instead of any referenced file");
    std::println("      --no-preserve-root do not treat '/' specially (the default)");
    std::println("      --preserve-root    fail to operate recursively on '/'");
    std::println("      --reference=RFILE  use RFILE's group rather than specifying a GROUP value");
    std::println("  -R, --recursive        operate on files and directories recursively");
    std::println("");
    std::println("The following options modify how a hierarchy is traversed when -R is also specified:");
    std::println("  -H                     if a command line argument is a symbolic link to a directory, traverse it");
    std::println("  -L                     traverse every symbolic link to a directory encountered");
    std::println("  -P                     do not traverse any symbolic links (default)");
    std::println("      --help             display this help and exit");
    std::println("      --version          output version information and exit");
}

std::expected<std::optional<std::uint32_t>, std::string> resolve_group(std::string_view spec) {
    if (spec.empty()) {
        return std::optional<std::uint32_t>{std::nullopt};
    }
    if (auto g = coreutils::platform::lookup_group_by_name(spec)) {
        return std::optional<std::uint32_t>{g->gid};
    }
    if (auto num = coreutils::parse::parse_uint64(spec); num && *num <= std::numeric_limits<std::uint32_t>::max()) {
        return std::optional<std::uint32_t>{static_cast<std::uint32_t>(*num)};
    }
    return std::unexpected(std::format("invalid group: '{}'", spec));
}

std::string group_display(std::uint32_t gid) {
    if (auto g = coreutils::platform::lookup_group_by_gid(gid)) {
        return g->name;
    }
    return std::to_string(gid);
}

bool should_follow_for_chgrp(const ChgrpOptions& opts, bool is_cli_arg) noexcept {
    if (opts.explicit_deref) {
        return *opts.explicit_deref;
    }
    if (!opts.recursive) {
        return true;
    }
    switch (opts.traversal) {
        case SymlinkTraversal::Logical:  return true;
        case SymlinkTraversal::CmdLine:  return is_cli_arg;
        case SymlinkTraversal::Physical: return false;
    }
    return false;
}

bool should_traverse_dir_symlink(const ChgrpOptions& opts, bool is_cli_arg) noexcept {
    switch (opts.traversal) {
        case SymlinkTraversal::Logical:  return true;
        case SymlinkTraversal::CmdLine:  return is_cli_arg;
        case SymlinkTraversal::Physical: return false;
    }
    return false;
}

bool process_path(const std::filesystem::path& path,
                  const ChgrpOptions& opts,
                  std::optional<std::uint32_t> target_gid,
                  const RootId& root,
                  std::set<std::pair<std::uint64_t, std::uint64_t>>& active_dirs,
                  std::string_view prog,
                  bool is_cli_arg) {
    const bool follow_chgrp = should_follow_for_chgrp(opts, is_cli_arg);
    const bool follow_dir = should_traverse_dir_symlink(opts, is_cli_arg);

    auto st = coreutils::platform::stat_file(path, follow_chgrp);
    if (!st) {
        if (!opts.quiet) {
            std::string_view reason = st.error();
            if (const auto pos = reason.find(": "); pos != std::string_view::npos) reason.remove_prefix(pos + 2);
            coreutils::error_msg(prog, "cannot access '{}': {}", path.string(), reason);
        }
        return false;
    }

    if (opts.recursive && opts.preserve_root && root.valid &&
        st->dev == root.dev && st->ino == root.ino) {
        coreutils::error_msg(prog, "it is dangerous to operate recursively on '/'");
        coreutils::error_msg(prog, "use --no-preserve-root to override this failsafe");
        return false;
    }

    bool ok = true;
    const std::uint32_t desired_gid = target_gid.value_or(st->gid);
    const bool will_change = (desired_gid != st->gid);

    if (target_gid) {
        auto res = coreutils::platform::change_owner(path, std::nullopt, target_gid, follow_chgrp);
        if (!res) {
            if (!opts.quiet) {
                coreutils::error_msg(prog, "{}", res.error());
            }
            ok = false;
        } else if (will_change && (opts.verbose || opts.changes)) {
            std::println("changed group of '{}' from {} to {}",
                         path.string(), group_display(st->gid), group_display(desired_gid));
        } else if (!will_change && opts.verbose) {
            std::println("group of '{}' retained as {}",
                         path.string(), group_display(st->gid));
        }
    } else if (opts.verbose) {
        std::println("group of '{}' retained as {}",
                     path.string(), group_display(st->gid));
    }

    if (opts.recursive) {
        auto dir_st = (follow_dir == follow_chgrp) ? st : coreutils::platform::stat_file(path, follow_dir);
        if (dir_st && dir_st->is_dir()) {
            const std::pair<std::uint64_t, std::uint64_t> key{dir_st->dev, dir_st->ino};
            if (!active_dirs.contains(key)) {
                active_dirs.insert(key);
                std::error_code ec;
                std::filesystem::directory_iterator it(path, std::filesystem::directory_options::skip_permission_denied, ec);
                if (ec) {
                    if (!opts.quiet) {
                        coreutils::error_msg(prog, "cannot read directory '{}': {}", path.string(), ec.message());
                    }
                    ok = false;
                } else {
                    for (const auto& entry : it) {
                        if (!process_path(entry.path(), opts, target_gid, root, active_dirs, prog, false)) {
                            ok = false;
                        }
                    }
                }
                active_dirs.erase(key);
            }
        }
    }

    return ok;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "chgrp");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;
    static constexpr OptionSpec kSpecs[] = {
        {'c', "changes",          ArgRequirement::None,     'c'},
        {'f', "silent",           ArgRequirement::None,     'f'},
        {'\0', "quiet",           ArgRequirement::None,     'f'},
        {'v', "verbose",          ArgRequirement::None,     'v'},
        {'\0', "dereference",     ArgRequirement::None,     kOptDereference},
        {'h', "no-dereference",   ArgRequirement::None,     'h'},
        {'\0', "preserve-root",   ArgRequirement::None,     kOptPreserveRoot},
        {'\0', "no-preserve-root",ArgRequirement::None,     kOptNoPreserveRoot},
        {'\0', "reference",       ArgRequirement::Required, kOptReference},
        {'R', "recursive",        ArgRequirement::None,     'R'},
        {'H', "",                 ArgRequirement::None,     'H'},
        {'L', "",                 ArgRequirement::None,     'L'},
        {'P', "",                 ArgRequirement::None,     'P'},
        {'\0', "help",            ArgRequirement::None,     kOptHelp},
        {'\0', "version",         ArgRequirement::None,     kOptVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, kSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    ChgrpOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kOptHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kOptVersion:
                coreutils::print_version("chgrp");
                return coreutils::exit_code::kSuccess;
            case 'c': opts.changes = true; break;
            case 'f': opts.quiet = true; break;
            case 'v': opts.verbose = true; break;
            case kOptDereference: opts.explicit_deref = true; break;
            case 'h': opts.explicit_deref = false; break;
            case kOptPreserveRoot: opts.preserve_root = true; break;
            case kOptNoPreserveRoot: opts.preserve_root = false; break;
            case kOptReference: opts.reference_file = *opt.value; break;
            case 'R': opts.recursive = true; break;
            case 'H': opts.traversal = SymlinkTraversal::CmdLine; break;
            case 'L': opts.traversal = SymlinkTraversal::Logical; break;
            case 'P': opts.traversal = SymlinkTraversal::Physical; break;
            default: break;
        }
    }

    std::optional<std::uint32_t> target_gid;
    std::size_t first_file_idx = 0;

    if (opts.reference_file) {
        auto rst = coreutils::platform::stat_file(std::filesystem::path(*opts.reference_file), true);
        if (!rst) {
            coreutils::error_msg(prog, "failed to get attributes of '{}': {}", *opts.reference_file, rst.error());
            return coreutils::exit_code::kFailure;
        }
        target_gid = rst->gid;
    } else {
        if (parsed->operands.empty()) {
            coreutils::error_msg(prog, "missing operand");
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        auto resolved = resolve_group(parsed->operands[0]);
        if (!resolved) {
            coreutils::error_msg(prog, "{}", resolved.error());
            return coreutils::exit_code::kFailure;
        }
        target_gid = *resolved;
        first_file_idx = 1;
    }

    if (first_file_idx >= parsed->operands.size()) {
        if (first_file_idx == 1) {
            coreutils::error_msg(prog, "missing operand after '{}'", parsed->operands[0]);
        } else {
            coreutils::error_msg(prog, "missing operand");
        }
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    RootId root{};
    if (opts.preserve_root) {
        if (auto r = coreutils::platform::stat_file(std::filesystem::path("/"), true)) {
            root = RootId{.dev = r->dev, .ino = r->ino, .valid = true};
        }
    }

    int exit_status = coreutils::exit_code::kSuccess;
    std::set<std::pair<std::uint64_t, std::uint64_t>> active_dirs;
    for (std::size_t i = first_file_idx; i < parsed->operands.size(); ++i) {
        if (!process_path(std::filesystem::path(parsed->operands[i]),
                          opts, target_gid, root, active_dirs, prog, true)) {
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
