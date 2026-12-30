// ============================================================================
// env — run a program in a modified environment (GNU Coreutils drop-in)
//
// Key Modern C++26 concepts used:
//   - std::expected for structured, exception-free error propagation
//   - std::println / std::print / std::format for type-safe formatted I/O
//   - std::span and std::string_view for zero-copy argument & env slicing
//   - std::ranges algorithms and constexpr option tables
//
// Algorithm design:
//   1. Pre-scan the option prefix to expand any -S / --split-string=S arguments
//      in place (supporting GNU env quoting, backslash escapes, # comments, and
//      ${VAR} environment variable expansion for #! shebang portability).
//   2. Parse remaining options with stop_at_first_operand=true so flags meant
//      for COMMAND are never intercepted by env.
//   3. Apply environment mutations in GNU order: -i / standalone '-' clears the
//      inherited environment, -u removes named variables, and leading NAME=VALUE
//      operands add or overwrite variables.
//   4. Either print the resulting environment (newline or NUL-delimited via -0)
//      or chdir (-C) and invoke COMMAND via coreutils::platform::exec_command,
//      mapping failures to GNU exit codes 125 (env error), 126 (cannot invoke),
//      and 127 (command not found).
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <csignal>
#include <unistd.h>
#endif

namespace {

using namespace coreutils;

enum OptId : int {
    kHelp = 1000,
    kVersion,
    kBlockSignal,
    kDefaultSignal,
    kIgnoreSignal,
    kListSignalHandling,
};

constexpr std::array<args::OptionSpec, 12> kOptions{{
    {'i', "ignore-environment", args::ArgRequirement::None, 'i'},
    {'0', "null", args::ArgRequirement::None, '0'},
    {'u', "unset", args::ArgRequirement::Required, 'u'},
    {'C', "chdir", args::ArgRequirement::Required, 'C'},
    {'S', "split-string", args::ArgRequirement::Required, 'S'},
    {'v', "debug", args::ArgRequirement::None, 'v'},
    {'\0', "block-signal", args::ArgRequirement::Optional, kBlockSignal},
    {'\0', "default-signal", args::ArgRequirement::Optional, kDefaultSignal},
    {'\0', "ignore-signal", args::ArgRequirement::Optional, kIgnoreSignal},
    {'\0', "list-signal-handling", args::ArgRequirement::None, kListSignalHandling},
    {'\0', "help", args::ArgRequirement::None, kHelp},
    {'\0', "version", args::ArgRequirement::None, kVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [-] [NAME=VALUE]... [COMMAND [ARG]...]", prog);
    std::println("Set each NAME to VALUE in the environment and run COMMAND.\n");
    std::println("Mandatory arguments to long options are mandatory for short options too.");
    std::println("  -i, --ignore-environment  start with an empty environment");
    std::println("  -0, --null                end each output line with NUL, not newline");
    std::println("  -u, --unset=NAME          remove variable from the environment");
    std::println("  -C, --chdir=DIR           change working directory to DIR");
    std::println("  -S, --split-string=S      process and split S into separate arguments;");
    std::println("                              used to pass multiple arguments on shebang lines");
    std::println("      --block-signal[=SIG]    block delivery of SIG signal(s) to COMMAND");
    std::println("      --default-signal[=SIG]  reset handling of SIG signal(s) to the default");
    std::println("      --ignore-signal[=SIG]   set handling of SIG signal(s) to do nothing");
    std::println("      --list-signal-handling  list non default signal handling to stderr");
    std::println("  -v, --debug               print verbose information for each processing step");
    std::println("      --help                display this help and exit");
    std::println("      --version             output version information and exit\n");
    std::println("A mere - implies -i.  If no COMMAND, print the resulting environment.");
}

bool is_valid_var_char(char c, bool first) noexcept {
    const auto uc = static_cast<unsigned char>(c);
    if (first) return std::isalpha(uc) || c == '_';
    return std::isalnum(uc) || c == '_';
}

/// Split a GNU env -S / --split-string argument into separate argv tokens.
/// Supports single/double quotes, backslash escapes (\_, \t, \n, \r, \f, \v,
/// \$, \#, \', \", \\, \c), # comments at word start, and ${VAR} expansion.
std::expected<std::vector<std::string>, std::string> split_string_arg(std::string_view input) {
    std::vector<std::string> tokens;
    std::string current;
    bool in_token = false;
    bool in_single = false;
    bool in_double = false;

    auto flush = [&]() {
        if (in_token) {
            tokens.push_back(std::move(current));
            current.clear();
            in_token = false;
        }
    };

    for (std::size_t i = 0; i < input.size(); ++i) {
        const char ch = input[i];

        if (in_single) {
            if (ch == '\'') {
                in_single = false;
            } else if (ch == '\\' && i + 1 < input.size() &&
                       (input[i + 1] == '\'' || input[i + 1] == '\\')) {
                current.push_back(input[++i]);
            } else {
                current.push_back(ch);
            }
            continue;
        }

        if (in_double) {
            if (ch == '"') {
                in_double = false;
            } else if (ch == '\\') {
                if (i + 1 >= input.size()) {
                    return std::unexpected("invalid backslash at end of string in -S");
                }
                const char next = input[++i];
                switch (next) {
                    case '"':  current.push_back('"'); break;
                    case '\\': current.push_back('\\'); break;
                    case '$':  current.push_back('$'); break;
                    case 'f':  current.push_back('\f'); break;
                    case 'n':  current.push_back('\n'); break;
                    case 'r':  current.push_back('\r'); break;
                    case 't':  current.push_back('\t'); break;
                    case 'v':  current.push_back('\v'); break;
                    case '_':  current.push_back(' '); break;
                    default:
                        return std::unexpected(std::format("invalid sequence '\\{}' in -S", next));
                }
            } else if (ch == '$' && i + 1 < input.size() && input[i + 1] == '{') {
                const std::size_t close = input.find('}', i + 2);
                if (close == std::string_view::npos) {
                    return std::unexpected("no terminating '}' in -S variable expansion");
                }
                const std::string_view var_name = input.substr(i + 2, close - (i + 2));
                if (var_name.empty() || !is_valid_var_char(var_name[0], true) ||
                    !std::ranges::all_of(var_name, [](char c) { return is_valid_var_char(c, false); })) {
                    return std::unexpected(std::format("only ${{VARNAME}} expansion is supported, error at: {}", input.substr(i)));
                }
                if (auto val = platform::get_env_var(var_name)) {
                    current += *val;
                }
                i = close;
            } else {
                current.push_back(ch);
            }
            continue;
        }

        // Unquoted context
        if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' || ch == '\v') {
            flush();
            continue;
        }

        if (ch == '#' && !in_token) {
            break; // Comment runs to end of string
        }

        if (ch == '\'') {
            in_single = true;
            in_token = true;
            continue;
        }

        if (ch == '"') {
            in_double = true;
            in_token = true;
            continue;
        }

        if (ch == '\\') {
            if (i + 1 >= input.size()) {
                return std::unexpected("invalid backslash at end of string in -S");
            }
            const char next = input[++i];
            if (next == 'c') {
                flush();
                return tokens;
            }
            in_token = true;
            switch (next) {
                case '\\': current.push_back('\\'); break;
                case '\'': current.push_back('\''); break;
                case '"':  current.push_back('"'); break;
                case '$':  current.push_back('$'); break;
                case '#':  current.push_back('#'); break;
                case '_':  current.push_back(' '); break;
                case 'f':  current.push_back('\f'); break;
                case 'n':  current.push_back('\n'); break;
                case 'r':  current.push_back('\r'); break;
                case 't':  current.push_back('\t'); break;
                case 'v':  current.push_back('\v'); break;
                default:
                    return std::unexpected(std::format("invalid sequence '\\{}' in -S", next));
            }
            continue;
        }

        if (ch == '$' && i + 1 < input.size() && input[i + 1] == '{') {
            const std::size_t close = input.find('}', i + 2);
            if (close == std::string_view::npos) {
                return std::unexpected("no terminating '}' in -S variable expansion");
            }
            const std::string_view var_name = input.substr(i + 2, close - (i + 2));
            if (var_name.empty() || !is_valid_var_char(var_name[0], true) ||
                !std::ranges::all_of(var_name, [](char c) { return is_valid_var_char(c, false); })) {
                return std::unexpected(std::format("only ${{VARNAME}} expansion is supported, error at: {}", input.substr(i)));
            }
            in_token = true;
            if (auto val = platform::get_env_var(var_name)) {
                current += *val;
            }
            i = close;
            continue;
        }

        in_token = true;
        current.push_back(ch);
    }

    if (in_single) {
        return std::unexpected("no terminating quote in -S string");
    }
    if (in_double) {
        return std::unexpected("no terminating double quote in -S string");
    }

    flush();
    return tokens;
}

/// Expand any -S / --split-string options occurring in the leading option prefix
/// of raw_args before performing full argument parsing.
std::expected<std::vector<std::string>, std::string>
expand_split_strings(const std::vector<std::string>& raw_args, bool& saw_debug_before_split) {
    std::vector<std::string> out;
    out.reserve(raw_args.size());
    bool options_done = false;
    bool expanded_any = false;

    for (std::size_t i = 0; i < raw_args.size(); ++i) {
        const std::string& arg = raw_args[i];
        if (options_done) {
            out.push_back(arg);
            continue;
        }
        if (arg == "--") {
            options_done = true;
            out.push_back(arg);
            continue;
        }
        if (arg.size() < 2 || arg[0] != '-') {
            options_done = true;
            out.push_back(arg);
            continue;
        }

        // Long option check for --split-string
        if (arg.starts_with("--")) {
            const std::string_view body = std::string_view(arg).substr(2);
            const std::size_t eq = body.find('=');
            const std::string_view name = (eq == std::string_view::npos) ? body : body.substr(0, eq);

            if (name == "debug") {
                saw_debug_before_split = true;
                out.push_back(arg);
                continue;
            }
            if (name == "split-string" || (name.size() >= 1 && std::string_view("split-string").starts_with(name))) {
                std::string_view s_val;
                if (eq != std::string_view::npos) {
                    s_val = body.substr(eq + 1);
                } else if (i + 1 < raw_args.size()) {
                    s_val = raw_args[++i];
                } else {
                    return std::unexpected("option '--split-string' requires an argument");
                }
                if (expanded_any) {
                    return std::unexpected("cannot use -S inside -S");
                }
                auto parts = split_string_arg(s_val);
                if (!parts) return std::unexpected(parts.error());
                expanded_any = true;
                if (saw_debug_before_split) {
                    std::println(stderr, "split -S:  '{}'", s_val);
                    for (std::size_t idx = 0; idx < parts->size(); ++idx) {
                        std::println(stderr, " into:    [{}]='{}'", idx, (*parts)[idx]);
                    }
                }
                for (auto& p : *parts) out.push_back(std::move(p));
                continue;
            }
            // Long options with separate required argument: --unset, --chdir
            if (eq == std::string_view::npos &&
                (std::string_view("unset").starts_with(name) || std::string_view("chdir").starts_with(name)) &&
                !name.empty()) {
                out.push_back(arg);
                if (i + 1 < raw_args.size()) out.push_back(raw_args[++i]);
                continue;
            }
            out.push_back(arg);
            continue;
        }

        // Short option cluster check for -S (e.g., -S"...", -vS "...", -vS"...")
        bool handled_split = false;
        std::string prefix_flags = "-";
        for (std::size_t j = 1; j < arg.size(); ++j) {
            const char c = arg[j];
            if (c == 'v') {
                saw_debug_before_split = true;
                prefix_flags.push_back(c);
            } else if (c == 'i' || c == '0') {
                prefix_flags.push_back(c);
            } else if (c == 'u' || c == 'C') {
                // Consumes remainder of cluster or next argv
                prefix_flags.append(arg.substr(j));
                out.push_back(prefix_flags);
                if (j + 1 == arg.size() && i + 1 < raw_args.size()) {
                    out.push_back(raw_args[++i]);
                }
                handled_split = true;
                break;
            } else if (c == 'S') {
                if (prefix_flags.size() > 1) {
                    out.push_back(prefix_flags);
                }
                std::string_view s_val;
                if (j + 1 < arg.size()) {
                    s_val = std::string_view(arg).substr(j + 1);
                } else if (i + 1 < raw_args.size()) {
                    s_val = raw_args[++i];
                } else {
                    return std::unexpected("option requires an argument -- 'S'");
                }
                if (expanded_any) {
                    return std::unexpected("cannot use -S inside -S");
                }
                auto parts = split_string_arg(s_val);
                if (!parts) return std::unexpected(parts.error());
                expanded_any = true;
                if (saw_debug_before_split) {
                    std::println(stderr, "split -S:  '{}'", s_val);
                    for (std::size_t idx = 0; idx < parts->size(); ++idx) {
                        std::println(stderr, " into:    [{}]='{}'", idx, (*parts)[idx]);
                    }
                }
                for (auto& p : *parts) out.push_back(std::move(p));
                handled_split = true;
                break;
            } else {
                // Unknown short flag: pass through verbatim so args::parse reports it
                out.push_back(arg);
                handled_split = true;
                break;
            }
        }
        if (!handled_split) {
            out.push_back(prefix_flags);
        }
    }

    return out;
}

#if !defined(_WIN32)
std::expected<std::vector<int>, std::string> parse_signal_list(std::optional<std::string_view> val) {
    std::vector<int> sigs;
    if (!val || val->empty()) {
        for (const auto& [num, _] : platform::all_signals()) {
            if (num != SIGKILL && num != SIGSTOP) sigs.push_back(num);
        }
        return sigs;
    }
    std::string_view sv = *val;
    while (!sv.empty()) {
        const std::size_t comma = sv.find(',');
        const std::string_view part = (comma == std::string_view::npos) ? sv : sv.substr(0, comma);
        auto sig = platform::signal_from_name(part);
        if (!sig || *sig <= 0) {
            return std::unexpected(std::format("invalid signal '{}'", part));
        }
        sigs.push_back(*sig);
        if (comma == std::string_view::npos) break;
        sv.remove_prefix(comma + 1);
    }
    return sigs;
}

void list_signal_handling() {
    sigset_t blocked{};
    sigemptyset(&blocked);
    ::sigprocmask(SIG_SETMASK, nullptr, &blocked);

    for (const auto& [num, name] : platform::all_signals()) {
        struct sigaction sa{};
        const bool is_blocked = sigismember(&blocked, num) == 1;
        const bool is_ignored = (::sigaction(num, nullptr, &sa) == 0 && sa.sa_handler == SIG_IGN);
        if (is_blocked || is_ignored) {
            std::string state;
            if (is_ignored) state += "IGNORE";
            if (is_blocked) {
                if (!state.empty()) state += ",";
                state += "BLOCK";
            }
            std::println(stderr, "{:<10} ({:2d}): {}", name, num, state);
        }
    }
}
#endif

int exec_failure_exit_code(std::string_view err_msg) {
#if !defined(_WIN32)
    const std::string enoent_str = io::errno_message(ENOENT);
    if (!enoent_str.empty() && err_msg.ends_with(enoent_str)) {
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
    const std::string prog = args::program_name(argc, argv, "env");

    std::vector<std::string> initial_args;
    if (argc > 1) {
        initial_args.reserve(static_cast<std::size_t>(argc - 1));
        for (int i = 1; i < argc; ++i) {
            initial_args.emplace_back(argv[i]);
        }
    }

    bool debug_early = false;
    auto expanded = expand_split_strings(initial_args, debug_early);
    if (!expanded) {
        error_msg(prog, "{}", expanded.error());
        print_try_help(prog);
        return exit_code::kInternalError;
    }

    std::vector<std::string_view> arg_views;
    arg_views.reserve(expanded->size());
    for (const auto& s : *expanded) arg_views.emplace_back(s);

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
        print_version("env");
        return exit_code::kSuccess;
    }

    bool ignore_env = parsed->has('i');
    const bool null_delim = parsed->has('0');
    const bool debug = parsed->has('v') || debug_early;
    const auto chdir_opt = parsed->last_value('C');

    // A standalone "-" as the first operand implies -i (GNU env convention).
    std::size_t op_idx = 0;
    if (op_idx < parsed->operands.size() && parsed->operands[op_idx] == "-") {
        ignore_env = true;
        ++op_idx;
    }

    // Collect NAME=VALUE assignments before COMMAND.
    std::vector<std::pair<std::string, std::string>> assignments;
    while (op_idx < parsed->operands.size()) {
        const std::string& op = parsed->operands[op_idx];
        const std::size_t eq = op.find('=');
        if (eq == std::string::npos) {
            break;
        }
        assignments.emplace_back(op.substr(0, eq), op.substr(eq + 1));
        ++op_idx;
    }

    const bool has_command = op_idx < parsed->operands.size();

    if (null_delim && has_command) {
        error_msg(prog, "cannot specify --null (-0) with command");
        print_try_help(prog);
        return exit_code::kInternalError;
    }
    if (chdir_opt && !has_command) {
        error_msg(prog, "must specify command with --chdir (-C)");
        print_try_help(prog);
        return exit_code::kInternalError;
    }

    // Build resulting environment list (preserving order for deterministic output).
    std::vector<std::pair<std::string, std::string>> env_vars;
    if (ignore_env) {
        if (debug) std::println(stderr, "cleaning environ");
    } else {
        env_vars = platform::get_environment();
    }

    auto remove_var = [&](std::string_view name) {
        std::erase_if(env_vars, [name](const auto& kv) { return kv.first == name; });
    };
    auto set_var = [&](std::string_view name, std::string_view val) {
        for (auto& kv : env_vars) {
            if (kv.first == name) {
                kv.second = std::string(val);
                return;
            }
        }
        env_vars.emplace_back(std::string(name), std::string(val));
    };

    // Process -u / --unset in order of appearance.
    for (const auto& opt : parsed->options) {
        if (opt.short_name == 'u' && opt.value) {
            const std::string_view name = *opt.value;
            if (name.empty() || name.find('=') != std::string_view::npos) {
                error_msg(prog, "cannot unset '{}': Invalid argument", name);
                return exit_code::kInternalError;
            }
            if (debug) std::println(stderr, "unset:    {}", name);
            remove_var(name);
        }
    }

    // Apply NAME=VALUE assignments.
    for (const auto& [name, val] : assignments) {
        if (debug) std::println(stderr, "setenv:   {}={}", name, val);
        set_var(name, val);
    }

    // Handle signal manipulation options on POSIX.
#if !defined(_WIN32)
    for (const auto& opt : parsed->options) {
        if (opt.id == kIgnoreSignal || opt.id == kDefaultSignal || opt.id == kBlockSignal) {
            auto sigs = parse_signal_list(opt.value ? std::optional<std::string_view>(*opt.value) : std::nullopt);
            if (!sigs) {
                error_msg(prog, "{}", sigs.error());
                print_try_help(prog);
                return exit_code::kInternalError;
            }
            if (opt.id == kBlockSignal) {
                sigset_t set{};
                sigemptyset(&set);
                for (int s : *sigs) sigaddset(&set, s);
                if (::sigprocmask(SIG_BLOCK, &set, nullptr) != 0) {
                    error_msg(prog, "failed to block signal(s): {}", io::errno_message(errno));
                    return exit_code::kInternalError;
                }
            } else {
                const auto handler = (opt.id == kIgnoreSignal) ? SIG_IGN : SIG_DFL;
                for (int s : *sigs) {
                    if (std::signal(s, handler) == SIG_ERR && opt.value) {
                        error_msg(prog, "failed to set signal action for signal {}: {}", s, io::errno_message(errno));
                        return exit_code::kInternalError;
                    }
                }
            }
        }
    }
    if (parsed->has_id(kListSignalHandling)) {
        list_signal_handling();
    }
#endif

    // If no command, print the resulting environment.
    if (!has_command) {
        std::string buf;
        buf.reserve(io::kBufferSize);
        const char term = null_delim ? '\0' : '\n';
        for (const auto& [k, v] : env_vars) {
            buf.append(k);
            buf.push_back('=');
            buf.append(v);
            buf.push_back(term);
            if (buf.size() >= io::kBufferSize) {
                auto wr = io::write_all(stdout, buf);
                if (!wr) {
                    error_msg(prog, "write error: {}", wr.error());
                    return exit_code::kInternalError;
                }
                buf.clear();
            }
        }
        if (!buf.empty()) {
            auto wr = io::write_all(stdout, buf);
            if (!wr) {
                error_msg(prog, "write error: {}", wr.error());
                return exit_code::kInternalError;
            }
        }
        return exit_code::kSuccess;
    }

    // Change working directory if -C / --chdir was specified.
    if (chdir_opt) {
        if (debug) std::println(stderr, "chdir:    '{}'", *chdir_opt);
        std::error_code ec;
        std::filesystem::current_path(std::filesystem::path(*chdir_opt), ec);
        if (ec) {
            error_msg(prog, "cannot change directory to '{}': {}", *chdir_opt, ec.message());
            return exit_code::kInternalError;
        }
    }

    // Build command argv and custom environment vector.
    std::vector<std::string> cmd_argv(parsed->operands.begin() + static_cast<std::ptrdiff_t>(op_idx),
                                      parsed->operands.end());

    std::vector<std::string> custom_env;
    custom_env.reserve(env_vars.size());
    for (const auto& [k, v] : env_vars) {
        custom_env.push_back(std::format("{}={}", k, v));
    }

    if (debug) {
        std::println(stderr, "executing: {}", cmd_argv[0]);
        for (std::size_t idx = 0; idx < cmd_argv.size(); ++idx) {
            std::println(stderr, "   arg[{}]= '{}'", idx, cmd_argv[idx]);
        }
    }

    auto rc = platform::exec_command(cmd_argv, custom_env);
    if (!rc) {
        error_msg(prog, "{}", rc.error());
        return exec_failure_exit_code(rc.error());
    }
    return *rc;
}
