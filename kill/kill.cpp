// ============================================================================
// kill — send signals to processes, or list signals (GNU Coreutils drop-in)
//
// Key Modern C++26 concepts used:
//   - std::expected & std::optional for strict PID / signal resolution
//   - std::println / std::format for tabular signal listings and diagnostics
//   - std::ranges & constexpr lookup tables for signal descriptions
//
// Algorithm design:
//   1. Parse kill's specialized CLI grammar supporting:
//        - -s/--signal=SIG and traditional -SIGNAL (e.g., -9, -TERM, -HUP)
//        - -l/--list [SIGNAL...] (mapping numbers >= 128 to exit status signals)
//        - -L / -t / --table [SIGNAL...] (aligned number/name/description table)
//        - -- end-of-options terminator and negative PIDs (process groups)
//   2. In list/table modes, format all known signals or translate each given
//      signal name/number operand.
//   3. In send mode, validate each PID strictly as a signed 64-bit integer and
//      dispatch via coreutils::platform::send_signal, reporting all failures.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <csignal>
#include <cstdint>
#include <optional>
#include <print>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace coreutils;

void print_help(std::string_view prog) {
    std::println("Usage: {} [-s SIGNAL | -SIGNAL] PID...", prog);
    std::println("  or:  {} -l [SIGNAL]...", prog);
    std::println("  or:  {} -t [SIGNAL]...", prog);
    std::println("Send signals to processes, or list signals.\n");
    std::println("Mandatory arguments to long options are mandatory for short options too.");
    std::println("  -s, --signal=SIGNAL, -SIGNAL");
    std::println("                   specify the name or number of the signal to be sent");
    std::println("  -l, --list       list signal names, or convert signal names to/from numbers");
    std::println("  -t, -L, --table  print a table of signal information");
    std::println("      --help       display this help and exit");
    std::println("      --version    output version information and exit\n");
    std::println("SIGNAL may be a signal name like 'HUP', or a signal number like '1',");
    std::println("or the exit status of a process terminated by a signal.");
    std::println("PID is an integer; if negative it identifies a process group.");
}

std::string_view signal_description(std::string_view name) noexcept {
    constexpr std::array<std::pair<std::string_view, std::string_view>, 32> kDesc{{
        {"EXIT", "Exit"},
        {"HUP", "Hangup"},
        {"INT", "Interrupt"},
        {"QUIT", "Quit"},
        {"ILL", "Illegal instruction"},
        {"TRAP", "Trace/breakpoint trap"},
        {"ABRT", "Aborted"},
        {"BUS", "Bus error"},
        {"FPE", "Floating point exception"},
        {"KILL", "Killed"},
        {"USR1", "User defined signal 1"},
        {"SEGV", "Segmentation fault"},
        {"USR2", "User defined signal 2"},
        {"PIPE", "Broken pipe"},
        {"ALRM", "Alarm clock"},
        {"TERM", "Terminated"},
        {"CHLD", "Child exited"},
        {"CONT", "Continued"},
        {"STOP", "Stopped (signal)"},
        {"TSTP", "Stopped"},
        {"TTIN", "Stopped (tty input)"},
        {"TTOU", "Stopped (tty output)"},
        {"URG", "Urgent I/O condition"},
        {"XCPU", "CPU time limit exceeded"},
        {"XFSZ", "File size limit exceeded"},
        {"VTALRM", "Virtual timer expired"},
        {"PROF", "Profiling timer expired"},
        {"WINCH", "Window changed"},
        {"IO", "I/O possible"},
        {"SYS", "Bad system call"},
        {"PWR", "Power failure"},
        {"STKFLT", "Stack fault"},
    }};
    for (const auto& [k, v] : kDesc) {
        if (k == name) return v;
    }
    return "Signal";
}

bool is_all_digits(std::string_view s) noexcept {
    return !s.empty() && std::ranges::all_of(s, [](unsigned char c) { return std::isdigit(c); });
}

int run_list_mode(std::string_view prog, const std::vector<std::string>& operands, bool table_mode) {
    const auto all_sigs = platform::all_signals();

    auto print_table_row = [](int num, std::string_view name) {
        std::println("{:2d} {:<7} {}", num, name, signal_description(name));
    };

    if (operands.empty()) {
        if (table_mode) {
            for (const auto& [num, name] : all_sigs) {
                print_table_row(num, name);
            }
        } else {
            std::string line;
            for (std::size_t i = 0; i < all_sigs.size(); ++i) {
                if (i > 0) line.push_back(' ');
                line.append(all_sigs[i].second);
            }
            std::println("{}", line);
        }
        return exit_code::kSuccess;
    }

    int status = exit_code::kSuccess;
    for (const auto& arg : operands) {
        if (is_all_digits(arg)) {
            auto n = parse::parse_int64(arg);
            if (!n || *n < 0 || *n > 1024) {
                error_msg(prog, "{}: invalid signal", arg);
                status = exit_code::kFailure;
                continue;
            }
            int sig = static_cast<int>(*n);
            // GNU kill -l maps exit status >= 128 to (status - 128) (e.g., 137 -> KILL).
            if (sig >= 128) sig -= 128;
            auto name = platform::signal_to_name(sig);
            if (!name) {
                error_msg(prog, "{}: invalid signal", arg);
                status = exit_code::kFailure;
                continue;
            }
            if (table_mode) {
                print_table_row(sig, *name);
            } else {
                std::println("{}", *name);
            }
        } else {
            auto sig = platform::signal_from_name(arg);
            if (!sig) {
                error_msg(prog, "{}: invalid signal", arg);
                status = exit_code::kFailure;
                continue;
            }
            if (table_mode) {
                auto name = platform::signal_to_name(*sig);
                print_table_row(*sig, name.value_or(std::string_view(arg)));
            } else {
                std::println("{}", *sig);
            }
        }
    }
    return status;
}

} // namespace

int main(int argc, char* argv[]) {
    io::init_stdio(false, false);
    const std::string prog = args::program_name(argc, argv, "kill");

    bool list_mode = false;
    bool table_mode = false;
    std::optional<int> chosen_signal;
    std::vector<std::string> operands;
    bool end_of_options = false;

    auto set_signal = [&](std::string_view spec) -> bool {
        if (chosen_signal.has_value()) {
            error_msg(prog, "{}: multiple signals specified", spec);
            return false;
        }
        auto sig = platform::signal_from_name(spec);
        if (!sig || *sig < 0) {
            error_msg(prog, "{}: invalid signal", spec);
            return false;
        }
        chosen_signal = *sig;
        return true;
    };

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];

        if (end_of_options) {
            operands.emplace_back(arg);
            continue;
        }

        if (arg == "--") {
            end_of_options = true;
            continue;
        }

        if (arg == "--help") {
            print_help(prog);
            return exit_code::kSuccess;
        }
        if (arg == "--version") {
            print_version("kill");
            return exit_code::kSuccess;
        }

        // If we already saw a non-option operand, remaining args are operands (including negative PIDs).
        if (!operands.empty()) {
            operands.emplace_back(arg);
            continue;
        }

        if (arg.size() < 2 || arg[0] != '-') {
            operands.emplace_back(arg);
            continue;
        }

        // Long options: --signal, --list, --table
        if (arg.starts_with("--")) {
            const std::string_view body = arg.substr(2);
            const std::size_t eq = body.find('=');
            const std::string_view name = (eq == std::string_view::npos) ? body : body.substr(0, eq);

            if (name == "list" || (!name.empty() && std::string_view("list").starts_with(name))) {
                if (eq != std::string_view::npos) {
                    error_msg(prog, "option '--list' doesn't allow an argument");
                    print_try_help(prog);
                    return exit_code::kFailure;
                }
                list_mode = true;
                continue;
            }
            if (name == "table" || (!name.empty() && std::string_view("table").starts_with(name))) {
                if (eq != std::string_view::npos) {
                    error_msg(prog, "option '--table' doesn't allow an argument");
                    print_try_help(prog);
                    return exit_code::kFailure;
                }
                table_mode = true;
                continue;
            }
            if (name == "signal" || (!name.empty() && std::string_view("signal").starts_with(name))) {
                std::string_view val;
                if (eq != std::string_view::npos) {
                    val = body.substr(eq + 1);
                } else if (i + 1 < argc) {
                    val = argv[++i];
                } else {
                    error_msg(prog, "option '--signal' requires an argument");
                    print_try_help(prog);
                    return exit_code::kFailure;
                }
                if (!set_signal(val)) return exit_code::kFailure;
                continue;
            }

            error_msg(prog, "unrecognized option '{}'", arg);
            print_try_help(prog);
            return exit_code::kFailure;
        }

        // Short options & -SIGNAL forms.
        const std::string_view body = arg.substr(1);

        // Once a signal has been specified, a negative integer like -1234 is a process-group PID.
        if (chosen_signal.has_value() && is_all_digits(body)) {
            operands.emplace_back(arg);
            continue;
        }

        if (body == "l") {
            list_mode = true;
            continue;
        }
        if (body == "L" || body == "t") {
            table_mode = true;
            continue;
        }
        if (body == "s") {
            if (i + 1 >= argc) {
                error_msg(prog, "option requires an argument -- 's'");
                print_try_help(prog);
                return exit_code::kFailure;
            }
            if (!set_signal(argv[++i])) return exit_code::kFailure;
            continue;
        }
        if (body.size() > 1 && body[0] == 's') {
            // Check whether it is -sSIG or a signal name starting with 'S' (e.g., -STOP, -SEGV, -SYS, -SIG*).
            if (auto sig = platform::signal_from_name(body); sig.has_value()) {
                if (!set_signal(body)) return exit_code::kFailure;
            } else {
                if (!set_signal(body.substr(1))) return exit_code::kFailure;
            }
            continue;
        }

        // Numeric -9, -15, -0 or symbolic -TERM, -HUP, -SIGTERM, etc.
        if (is_all_digits(body) || platform::signal_from_name(body).has_value()) {
            if (!set_signal(body)) return exit_code::kFailure;
            continue;
        }

        error_msg(prog, "invalid option -- '{}'", body);
        print_try_help(prog);
        return exit_code::kFailure;
    }

    if ((list_mode || table_mode) && chosen_signal.has_value()) {
        error_msg(prog, "cannot combine signal with -l or -t");
        print_try_help(prog);
        return exit_code::kFailure;
    }

    if (list_mode || table_mode) {
        return run_list_mode(prog, operands, table_mode);
    }

    if (operands.empty()) {
        error_msg(prog, "not enough arguments");
        print_try_help(prog);
        return exit_code::kFailure;
    }

    const int sig = chosen_signal.value_or(SIGTERM);
    int exit_status = exit_code::kSuccess;

    for (const auto& pid_str : operands) {
        auto pid = parse::parse_int64(pid_str);
        if (!pid) {
            error_msg(prog, "{}: arguments must be process or job IDs", pid_str);
            exit_status = exit_code::kFailure;
            continue;
        }
        auto res = platform::send_signal(*pid, sig);
        if (!res) {
            error_msg(prog, "{}", res.error());
            exit_status = exit_code::kFailure;
        }
    }

    return exit_status;
}
