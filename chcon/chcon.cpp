// ============================================================================
// chcon — change file SELinux security context (GNU Coreutils drop-in)
//
// Key Modern C++26 concepts used:
//   - std::expected & std::optional for context parsing and xattr operations
//   - std::filesystem recursive traversal with cycle detection via (dev, ino)
//   - std::println / std::format for verbose progress and error diagnostics
//
// Algorithm design:
//   1. Parse GNU chcon options: -h/--no-dereference, --dereference,
//      -R/--recursive, -H/-L/-P symlink traversal policy, -v/--verbose,
//      --reference=RFILE, -u/--user, -r/--role, -t/--type, -l/--range,
//      --preserve-root / --no-preserve-root, --help, --version.
//   2. Select context source:
//        a) --reference=RFILE: query RFILE via platform::get_security_context
//        b) Component mode (-u/-r/-t/-l): query each target's current context,
//           parse user:role:type[:range] (preserving colons inside MLS range),
//           patch specified fields, and reassemble
//        c) Full context mode: take CONTEXT from the first positional operand
//   3. Traverse each FILE (recursively if -R, honoring -H/-L/-P and avoiding
//      symlink directory cycles), setting context via
//      coreutils::platform::set_security_context (native Linux xattr; clean
//      SELinux diagnostic on macOS and Windows).
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace coreutils;

enum OptId : int {
    kHelp = 1000,
    kVersion,
    kReference,
    kDereference,
    kPreserveRoot,
    kNoPreserveRoot,
};

constexpr std::array<args::OptionSpec, 16> kOptions{{
    {'h', "no-dereference", args::ArgRequirement::None, 'h'},
    {'\0', "dereference", args::ArgRequirement::None, kDereference},
    {'R', "recursive", args::ArgRequirement::None, 'R'},
    {'H', {}, args::ArgRequirement::None, 'H'},
    {'L', {}, args::ArgRequirement::None, 'L'},
    {'P', {}, args::ArgRequirement::None, 'P'},
    {'v', "verbose", args::ArgRequirement::None, 'v'},
    {'\0', "reference", args::ArgRequirement::Required, kReference},
    {'u', "user", args::ArgRequirement::Required, 'u'},
    {'r', "role", args::ArgRequirement::Required, 'r'},
    {'t', "type", args::ArgRequirement::Required, 't'},
    {'l', "range", args::ArgRequirement::Required, 'l'},
    {'\0', "preserve-root", args::ArgRequirement::None, kPreserveRoot},
    {'\0', "no-preserve-root", args::ArgRequirement::None, kNoPreserveRoot},
    {'\0', "help", args::ArgRequirement::None, kHelp},
    {'\0', "version", args::ArgRequirement::None, kVersion},
}};

enum class SymlinkTraversal {
    Physical,    // -P (default with -R): never traverse symlinks
    CommandLine, // -H: traverse symlinks given on command line
    Logical,     // -L: traverse all symlinks to directories
};

struct SecurityContext {
    std::string user;
    std::string role;
    std::string type;
    std::string range; // Optional MLS/MCS range (may contain colons, e.g. s0:c0.c1023)

    [[nodiscard]] std::string format() const {
        if (range.empty()) {
            return std::format("{}:{}:{}", user, role, type);
        }
        return std::format("{}:{}:{}:{}", user, role, type, range);
    }
};

std::expected<SecurityContext, std::string> parse_context(std::string_view raw) {
    const std::size_t c1 = raw.find(':');
    if (c1 == std::string_view::npos) {
        return std::unexpected(std::format("invalid context: '{}'", raw));
    }
    const std::size_t c2 = raw.find(':', c1 + 1);
    if (c2 == std::string_view::npos) {
        return std::unexpected(std::format("invalid context: '{}'", raw));
    }
    const std::size_t c3 = raw.find(':', c2 + 1);

    SecurityContext ctx;
    ctx.user = std::string(raw.substr(0, c1));
    ctx.role = std::string(raw.substr(c1 + 1, c2 - c1 - 1));
    if (c3 == std::string_view::npos) {
        ctx.type = std::string(raw.substr(c2 + 1));
    } else {
        ctx.type = std::string(raw.substr(c2 + 1, c3 - c2 - 1));
        ctx.range = std::string(raw.substr(c3 + 1));
    }
    return ctx;
}

struct ChconConfig {
    std::string prog;
    bool recursive = false;
    bool dereference = true;
    bool verbose = false;
    bool preserve_root = false;
    SymlinkTraversal traversal = SymlinkTraversal::Physical;

    std::optional<std::string> fixed_context; // Full CONTEXT or --reference context
    std::optional<std::string> user;
    std::optional<std::string> role;
    std::optional<std::string> type;
    std::optional<std::string> range;

    std::optional<std::pair<std::uint64_t, std::uint64_t>> root_dev_ino;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... CONTEXT FILE...", prog);
    std::println("  or:  {} [OPTION]... [-u USER] [-r ROLE] [-l RANGE] [-t TYPE] FILE...", prog);
    std::println("  or:  {} [OPTION]... --reference=RFILE FILE...", prog);
    std::println("Change the SELinux security context of each FILE to CONTEXT.");
    std::println("With --reference, change the security context of each FILE to that of RFILE.\n");
    std::println("Mandatory arguments to long options are mandatory for short options too.");
    std::println("      --dereference      affect the referent of each symbolic link (default),");
    std::println("                           rather than the symbolic link itself");
    std::println("  -h, --no-dereference   affect symbolic links instead of any referenced file");
    std::println("  -u, --user=USER        set user USER in the target security context");
    std::println("  -r, --role=ROLE        set role ROLE in the target security context");
    std::println("  -t, --type=TYPE        set type TYPE in the target security context");
    std::println("  -l, --range=RANGE      set range RANGE in the target security context");
    std::println("      --no-preserve-root do not treat '/' specially (the default)");
    std::println("      --preserve-root    fail to operate recursively on '/'");
    std::println("      --reference=RFILE  use RFILE's security context rather than specifying");
    std::println("                           a CONTEXT value");
    std::println("  -R, --recursive        operate on files and directories recursively");
    std::println("  -v, --verbose          output a diagnostic for every file processed\n");
    std::println("The following options modify how a hierarchy is traversed when -R is also specified:");
    std::println("  -H                     if a command line argument is a symbolic link");
    std::println("                           to a directory, traverse it");
    std::println("  -L                     traverse every symbolic link to a directory encountered");
    std::println("  -P                     do not traverse any symbolic links (default)\n");
    std::println("      --help             display this help and exit");
    std::println("      --version          output version information and exit");
}

bool apply_to_single_file(const ChconConfig& cfg, const std::filesystem::path& path, bool follow_link) {
    std::string desired_context;
    if (cfg.fixed_context) {
        desired_context = *cfg.fixed_context;
    } else {
        auto current = platform::get_security_context(path, follow_link);
        if (!current) {
            error_msg(cfg.prog, "{}", current.error());
            return false;
        }
        auto parsed_ctx = parse_context(*current);
        if (!parsed_ctx) {
            error_msg(cfg.prog, "{}", parsed_ctx.error());
            return false;
        }
        if (cfg.user) parsed_ctx->user = *cfg.user;
        if (cfg.role) parsed_ctx->role = *cfg.role;
        if (cfg.type) parsed_ctx->type = *cfg.type;
        if (cfg.range) parsed_ctx->range = *cfg.range;
        desired_context = parsed_ctx->format();
    }

    if (cfg.verbose) {
        std::println("changing security context of '{}'", path.string());
    }

    auto set_res = platform::set_security_context(path, desired_context, follow_link);
    if (!set_res) {
        error_msg(cfg.prog, "{}", set_res.error());
        return false;
    }
    return true;
}

bool process_path(const ChconConfig& cfg,
                  const std::filesystem::path& path,
                  bool is_cmdline_arg,
                  std::set<std::pair<std::uint64_t, std::uint64_t>>& visited_dirs) {
    bool follow_for_entry = cfg.dereference;
    if (cfg.recursive) {
        switch (cfg.traversal) {
            case SymlinkTraversal::Physical:
                follow_for_entry = false;
                break;
            case SymlinkTraversal::CommandLine:
                follow_for_entry = is_cmdline_arg;
                break;
            case SymlinkTraversal::Logical:
                follow_for_entry = true;
                break;
        }
    }

    auto st = platform::stat_file(path, follow_for_entry);
    if (!st) {
        error_msg(cfg.prog, "{}", st.error());
        return false;
    }

    if (cfg.recursive && cfg.preserve_root && cfg.root_dev_ino &&
        st->dev == cfg.root_dev_ino->first && st->ino == cfg.root_dev_ino->second) {
        error_msg(cfg.prog, "it is dangerous to operate recursively on '/'");
        error_msg(cfg.prog, "use --no-preserve-root to override this failsafe");
        return false;
    }

    bool ok = apply_to_single_file(cfg, path, follow_for_entry);

    if (cfg.recursive && st->is_dir()) {
        const auto key = std::make_pair(st->dev, st->ino);
        if (!visited_dirs.insert(key).second) {
            return ok; // Already visited (symlink cycle guard)
        }

        std::error_code ec;
        std::filesystem::directory_iterator it(path, ec);
        if (ec) {
            error_msg(cfg.prog, "cannot read directory '{}': {}", path.string(), ec.message());
            return false;
        }
        for (const auto& entry : it) {
            if (!process_path(cfg, entry.path(), false, visited_dirs)) {
                ok = false;
            }
        }
    }

    return ok;
}

} // namespace

int main(int argc, char* argv[]) {
    io::init_stdio(false, false);
    const std::string prog = args::program_name(argc, argv, "chcon");

    auto parsed = args::parse(argc, argv, kOptions);
    if (!parsed) {
        error_msg(prog, "{}", parsed.error());
        print_try_help(prog);
        return exit_code::kFailure;
    }

    if (parsed->has_id(kHelp)) {
        print_help(prog);
        return exit_code::kSuccess;
    }
    if (parsed->has_id(kVersion)) {
        print_version("chcon");
        return exit_code::kSuccess;
    }

    ChconConfig cfg;
    cfg.prog = prog;
    bool explicit_deref = false;
    bool explicit_no_deref = false;
    bool explicit_traverse_opt = false;

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'h':
                cfg.dereference = false;
                explicit_no_deref = true;
                explicit_deref = false;
                break;
            case kDereference:
                cfg.dereference = true;
                explicit_deref = true;
                explicit_no_deref = false;
                break;
            case 'R':
                cfg.recursive = true;
                break;
            case 'H':
                cfg.traversal = SymlinkTraversal::CommandLine;
                explicit_traverse_opt = true;
                break;
            case 'L':
                cfg.traversal = SymlinkTraversal::Logical;
                explicit_traverse_opt = true;
                break;
            case 'P':
                cfg.traversal = SymlinkTraversal::Physical;
                explicit_traverse_opt = true;
                break;
            case 'v':
                cfg.verbose = true;
                break;
            case kPreserveRoot:
                cfg.preserve_root = true;
                break;
            case kNoPreserveRoot:
                cfg.preserve_root = false;
                break;
            case 'u':
                if (opt.value) cfg.user = *opt.value;
                break;
            case 'r':
                if (opt.value) cfg.role = *opt.value;
                break;
            case 't':
                if (opt.value) cfg.type = *opt.value;
                break;
            case 'l':
                if (opt.value) cfg.range = *opt.value;
                break;
            default:
                break;
        }
    }

    if (cfg.recursive) {
        if (explicit_no_deref && cfg.traversal != SymlinkTraversal::Physical) {
            error_msg(prog, "-R -h requires -P");
            return exit_code::kFailure;
        }
        if (explicit_deref && !explicit_traverse_opt) {
            cfg.traversal = SymlinkTraversal::Logical;
        }
    }

    const auto ref_opt = parsed->last_value_id(kReference);
    const bool component_mode = cfg.user || cfg.role || cfg.type || cfg.range;

    if (ref_opt && component_mode) {
        error_msg(prog, "conflicting security context specifiers given");
        print_try_help(prog);
        return exit_code::kFailure;
    }

    std::size_t file_start = 0;
    if (ref_opt) {
        if (parsed->operands.empty()) {
            error_msg(prog, "missing operand");
            print_try_help(prog);
            return exit_code::kFailure;
        }
        auto ref_ctx = platform::get_security_context(std::filesystem::path(*ref_opt), true);
        if (!ref_ctx) {
            error_msg(prog, "{}", ref_ctx.error());
            return exit_code::kFailure;
        }
        cfg.fixed_context = std::move(*ref_ctx);
    } else if (component_mode) {
        if (parsed->operands.empty()) {
            error_msg(prog, "missing operand");
            print_try_help(prog);
            return exit_code::kFailure;
        }
    } else {
        if (parsed->operands.empty()) {
            error_msg(prog, "missing operand");
            print_try_help(prog);
            return exit_code::kFailure;
        }
        if (parsed->operands.size() < 2) {
            error_msg(prog, "missing operand after '{}'", parsed->operands[0]);
            print_try_help(prog);
            return exit_code::kFailure;
        }
        cfg.fixed_context = parsed->operands[0];
        file_start = 1;
    }

    if (cfg.recursive && cfg.preserve_root) {
        if (auto root_st = platform::stat_file("/", true)) {
            cfg.root_dev_ino = std::make_pair(root_st->dev, root_st->ino);
        }
    }

    bool all_ok = true;
    for (std::size_t i = file_start; i < parsed->operands.size(); ++i) {
        std::set<std::pair<std::uint64_t, std::uint64_t>> visited_dirs;
        if (!process_path(cfg, std::filesystem::path(parsed->operands[i]), true, visited_dirs)) {
            all_ok = false;
        }
    }

    return all_ok ? exit_code::kSuccess : exit_code::kFailure;
}
