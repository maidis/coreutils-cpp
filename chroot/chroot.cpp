// ============================================================================
// chroot — run command or interactive shell with special root directory
//
// Key Modern C++26 concepts used:
//   - std::expected & std::optional for user/group resolution and root switch
//   - std::println / std::format for GNU-exact diagnostics and help text
//   - constexpr option specs with stop_at_first_operand=true
//
// Algorithm design:
//   1. Parse --userspec=USER:GROUP, --groups=G_LIST, --skip-chdir, --help, and
//      --version stopping at the first operand (NEWROOT). Exit 125 on usage or
//      chroot-level setup failures.
//   2. On Windows, validate arguments and report the clean platform diagnostic
//      returned by coreutils::platform::change_root (exit 125).
//   3. On POSIX:
//        - Verify --skip-chdir is only used when NEWROOT refers to old '/'.
//        - Resolve --userspec (name or numeric UID/GID, supporting '+ID') and
//          --groups (comma-separated supplementary group names/GIDs).
//        - Switch root via coreutils::platform::change_root (or direct chroot
//          when --skip-chdir is active).
//        - Drop privileges in strict order: setgroups -> setgid -> setuid.
//        - Execute COMMAND [ARG...] (or $SHELL -i / /bin/sh -i by default) via
//          coreutils::platform::exec_command with GNU exit codes 125/126/127.
// ============================================================================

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
#include <limits>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#include <grp.h>
#include <unistd.h>
#endif

namespace {

using namespace coreutils;

enum OptId : int {
    kHelp = 1000,
    kVersion,
    kUserspec,
    kGroups,
    kSkipChdir,
};

constexpr std::array<args::OptionSpec, 5> kOptions{{
    {'\0', "groups", args::ArgRequirement::Required, kGroups},
    {'\0', "userspec", args::ArgRequirement::Required, kUserspec},
    {'\0', "skip-chdir", args::ArgRequirement::None, kSkipChdir},
    {'\0', "help", args::ArgRequirement::None, kHelp},
    {'\0', "version", args::ArgRequirement::None, kVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION] NEWROOT [COMMAND [ARG]...]", prog);
    std::println("  or:  {} OPTION", prog);
    std::println("Run COMMAND with root directory set to NEWROOT.\n");
    std::println("      --groups=G_LIST        specify supplementary groups as g1,g2,..,gN");
    std::println("      --userspec=USER:GROUP  specify user and group (ID or name) to use");
    std::println("      --skip-chdir           do not change working directory to '/'");
    std::println("      --help                 display this help and exit");
    std::println("      --version              output version information and exit\n");
    std::println("If no command is given, run '\"$SHELL\" -i' (default: '/bin/sh -i').");
}

#if !defined(_WIN32)

struct ResolvedIdentity {
    std::optional<std::uint32_t> uid;
    std::optional<std::uint32_t> gid;
    std::optional<std::string> username;
};

std::expected<std::uint32_t, std::string> resolve_group_token(std::string_view spec) {
    if (spec.empty()) {
        return std::unexpected("invalid group ''");
    }
    if (spec[0] == '+') {
        auto id = parse::parse_uint64(spec.substr(1));
        if (!id || *id > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(std::format("invalid group '{}'", spec));
        }
        return static_cast<std::uint32_t>(*id);
    }
    if (auto g = platform::lookup_group_by_name(spec)) {
        return g->gid;
    }
    if (auto id = parse::parse_uint64(spec); id && *id <= std::numeric_limits<std::uint32_t>::max()) {
        return static_cast<std::uint32_t>(*id);
    }
    return std::unexpected(std::format("invalid group '{}'", spec));
}

std::expected<ResolvedIdentity, std::string> resolve_userspec(std::string_view spec) {
    ResolvedIdentity out;
    const std::size_t colon = spec.find(':');
    const std::string_view user_part = (colon == std::string_view::npos) ? spec : spec.substr(0, colon);
    const std::string_view group_part = (colon == std::string_view::npos) ? std::string_view{} : spec.substr(colon + 1);

    if (!user_part.empty()) {
        if (user_part[0] == '+') {
            auto id = parse::parse_uint64(user_part.substr(1));
            if (!id || *id > std::numeric_limits<std::uint32_t>::max()) {
                return std::unexpected(std::format("invalid user '{}'", user_part));
            }
            out.uid = static_cast<std::uint32_t>(*id);
            if (auto u = platform::lookup_user_by_uid(*out.uid)) {
                out.username = u->name;
                if (group_part.empty() && colon != std::string_view::npos) {
                    out.gid = u->gid;
                }
            }
        } else if (auto u = platform::lookup_user_by_name(user_part)) {
            out.uid = u->uid;
            out.username = u->name;
            if (group_part.empty()) {
                out.gid = u->gid;
            }
        } else if (auto id = parse::parse_uint64(user_part); id && *id <= std::numeric_limits<std::uint32_t>::max()) {
            out.uid = static_cast<std::uint32_t>(*id);
            if (auto u2 = platform::lookup_user_by_uid(*out.uid)) {
                out.username = u2->name;
                if (group_part.empty()) {
                    out.gid = u2->gid;
                }
            }
        } else {
            return std::unexpected(std::format("invalid user '{}'", user_part));
        }
    }

    if (!group_part.empty()) {
        auto g = resolve_group_token(group_part);
        if (!g) return std::unexpected(g.error());
        out.gid = *g;
    }

    return out;
}

std::expected<std::vector<gid_t>, std::string> parse_groups_list(std::string_view list) {
    std::vector<gid_t> gids;
    if (list.empty()) return gids;

    std::size_t pos = 0;
    while (pos <= list.size()) {
        std::size_t comma = list.find(',', pos);
        if (comma == std::string_view::npos) comma = list.size();
        const std::string_view token = list.substr(pos, comma - pos);
        if (!token.empty()) {
            auto g = resolve_group_token(token);
            if (!g) return std::unexpected(g.error());
            gids.push_back(static_cast<gid_t>(*g));
        }
        if (comma == list.size()) break;
        pos = comma + 1;
    }
    return gids;
}

bool is_root_dir(const std::filesystem::path& p) {
    auto st_target = platform::stat_file(p, true);
    auto st_root = platform::stat_file("/", true);
    if (!st_target || !st_root) return false;
    return st_target->dev == st_root->dev && st_target->ino == st_root->ino;
}

int exec_failure_exit_code(std::string_view err_msg) {
    const std::string enoent = io::errno_message(ENOENT);
    if (!enoent.empty() && err_msg.ends_with(enoent)) {
        return exit_code::kNotFound;
    }
    return exit_code::kCannotInvoke;
}

#endif

} // namespace

int main(int argc, char* argv[]) {
    io::init_stdio(false, false);
    const std::string prog = args::program_name(argc, argv, "chroot");

    auto parsed = args::parse(argc, argv, kOptions, args::ParseConfig{.stop_at_first_operand = true});
    if (!parsed) {
        error_msg(prog, "{}", parsed.error());
        print_try_help(prog);
        return exit_code::kInternalError;
    }

    if (parsed->has_id(kHelp)) {
        print_help(prog);
        return exit_code::kSuccess;
    }
    if (parsed->has_id(kVersion)) {
        print_version("chroot");
        return exit_code::kSuccess;
    }

    if (parsed->operands.empty()) {
        error_msg(prog, "missing operand");
        print_try_help(prog);
        return exit_code::kInternalError;
    }

    const std::filesystem::path new_root(parsed->operands[0]);
    const bool skip_chdir = parsed->has_id(kSkipChdir);
    const auto userspec_opt = parsed->last_value_id(kUserspec);
    const auto groups_opt = parsed->last_value_id(kGroups);

#if defined(_WIN32)
    (void)skip_chdir;
    (void)userspec_opt;
    (void)groups_opt;
    auto res = platform::change_root(new_root);
    if (!res) {
        error_msg(prog, "{}", res.error());
    }
    return exit_code::kInternalError;
#else
    if (skip_chdir && !is_root_dir(new_root)) {
        error_msg(prog, "option --skip-chdir only permitted if NEWROOT is old '/'");
        print_try_help(prog);
        return exit_code::kInternalError;
    }

    // Resolve optional user/group specifications prior to changing root so
    // lookups succeed even when NEWROOT lacks /etc/passwd or /etc/group.
    ResolvedIdentity identity;
    if (userspec_opt) {
        auto id_res = resolve_userspec(*userspec_opt);
        if (!id_res) {
            error_msg(prog, "{}", id_res.error());
            return exit_code::kInternalError;
        }
        identity = std::move(*id_res);
    }

    std::optional<std::vector<gid_t>> supp_gids;
    if (groups_opt) {
        auto g_res = parse_groups_list(*groups_opt);
        if (!g_res) {
            error_msg(prog, "{}", g_res.error());
            return exit_code::kInternalError;
        }
        supp_gids = std::move(*g_res);
    } else if (identity.username) {
        auto user_gids = platform::user_groups(*identity.username);
        std::vector<gid_t> converted;
        converted.reserve(user_gids.size());
        for (auto g : user_gids) converted.push_back(static_cast<gid_t>(g));
        if (!converted.empty()) {
            supp_gids = std::move(converted);
        }
    }

    // Perform chroot (+ chdir("/") unless --skip-chdir).
    if (skip_chdir) {
        if (::chroot(new_root.c_str()) != 0) {
            error_msg(prog, "cannot change root directory to '{}': {}",
                      new_root.string(), io::errno_message(errno));
            return exit_code::kInternalError;
        }
    } else {
        auto res = platform::change_root(new_root);
        if (!res) {
            error_msg(prog, "{}", res.error());
            return exit_code::kInternalError;
        }
    }

    // Apply supplementary groups, primary GID, and UID in privilege-safe order.
    if (supp_gids) {
        if (::setgroups(static_cast<int>(supp_gids->size()), supp_gids->data()) != 0) {
            error_msg(prog, "failed to set supplemental groups: {}", io::errno_message(errno));
            return exit_code::kInternalError;
        }
    }
    if (identity.gid) {
        if (::setgid(static_cast<gid_t>(*identity.gid)) != 0) {
            error_msg(prog, "failed to set group-ID: {}", io::errno_message(errno));
            return exit_code::kInternalError;
        }
    }
    if (identity.uid) {
        if (::setuid(static_cast<uid_t>(*identity.uid)) != 0) {
            error_msg(prog, "failed to set user-ID: {}", io::errno_message(errno));
            return exit_code::kInternalError;
        }
    }

    // Build command argv: explicit COMMAND [ARG...] or default "$SHELL -i" / "/bin/sh -i".
    std::vector<std::string> cmd_argv;
    if (parsed->operands.size() > 1) {
        cmd_argv.assign(parsed->operands.begin() + 1, parsed->operands.end());
    } else {
        auto shell = platform::get_env_var("SHELL");
        cmd_argv.push_back((shell && !shell->empty()) ? *shell : "/bin/sh");
        cmd_argv.emplace_back("-i");
    }

    auto exec_res = platform::exec_command(cmd_argv);
    if (!exec_res) {
        error_msg(prog, "failed to run command {}", exec_res.error());
        return exec_failure_exit_code(exec_res.error());
    }
    return *exec_res;
#endif
}
