// ============================================================================
// id — print real and effective user and group IDs (GNU Coreutils drop-in)
// ============================================================================
//
// Utility overview:
//   Prints user and group identity information for each specified USER, or
//   for the current process when no USER is provided. Supports single-field
//   queries (-u, -g, -G, -Z), name resolution (-n), real vs effective IDs (-r),
//   NUL-delimited output (-z), and GNU default summary formatting.
//
// Key Modern C++26 concepts demonstrated:
//   - `std::optional` & `std::expected` for clean identity/context lookups.
//   - `std::ranges::contains` / order-preserving deduplication for group lists.
//   - `std::print` / `std::println` with explicit NUL or newline delimiters.
//
// Algorithm design:
//   1. Parse options and enforce GNU mutual-exclusivity rules:
//      - At most one of `-u`, `-g`, `-G`, `-Z`.
//      - `-n` / `-r` and `-z` are disallowed in default format.
//      - `-Z` is disallowed when USER operands are provided.
//   2. For each target identity (current process or each USER operand):
//      - Resolve UID/GID (real & effective) and supplementary group list.
//      - Emit either the selected single field or the full GNU summary:
//        `uid=N(name) gid=N(name) [euid=...] [egid=...] groups=... [context=...]`.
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

struct Options {
    bool just_user = false;
    bool just_group = false;
    bool just_groups = false;
    bool just_context = false;
    bool use_name = false;
    bool use_real = false;
    bool zero_delim = false;
};

struct Identity {
    std::uint32_t ruid = 0;
    std::uint32_t euid = 0;
    std::uint32_t rgid = 0;
    std::uint32_t egid = 0;
    std::vector<std::uint32_t> groups;
    std::optional<std::string> context;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [USER]...", prog);
    std::println("Print user and group information for each specified USER,");
    std::println("or (when USER omitted) for the current process.");
    std::println("");
    std::println("  -a             ignore, for compatibility with other versions");
    std::println("  -Z, --context  print only the security context of the process");
    std::println("  -g, --group    print only the effective group ID");
    std::println("  -G, --groups   print all group IDs");
    std::println("  -n, --name     print a name instead of a number, for -ugG");
    std::println("  -r, --real     print the real ID instead of the effective ID, with -ugG");
    std::println("  -u, --user     print only the effective user ID");
    std::println("  -z, --zero     delimit entries with NUL characters, not whitespace;");
    std::println("                   not permitted in default format");
    std::println("      --help     display this help and exit");
    std::println("      --version  output version information and exit");
    std::println("");
    std::println("Without any OPTION, print some useful set of identified information.");
}

std::vector<std::uint32_t> collect_unique_groups(
    std::uint32_t primary_gid,
    std::optional<std::uint32_t> secondary_gid,
    const std::vector<std::uint32_t>& raw_groups) {
    std::vector<std::uint32_t> out;
    out.reserve(raw_groups.size() + 2);

    auto append_unique = [&out](std::uint32_t gid) {
        if (!std::ranges::contains(out, gid)) {
            out.push_back(gid);
        }
    };

    append_unique(primary_gid);
    if (secondary_gid) {
        append_unique(*secondary_gid);
    }
    for (std::uint32_t g : raw_groups) {
        append_unique(g);
    }
    return out;
}

bool print_user_id(std::string_view prog, std::uint32_t uid, bool use_name) {
    if (use_name) {
        if (auto info = coreutils::platform::lookup_user_by_uid(uid)) {
            std::print("{}", info->name);
            return true;
        }
        coreutils::error_msg(prog, "cannot find name for user ID {}", uid);
        std::print("{}", uid);
        return false;
    }
    std::print("{}", uid);
    return true;
}

bool print_group_id(std::string_view prog, std::uint32_t gid, bool use_name) {
    if (use_name) {
        if (auto info = coreutils::platform::lookup_group_by_gid(gid)) {
            std::print("{}", info->name);
            return true;
        }
        coreutils::error_msg(prog, "cannot find name for group ID {}", gid);
        std::print("{}", gid);
        return false;
    }
    std::print("{}", gid);
    return true;
}

void print_id_with_name(std::string_view label, std::uint32_t id, const std::optional<std::string>& name) {
    std::print("{}={}", label, id);
    if (name && !name->empty()) {
        std::print("({})", *name);
    }
}

bool print_identity(std::string_view prog, const Identity& id, const Options& opts, bool has_user_operand) {
    const char line_term = opts.zero_delim ? '\0' : '\n';
    const char item_sep  = opts.zero_delim ? '\0' : ' ';
    bool ok = true;

    if (opts.just_user) {
        const std::uint32_t uid = opts.use_real ? id.ruid : id.euid;
        ok = print_user_id(prog, uid, opts.use_name);
        std::print("{}", line_term);
        return ok;
    }

    if (opts.just_group) {
        const std::uint32_t gid = opts.use_real ? id.rgid : id.egid;
        ok = print_group_id(prog, gid, opts.use_name);
        std::print("{}", line_term);
        return ok;
    }

    if (opts.just_groups) {
        for (std::size_t i = 0; i < id.groups.size(); ++i) {
            if (i > 0) {
                std::print("{}", item_sep);
            }
            if (!print_group_id(prog, id.groups[i], opts.use_name)) {
                ok = false;
            }
        }
        std::print("{}", line_term);
        return ok;
    }

    if (opts.just_context) {
        std::print("{}{}", id.context.value_or(""), line_term);
        return true;
    }

    // Default GNU summary format:
    //   uid=N(name) gid=N(name) [euid=...] [egid=...] groups=G1(n1),G2(n2) [context=...]
    auto uid_name = [](std::uint32_t uid) -> std::optional<std::string> {
        if (auto u = coreutils::platform::lookup_user_by_uid(uid)) {
            return u->name;
        }
        return std::nullopt;
    };
    auto gid_name = [](std::uint32_t gid) -> std::optional<std::string> {
        if (auto g = coreutils::platform::lookup_group_by_gid(gid)) {
            return g->name;
        }
        return std::nullopt;
    };

    print_id_with_name("uid", id.ruid, uid_name(id.ruid));
    std::print(" ");
    print_id_with_name("gid", id.rgid, gid_name(id.rgid));

    if (!has_user_operand) {
        if (id.euid != id.ruid) {
            std::print(" ");
            print_id_with_name("euid", id.euid, uid_name(id.euid));
        }
        if (id.egid != id.rgid) {
            std::print(" ");
            print_id_with_name("egid", id.egid, gid_name(id.egid));
        }
    }

    if (!id.groups.empty()) {
        std::print(" groups=");
        for (std::size_t i = 0; i < id.groups.size(); ++i) {
            if (i > 0) {
                std::print(",");
            }
            const std::uint32_t g = id.groups[i];
            std::print("{}", g);
            if (auto name = gid_name(g); name && !name->empty()) {
                std::print("({})", *name);
            }
        }
    }

    if (!has_user_operand && id.context && !id.context->empty()) {
        std::print(" context={}", *id.context);
    }

    std::println("");
    return ok;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);

    const std::string prog = coreutils::args::program_name(argc, argv, "id");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;

    static constexpr std::array<OptionSpec, 10> kOptions{{
        {'a', "",        ArgRequirement::None, 0},
        {'Z', "context", ArgRequirement::None, 0},
        {'g', "group",   ArgRequirement::None, 0},
        {'G', "groups",  ArgRequirement::None, 0},
        {'n', "name",    ArgRequirement::None, 0},
        {'r', "real",    ArgRequirement::None, 0},
        {'u', "user",    ArgRequirement::None, 0},
        {'z', "zero",    ArgRequirement::None, 0},
        {'\0', "help",   ArgRequirement::None, kOptHelp},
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
        coreutils::print_version("id");
        return coreutils::exit_code::kSuccess;
    }

    Options opts{
        .just_user    = parsed->has('u'),
        .just_group   = parsed->has('g'),
        .just_groups  = parsed->has('G'),
        .just_context = parsed->has('Z'),
        .use_name     = parsed->has('n'),
        .use_real     = parsed->has('r'),
        .zero_delim   = parsed->has('z'),
    };

    const int mode_count = static_cast<int>(opts.just_user) +
                           static_cast<int>(opts.just_group) +
                           static_cast<int>(opts.just_groups) +
                           static_cast<int>(opts.just_context);

    if (mode_count > 1) {
        coreutils::error_msg(prog, "cannot print \"only\" of more than one choice");
        return coreutils::exit_code::kFailure;
    }

    const bool default_format = (mode_count == 0);
    if (default_format && (opts.use_name || opts.use_real)) {
        coreutils::error_msg(prog, "cannot print only names or real IDs in default format");
        return coreutils::exit_code::kFailure;
    }
    if (default_format && opts.zero_delim) {
        coreutils::error_msg(prog, "option --zero not permitted in default format");
        return coreutils::exit_code::kFailure;
    }
    if (opts.just_context && !parsed->operands.empty()) {
        coreutils::error_msg(prog, "cannot print security context when user specified");
        return coreutils::exit_code::kFailure;
    }

    int status = coreutils::exit_code::kSuccess;

    if (parsed->operands.empty()) {
        Identity id{};
        id.ruid = coreutils::platform::current_uid();
        id.euid = coreutils::platform::current_euid();
        id.rgid = coreutils::platform::current_gid();
        id.egid = coreutils::platform::current_egid();

        const auto raw_groups = coreutils::platform::user_groups(std::nullopt);
        const std::uint32_t primary_g = opts.use_real ? id.rgid : id.egid;
        const std::uint32_t other_g   = opts.use_real ? id.egid : id.rgid;
        id.groups = collect_unique_groups(primary_g, other_g, raw_groups);

        if (opts.just_context) {
            auto ctx = coreutils::platform::get_current_process_context();
            if (!ctx) {
                coreutils::error_msg(prog, "{}", ctx.error());
                return coreutils::exit_code::kFailure;
            }
            id.context = std::move(*ctx);
        } else if (default_format) {
            if (auto ctx = coreutils::platform::get_current_process_context()) {
                id.context = std::move(*ctx);
            }
        }

        if (!print_identity(prog, id, opts, false)) {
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

            Identity id{};
            id.ruid = uinfo->uid;
            id.euid = uinfo->uid;
            id.rgid = uinfo->gid;
            id.egid = uinfo->gid;
            const auto raw_groups = coreutils::platform::user_groups(uinfo->name);
            id.groups = collect_unique_groups(uinfo->gid, std::nullopt, raw_groups);

            if (!print_identity(prog, id, opts, true)) {
                status = coreutils::exit_code::kFailure;
            }
        }
    }

    return status;
}
