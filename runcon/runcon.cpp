// ============================================================================
// runcon — run command with specified SELinux security context (GNU drop-in)
//
// Key Modern C++26 concepts used:
//   - std::expected & std::optional for SELinux context lookup & patching
//   - std::println / std::format for clean output and GNU diagnostics
//   - constexpr option specs with stop_at_first_operand=true
//
// Algorithm design:
//   1. Parse -c/--compute, -t/--type, -u/--user, -r/--role, -l/--range,
//      --help, and --version stopping at the first operand.
//   2. With no arguments at all, print the current process security context
//      via coreutils::platform::get_current_process_context() (or print a
//      clean diagnostic and exit 125 if SELinux is disabled).
//   3. In component mode (-c/-u/-r/-t/-l), read the current process context,
//      parse user:role:type[:range], apply overrides, and use all operands as
//      COMMAND [ARG...]. In full context mode, take CONTEXT from operands[0]
//      and COMMAND [ARG...] from operands[1..].
//   4. On Linux with SELinux enabled, write the target exec context to
//      /proc/self/attr/exec and exec COMMAND via platform::exec_command (exit
//      125 on runcon/SELinux errors, 126 cannot invoke, 127 not found).
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <expected>
#include <format>
#include <fstream>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace coreutils;

enum OptId : int {
    kHelp = 1000,
    kVersion,
};

constexpr std::array<args::OptionSpec, 7> kOptions{{
    {'c', "compute", args::ArgRequirement::None, 'c'},
    {'t', "type", args::ArgRequirement::Required, 't'},
    {'u', "user", args::ArgRequirement::Required, 'u'},
    {'r', "role", args::ArgRequirement::Required, 'r'},
    {'l', "range", args::ArgRequirement::Required, 'l'},
    {'\0', "help", args::ArgRequirement::None, kHelp},
    {'\0', "version", args::ArgRequirement::None, kVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} CONTEXT COMMAND [args]", prog);
    std::println("  or:  {} [ -c ] [-u USER] [-r ROLE] [-t TYPE] [-l RANGE] COMMAND [args]", prog);
    std::println("Run a program in a different SELinux security context.");
    std::println("With neither CONTEXT nor COMMAND, print the current security context.\n");
    std::println("Mandatory arguments to long options are mandatory for short options too.");
    std::println("  -c, --compute      compute process transition context before modifying");
    std::println("  -t, --type=TYPE    type (for same role as parent)");
    std::println("  -u, --user=USER    user identity");
    std::println("  -r, --role=ROLE    role");
    std::println("  -l, --range=RANGE  levelrange");
    std::println("      --help         display this help and exit");
    std::println("      --version      output version information and exit");
}

struct SecurityContext {
    std::string user;
    std::string role;
    std::string type;
    std::string range;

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

std::expected<void, std::string> set_exec_context(std::string_view context) {
#if defined(__linux__)
    std::ofstream f("/proc/self/attr/exec", std::ios::binary | std::ios::out);
    if (!f) {
        return std::unexpected(std::format("failed to open /proc/self/attr/exec: {}", io::errno_message(errno)));
    }
    f.write(context.data(), static_cast<std::streamsize>(context.size()));
    f.put('\0');
    f.flush();
    if (!f) {
        return std::unexpected(std::format("unable to set security context '{}': {}", context, io::errno_message(errno)));
    }
    return {};
#else
    (void)context;
    return std::unexpected("may be used only on a SELinux kernel");
#endif
}

int exec_failure_exit_code(std::string_view err_msg) {
#if !defined(_WIN32)
    const std::string enoent = io::errno_message(ENOENT);
    if (!enoent.empty() && err_msg.ends_with(enoent)) {
        return exit_code::kNotFound;
    }
    return exit_code::kCannotInvoke;
#else
    (void)err_msg;
    return exit_code::kNotFound;
#endif
}

} // namespace

int main(int argc, char* argv[]) {
    io::init_stdio(false, false);
    const std::string prog = args::program_name(argc, argv, "runcon");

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
        print_version("runcon");
        return exit_code::kSuccess;
    }

    const bool compute = parsed->has('c');
    const auto user_opt = parsed->last_value('u');
    const auto role_opt = parsed->last_value('r');
    const auto type_opt = parsed->last_value('t');
    const auto range_opt = parsed->last_value('l');
    const bool any_component_opt = compute || user_opt || role_opt || type_opt || range_opt;

    // With no arguments at all, print current process security context.
    if (!any_component_opt && parsed->operands.empty()) {
        auto cur = platform::get_current_process_context();
        if (!cur) {
            error_msg(prog, "{}", cur.error());
            return exit_code::kInternalError;
        }
        std::println("{}", *cur);
        return exit_code::kSuccess;
    }

    std::string target_context;
    std::vector<std::string> cmd_argv;

    if (any_component_opt) {
        if (parsed->operands.empty()) {
            error_msg(prog, "no command specified");
            print_try_help(prog);
            return exit_code::kInternalError;
        }
        cmd_argv = parsed->operands;

        auto cur = platform::get_current_process_context();
        if (!cur) {
            error_msg(prog, "{}", cur.error());
            return exit_code::kInternalError;
        }

        // If -c/--compute is requested, fall back cleanly to current context if
        // kernel policy transition computation is not available without libselinux.
        auto parsed_ctx = parse_context(*cur);
        if (!parsed_ctx) {
            error_msg(prog, "{}", parsed_ctx.error());
            return exit_code::kInternalError;
        }
        if (user_opt) parsed_ctx->user = std::string(*user_opt);
        if (role_opt) parsed_ctx->role = std::string(*role_opt);
        if (type_opt) parsed_ctx->type = std::string(*type_opt);
        if (range_opt) parsed_ctx->range = std::string(*range_opt);
        target_context = parsed_ctx->format();
    } else {
        if (parsed->operands.size() < 2) {
            error_msg(prog, "no command specified");
            print_try_help(prog);
            return exit_code::kInternalError;
        }
        target_context = parsed->operands[0];
        cmd_argv.assign(parsed->operands.begin() + 1, parsed->operands.end());

        // Verify SELinux is active before attempting exec context change.
        if (auto cur = platform::get_current_process_context(); !cur) {
            error_msg(prog, "{}", cur.error());
            return exit_code::kInternalError;
        }
    }

    if (auto set_res = set_exec_context(target_context); !set_res) {
        error_msg(prog, "{}", set_res.error());
        return exit_code::kInternalError;
    }

    auto exec_res = platform::exec_command(cmd_argv);
    if (!exec_res) {
        error_msg(prog, "{}", exec_res.error());
        return exec_failure_exit_code(exec_res.error());
    }
    return *exec_res;
}
