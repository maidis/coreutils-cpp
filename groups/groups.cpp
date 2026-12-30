// ============================================================================
// groups — print the groups a user is in (GNU Coreutils drop-in replacement)
// ============================================================================
//
// Utility overview:
//   Prints group memberships for each specified USERNAME, or for the current
//   process when no USERNAME is supplied. Matches GNU Coreutils output format:
//   space-separated group names for the current process, and
//   `USERNAME : grp1 grp2 ...` when one or more usernames are given.
//
// Key Modern C++26 concepts demonstrated:
//   - `std::ranges::contains` for order-preserving deduplication of GIDs.
//   - `std::optional` for safe group/user database lookups.
//   - `std::print` / `std::println` for concise, type-safe formatting.
//
// Algorithm design:
//   1. Parse `--help` and `--version` (rejecting unknown options).
//   2. If no operands are given, collect the current process's effective GID,
//      real GID, and supplementary groups via `coreutils::platform::user_groups`,
//      deduplicate preserving order, resolve each GID to its name (falling back
//      to numeric GID with a stderr diagnostic on missing entries), and print.
//   3. For each USERNAME operand, resolve the user via `lookup_user_by_name`,
//      collect all groups via `user_groups(name)`, and print `USERNAME : ...`.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum OptionId : int {
    kOptHelp = 256,
    kOptVersion,
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [USERNAME]...", prog);
    std::println("Print group memberships for each USERNAME or, if no USERNAME is specified, for");
    std::println("the current process (which may differ if the groups database has changed).");
    std::println("      --help     display this help and exit");
    std::println("      --version  output version information and exit");
}

std::vector<std::uint32_t> unique_groups(
    std::uint32_t primary_gid,
    std::optional<std::uint32_t> secondary_gid,
    const std::vector<std::uint32_t>& raw) {
    std::vector<std::uint32_t> out;
    out.reserve(raw.size() + 2);

    auto add = [&out](std::uint32_t g) {
        if (!std::ranges::contains(out, g)) {
            out.push_back(g);
        }
    };

    add(primary_gid);
    if (secondary_gid) {
        add(*secondary_gid);
    }
    for (std::uint32_t g : raw) {
        add(g);
    }
    return out;
}

bool print_group_names(std::string_view prog, const std::vector<std::uint32_t>& gids) {
    bool ok = true;
    for (std::size_t i = 0; i < gids.size(); ++i) {
        if (i > 0) {
            std::print(" ");
        }
        if (auto info = coreutils::platform::lookup_group_by_gid(gids[i])) {
            std::print("{}", info->name);
        } else {
            coreutils::error_msg(prog, "cannot find name for group ID {}", gids[i]);
            std::print("{}", gids[i]);
            ok = false;
        }
    }
    std::println("");
    return ok;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);

    const std::string prog = coreutils::args::program_name(argc, argv, "groups");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;

    static constexpr std::array<OptionSpec, 2> kOptions{{
        {'\0', "help",    ArgRequirement::None, kOptHelp},
        {'\0', "version", ArgRequirement::None, kOptVersion},
    }};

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
        coreutils::print_version("groups");
        return coreutils::exit_code::kSuccess;
    }

    int status = coreutils::exit_code::kSuccess;

    if (parsed->operands.empty()) {
        const std::uint32_t rgid = coreutils::platform::current_gid();
        const std::uint32_t egid = coreutils::platform::current_egid();
        const auto raw = coreutils::platform::user_groups(std::nullopt);
        const auto gids = unique_groups(egid, rgid, raw);
        if (!print_group_names(prog, gids)) {
            status = coreutils::exit_code::kFailure;
        }
    } else {
        for (const std::string& username : parsed->operands) {
            auto uinfo = coreutils::platform::lookup_user_by_name(username);
            if (!uinfo) {
                coreutils::error_msg(prog, "'{}': no such user", username);
                status = coreutils::exit_code::kFailure;
                continue;
            }
            const auto raw = coreutils::platform::user_groups(uinfo->name);
            const auto gids = unique_groups(uinfo->gid, std::nullopt, raw);
            std::print("{} : ", username);
            if (!print_group_names(prog, gids)) {
                status = coreutils::exit_code::kFailure;
            }
        }
    }

    return status;
}
