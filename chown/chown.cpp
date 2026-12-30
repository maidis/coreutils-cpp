// chown — change file owner and group.
//
// Key C++26 & design concepts:
//   - std::expected / std::optional for expressive owner/group spec resolution
//   - std::set<(dev, ino)> cycle tracking for safe -R -L symlink traversal
//   - Clean separation of traversal policy (-H, -L, -P) and dereference policy
//     (--dereference vs -h/--no-dereference)
//   - Full GNU --from=CURRENT_OWNER:CURRENT_GROUP and --reference=RFILE support
//
// Algorithm:
//   1. Parse options and resolve target UID/GID from OWNER[:GROUP] or --reference.
//   2. Optionally resolve --from filter UID/GID.
//   3. For each operand (and recursively under -R according to -H/-L/-P), inspect
//      current ownership, check --from and --preserve-root, invoke
//      coreutils::platform::change_owner, and emit -v/-c diagnostics.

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
    kOptFrom,
    kOptPreserveRoot,
    kOptNoPreserveRoot,
    kOptReference,
};

enum class SymlinkTraversal {
    Physical, // -P (default): never follow symlinks to dirs
    CmdLine,  // -H: follow symlink to dir only for CLI args
    Logical,  // -L: follow all symlinks to dirs
};

struct OwnerSpec {
    std::optional<std::uint32_t> uid;
    std::optional<std::uint32_t> gid;
};

struct ChownOptions {
    bool changes = false;
    bool quiet = false;
    bool verbose = false;
    bool recursive = false;
    bool preserve_root = false;
    std::optional<bool> explicit_deref; // nullopt if neither -h nor --dereference given
    SymlinkTraversal traversal = SymlinkTraversal::Physical;
    std::optional<std::string> from_spec;
    std::optional<std::string> reference_file;
};

struct RootId {
    std::uint64_t dev = 0;
    std::uint64_t ino = 0;
    bool valid = false;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [OWNER][:[GROUP]] FILE...", prog);
    std::println("  or:  {} [OPTION]... --reference=RFILE FILE...", prog);
    std::println("Change the owner and/or group of each FILE to OWNER and/or GROUP.");
    std::println("With --reference, change the owner and group of each FILE to those of RFILE.");
    std::println("");
    std::println("  -c, --changes          like verbose but report only when a change is made");
    std::println("  -f, --silent, --quiet  suppress most error messages");
    std::println("  -v, --verbose          output a diagnostic for every file processed");
    std::println("      --dereference      affect the referent of each symbolic link (default),");
    std::println("                         rather than the symbolic link itself");
    std::println("  -h, --no-dereference   affect symbolic links instead of any referenced file");
    std::println("      --from=CURRENT_OWNER:CURRENT_GROUP");
    std::println("                         change the owner and/or group of each file only if");
    std::println("                         its current owner and/or group match those specified");
    std::println("      --no-preserve-root do not treat '/' specially (the default)");
    std::println("      --preserve-root    fail to operate recursively on '/'");
    std::println("      --reference=RFILE  use RFILE's owner and group rather than specifying values");
    std::println("  -R, --recursive        operate on files and directories recursively");
    std::println("");
    std::println("The following options modify how a hierarchy is traversed when -R is also specified:");
    std::println("  -H                     if a command line argument is a symbolic link to a directory, traverse it");
    std::println("  -L                     traverse every symbolic link to a directory encountered");
    std::println("  -P                     do not traverse any symbolic links (default)");
    std::println("      --help             display this help and exit");
    std::println("      --version          output version information and exit");
}

std::expected<std::uint32_t, std::string> resolve_uid_token(std::string_view token,
                                                            std::optional<std::uint32_t>& login_gid) {
    if (auto u = coreutils::platform::lookup_user_by_name(token)) {
        login_gid = u->gid;
        return u->uid;
    }
    if (auto num = coreutils::parse::parse_uint64(token); num && *num <= std::numeric_limits<std::uint32_t>::max()) {
        const auto uid = static_cast<std::uint32_t>(*num);
        if (auto u = coreutils::platform::lookup_user_by_uid(uid)) {
            login_gid = u->gid;
        }
        return uid;
    }
    return std::unexpected(std::format("invalid user: '{}'", token));
}

std::expected<std::uint32_t, std::string> resolve_gid_token(std::string_view token) {
    if (auto g = coreutils::platform::lookup_group_by_name(token)) {
        return g->gid;
    }
    if (auto num = coreutils::parse::parse_uint64(token); num && *num <= std::numeric_limits<std::uint32_t>::max()) {
        return static_cast<std::uint32_t>(*num);
    }
    return std::unexpected(std::format("invalid group: '{}'", token));
}

std::expected<OwnerSpec, std::string> parse_owner_spec(std::string_view spec) {
    OwnerSpec out{};
    if (spec.empty() || spec == ":") {
        return out;
    }

    std::size_t sep = spec.find(':');
    bool has_sep = (sep != std::string_view::npos);
    if (!has_sep) {
        // Legacy '.' separator support only when whole string is not a valid user name.
        if (const std::size_t dot = spec.find('.');
            dot != std::string_view::npos && !coreutils::platform::lookup_user_by_name(spec)) {
            sep = dot;
            has_sep = true;
        }
    }

    const std::string_view user_part = has_sep ? spec.substr(0, sep) : spec;
    const std::string_view group_part = has_sep ? spec.substr(sep + 1) : std::string_view{};

    std::optional<std::uint32_t> login_gid;
    if (!user_part.empty()) {
        auto u = resolve_uid_token(user_part, login_gid);
        if (!u) return std::unexpected(std::format("invalid spec: '{}': {}", spec, u.error()));
        out.uid = *u;
    }

    if (!group_part.empty()) {
        auto g = resolve_gid_token(group_part);
        if (!g) return std::unexpected(std::format("invalid spec: '{}': {}", spec, g.error()));
        out.gid = *g;
    } else if (has_sep && !user_part.empty()) {
        // "USER:" sets group to USER's login group.
        if (!login_gid) {
            return std::unexpected(std::format("invalid spec: '{}': cannot get login group", spec));
        }
        out.gid = *login_gid;
    }

    return out;
}

std::string format_owner_pair(std::uint32_t uid, std::uint32_t gid) {
    auto u = coreutils::platform::lookup_user_by_uid(uid);
    auto g = coreutils::platform::lookup_group_by_gid(gid);
    return std::format("{}:{}",
                       u ? u->name : std::to_string(uid),
                       g ? g->name : std::to_string(gid));
}

bool should_follow_for_chown(const ChownOptions& opts, bool is_cli_arg) noexcept {
    if (opts.explicit_deref) {
        return *opts.explicit_deref;
    }
    if (!opts.recursive) {
        return true; // Default non-recursive chown dereferences symlinks
    }
    switch (opts.traversal) {
        case SymlinkTraversal::Logical:  return true;
        case SymlinkTraversal::CmdLine:  return is_cli_arg;
        case SymlinkTraversal::Physical: return false;
    }
    return false;
}

bool should_traverse_dir_symlink(const ChownOptions& opts, bool is_cli_arg) noexcept {
    switch (opts.traversal) {
        case SymlinkTraversal::Logical:  return true;
        case SymlinkTraversal::CmdLine:  return is_cli_arg;
        case SymlinkTraversal::Physical: return false;
    }
    return false;
}

bool process_path(const std::filesystem::path& path,
                  const ChownOptions& opts,
                  const OwnerSpec& target,
                  const std::optional<OwnerSpec>& from_filter,
                  const RootId& root,
                  std::set<std::pair<std::uint64_t, std::uint64_t>>& active_dirs,
                  std::string_view prog,
                  bool is_cli_arg) {
    const bool follow_chown = should_follow_for_chown(opts, is_cli_arg);
    const bool follow_dir = should_traverse_dir_symlink(opts, is_cli_arg);

    auto st = coreutils::platform::stat_file(path, follow_chown);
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
    const bool matches_from =
        !from_filter ||
        ((!from_filter->uid || st->uid == *from_filter->uid) &&
         (!from_filter->gid || st->gid == *from_filter->gid));

    const std::uint32_t desired_uid = target.uid.value_or(st->uid);
    const std::uint32_t desired_gid = target.gid.value_or(st->gid);
    const bool will_change = matches_from && (desired_uid != st->uid || desired_gid != st->gid);

    if (matches_from && (target.uid || target.gid)) {
        auto res = coreutils::platform::change_owner(path, target.uid, target.gid, follow_chown);
        if (!res) {
            if (!opts.quiet) {
                coreutils::error_msg(prog, "{}", res.error());
            }
            ok = false;
        } else if (will_change && (opts.verbose || opts.changes)) {
            std::println("changed ownership of '{}' from {} to {}",
                         path.string(),
                         format_owner_pair(st->uid, st->gid),
                         format_owner_pair(desired_uid, desired_gid));
        } else if (!will_change && opts.verbose) {
            std::println("ownership of '{}' retained as {}",
                         path.string(),
                         format_owner_pair(st->uid, st->gid));
        }
    } else if (opts.verbose) {
        std::println("ownership of '{}' retained as {}",
                     path.string(),
                     format_owner_pair(st->uid, st->gid));
    }

    if (opts.recursive) {
        // Decide whether to descend into this entry.
        auto dir_st = (follow_dir == follow_chown) ? st : coreutils::platform::stat_file(path, follow_dir);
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
                        if (!process_path(entry.path(), opts, target, from_filter, root, active_dirs, prog, false)) {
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
    const std::string prog = coreutils::args::program_name(argc, argv, "chown");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;
    static constexpr OptionSpec kSpecs[] = {
        {'c', "changes",          ArgRequirement::None,     'c'},
        {'f', "silent",           ArgRequirement::None,     'f'},
        {'\0', "quiet",           ArgRequirement::None,     'f'},
        {'v', "verbose",          ArgRequirement::None,     'v'},
        {'\0', "dereference",     ArgRequirement::None,     kOptDereference},
        {'h', "no-dereference",   ArgRequirement::None,     'h'},
        {'\0', "from",            ArgRequirement::Required, kOptFrom},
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

    ChownOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kOptHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kOptVersion:
                coreutils::print_version("chown");
                return coreutils::exit_code::kSuccess;
            case 'c': opts.changes = true; break;
            case 'f': opts.quiet = true; break;
            case 'v': opts.verbose = true; break;
            case kOptDereference: opts.explicit_deref = true; break;
            case 'h': opts.explicit_deref = false; break;
            case kOptFrom: opts.from_spec = *opt.value; break;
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

    OwnerSpec target{};
    std::size_t first_file_idx = 0;

    if (opts.reference_file) {
        auto rst = coreutils::platform::stat_file(std::filesystem::path(*opts.reference_file), true);
        if (!rst) {
            coreutils::error_msg(prog, "failed to get attributes of '{}': {}", *opts.reference_file, rst.error());
            return coreutils::exit_code::kFailure;
        }
        target.uid = rst->uid;
        target.gid = rst->gid;
    } else {
        if (parsed->operands.empty()) {
            coreutils::error_msg(prog, "missing operand");
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        auto spec = parse_owner_spec(parsed->operands[0]);
        if (!spec) {
            coreutils::error_msg(prog, "{}", spec.error());
            return coreutils::exit_code::kFailure;
        }
        target = *spec;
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

    std::optional<OwnerSpec> from_filter;
    if (opts.from_spec) {
        auto f = parse_owner_spec(*opts.from_spec);
        if (!f) {
            coreutils::error_msg(prog, "{}", f.error());
            return coreutils::exit_code::kFailure;
        }
        from_filter = *f;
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
                          opts, target, from_filter, root, active_dirs, prog, true)) {
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
