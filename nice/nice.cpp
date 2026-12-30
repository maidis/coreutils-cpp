// ============================================================================
// nice — run a program with modified scheduling priority (GNU Coreutils drop-in)
//
// Key Modern C++26 concepts used:
//   - std::expected for strict integer parsing and OS priority adjustments
//   - std::println / std::format for clean output and GNU diagnostics
//   - constexpr option specs with stop_at_first_operand=true
//
// Algorithm design:
//   1. Translate legacy GNU/POSIX numeric forms (-N, --N, -+N) appearing in the
//      option prefix into -n N before running args::parse with
//      stop_at_first_operand=true so COMMAND's flags are untouched.
//   2. If no COMMAND is provided: reject explicit -n (exit 125) or print the
//      current niceness via coreutils::platform::get_niceness() (exit 0).
//   3. Parse adjustment (default 10), clamp to safe priority delta bounds, and
//      apply via coreutils::platform::adjust_niceness(). Per POSIX/GNU nice,
//      permission errors (EACCES/EPERM) warn on stderr and still exec COMMAND.
//   4. Invoke COMMAND via coreutils::platform::exec_command, returning 125 for
//      nice errors, 126 if non-executable, and 127 if not found.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <print>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace coreutils;

enum OptId : int {
    kHelp = 1000,
    kVersion,
};

constexpr std::array<args::OptionSpec, 3> kOptions{{
    {'n', "adjustment", args::ArgRequirement::Required, 'n'},
    {'\0', "help", args::ArgRequirement::None, kHelp},
    {'\0', "version", args::ArgRequirement::None, kVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION] [COMMAND [ARG]...]", prog);
    std::println("Run COMMAND with an adjusted niceness, which affects process scheduling.");
    std::println("With no COMMAND, print the current niceness.  Niceness values range from");
    std::println("-20 (most favorable to the process) to 19 (least favorable to the process).\n");
    std::println("Mandatory arguments to long options are mandatory for short options too.");
    std::println("  -n, --adjustment=N   add integer N to the niceness (default 10)");
    std::println("      --help           display this help and exit");
    std::println("      --version        output version information and exit");
}

bool is_legacy_adjustment(std::string_view arg) noexcept {
    // Matches -10, -+10, --10 (legacy GNU/POSIX nice shorthand).
    if (arg.size() < 2 || arg[0] != '-') return false;
    std::string_view rest = arg.substr(1);
    if (rest[0] == '+' || rest[0] == '-') rest.remove_prefix(1);
    return !rest.empty() && std::ranges::all_of(rest, [](unsigned char c) { return std::isdigit(c); });
}

bool is_permission_error(std::string_view err_msg) {
#if !defined(_WIN32)
    const std::string eperm = io::errno_message(EPERM);
    const std::string eacces = io::errno_message(EACCES);
    return (!eperm.empty() && err_msg.ends_with(eperm)) ||
           (!eacces.empty() && err_msg.ends_with(eacces));
#else
    (void)err_msg;
    return true;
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
    const std::string prog = args::program_name(argc, argv, "nice");

    // Normalize legacy -N / --N adjustment arguments before the first operand.
    std::vector<std::string> normalized;
    if (argc > 1) {
        normalized.reserve(static_cast<std::size_t>(argc - 1));
        bool options_done = false;
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if (options_done) {
                normalized.emplace_back(arg);
                continue;
            }
            if (arg == "--") {
                options_done = true;
                normalized.emplace_back(arg);
                continue;
            }
            if (arg == "-n" || arg == "--adjustment") {
                normalized.emplace_back(arg);
                if (i + 1 < argc) {
                    normalized.emplace_back(argv[++i]);
                }
                continue;
            }
            if (is_legacy_adjustment(arg)) {
                normalized.emplace_back("-n");
                normalized.emplace_back(arg.substr(1));
                continue;
            }
            if (arg.size() < 2 || arg[0] != '-') {
                options_done = true;
            }
            normalized.emplace_back(arg);
        }
    }

    std::vector<std::string_view> arg_views;
    arg_views.reserve(normalized.size());
    for (const auto& s : normalized) arg_views.emplace_back(s);

    auto parsed = args::parse(arg_views, kOptions, args::ParseConfig{.stop_at_first_operand = true});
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
        print_version("nice");
        return exit_code::kSuccess;
    }

    const auto adj_opt = parsed->last_value('n');

    // Validate adjustment even if no command was provided.
    int adjustment = 10;
    if (adj_opt) {
        auto val = parse::parse_int64(*adj_opt);
        if (!val) {
            error_msg(prog, "invalid adjustment '{}'", *adj_opt);
            return exit_code::kInternalError;
        }
        // Clamp to [-40, 40]: niceness spans [-20, 19], so delta beyond +-40 saturates cleanly.
        adjustment = static_cast<int>(std::clamp<std::int64_t>(*val, -40, 40));
    }

    if (parsed->operands.empty()) {
        if (adj_opt) {
            error_msg(prog, "a command must be given with an adjustment");
            print_try_help(prog);
            return exit_code::kInternalError;
        }
        std::println("{}", platform::get_niceness());
        return exit_code::kSuccess;
    }

    if (auto res = platform::adjust_niceness(adjustment); !res) {
        error_msg(prog, "{}", res.error());
        if (!is_permission_error(res.error())) {
            return exit_code::kInternalError;
        }
    }

    auto exec_res = platform::exec_command(parsed->operands);
    if (!exec_res) {
        error_msg(prog, "{}", exec_res.error());
        return exec_failure_exit_code(exec_res.error());
    }
    return *exec_res;
}
