// ============================================================================
// timeout — run a command with a time limit (GNU Coreutils drop-in)
//
// Key Modern C++26 concepts used:
//   - std::chrono steady_clock for monotonic, drift-free timeout tracking
//   - std::expected for clean parsing & process launch error handling
//   - std::println / std::format for GNU-compliant verbose & error diagnostics
//   - constexpr option tables with stop_at_first_operand=true
//
// Algorithm design:
//   1. Parse timeout flags (--preserve-status, --foreground, -k/--kill-after,
//      -s/--signal, -v/--verbose) stopping at the first operand (DURATION).
//   2. Validate DURATION, optional kill-after duration, and signal name/number
//      (returning exit code 125 on any timeout-level configuration error).
//   3. On POSIX, fork COMMAND (placing it in its own process group unless
//      --foreground is given) and monitor it with steady_clock:
//        - Emit -v diagnostics and deliver the configured signal on expiration.
//        - If -k/--kill-after is active and the child survives, deliver SIGKILL.
//        - Forward external termination signals to the managed process/group.
//      On Windows, delegate to coreutils::platform::run_with_timeout.
//   4. Return 124 on timeout (unless --preserve-status is set, or 137 when
//      SIGKILL terminated the command), 126/127 on exec failure, or COMMAND's
//      exit status otherwise.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <print>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if !defined(_WIN32)
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using namespace coreutils;

enum OptId : int {
    kHelp = 1000,
    kVersion,
    kPreserveStatus,
    kForeground,
};

constexpr std::array<args::OptionSpec, 7> kOptions{{
    {'\0', "preserve-status", args::ArgRequirement::None, kPreserveStatus},
    {'\0', "foreground", args::ArgRequirement::None, kForeground},
    {'k', "kill-after", args::ArgRequirement::Required, 'k'},
    {'s', "signal", args::ArgRequirement::Required, 's'},
    {'v', "verbose", args::ArgRequirement::None, 'v'},
    {'\0', "help", args::ArgRequirement::None, kHelp},
    {'\0', "version", args::ArgRequirement::None, kVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION] DURATION COMMAND [ARG]...", prog);
    std::println("  or:  {} [OPTION]", prog);
    std::println("Start COMMAND, and kill it if still running after DURATION.\n");
    std::println("Mandatory arguments to long options are mandatory for short options too.");
    std::println("      --preserve-status  exit with the same status as COMMAND, even when the");
    std::println("                           command times out");
    std::println("      --foreground       when not running timeout directly from a shell prompt,");
    std::println("                           allow COMMAND to read from the TTY and get TTY signals;");
    std::println("                           in this mode, children of COMMAND will not be timed out");
    std::println("  -k, --kill-after=DURATION");
    std::println("                         also send a KILL signal if COMMAND is still running");
    std::println("                           this long after the initial signal was sent");
    std::println("  -s, --signal=SIGNAL    specify the signal to be sent on timeout;");
    std::println("                           SIGNAL may be a name like 'HUP' or a number;");
    std::println("                           see 'kill -l' for a list of signals");
    std::println("  -v, --verbose          diagnose to stderr any signal sent upon timeout");
    std::println("      --help             display this help and exit");
    std::println("      --version          output version information and exit\n");
    std::println("DURATION is a floating point number with an optional suffix:");
    std::println("'s' for seconds (the default), 'm' for minutes, 'h' for hours or 'd' for days.");
    std::println("A duration of 0 disables the associated timeout.");
}

std::string format_signal_name(int sig) {
    if (auto name = platform::signal_to_name(sig)) {
        return std::string(*name);
    }
    return std::to_string(sig);
}

#if !defined(_WIN32)
volatile std::sig_atomic_t g_received_signal = 0;

void forward_signal_handler(int sig) noexcept {
    g_received_signal = sig;
}

void install_signal_forwarders(int term_signal) noexcept {
    struct sigaction sa{};
    sa.sa_handler = forward_signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;

    const std::array<int, 5> to_catch = {SIGINT, SIGTERM, SIGHUP, SIGQUIT, term_signal};
    for (int s : to_catch) {
        if (s > 0 && s != SIGKILL && s != SIGSTOP) {
            ::sigaction(s, &sa, nullptr);
        }
    }
}

int run_posix_timeout(std::string_view prog,
                      const std::vector<std::string>& cmd,
                      double timeout_sec,
                      int term_signal,
                      double kill_after_sec,
                      bool foreground,
                      bool preserve_status,
                      bool verbose) {
    g_received_signal = 0;
    install_signal_forwarders(term_signal);

    // Ignore SIGTTIN/SIGTTOU in timeout when managing a background process group.
    if (!foreground) {
        std::signal(SIGTTIN, SIG_IGN);
        std::signal(SIGTTOU, SIG_IGN);
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        error_msg(prog, "fork system call failed: {}", io::errno_message(errno));
        return exit_code::kInternalError;
    }

    if (pid == 0) {
        // Restore default signal dispositions in child before exec.
        std::signal(SIGINT, SIG_DFL);
        std::signal(SIGTERM, SIG_DFL);
        std::signal(SIGHUP, SIG_DFL);
        std::signal(SIGQUIT, SIG_DFL);
        std::signal(SIGTTIN, SIG_DFL);
        std::signal(SIGTTOU, SIG_DFL);
        if (term_signal > 0 && term_signal != SIGKILL && term_signal != SIGSTOP) {
            std::signal(term_signal, SIG_DFL);
        }

        if (!foreground) {
            ::setpgid(0, 0);
        }

        std::vector<char*> c_argv;
        c_argv.reserve(cmd.size() + 1);
        for (const auto& a : cmd) c_argv.push_back(const_cast<char*>(a.c_str()));
        c_argv.push_back(nullptr);

        ::execvp(c_argv[0], c_argv.data());
        const int err = errno;
        error_msg(prog, "failed to run command '{}': {}", cmd[0], io::errno_message(err));
        ::_exit(err == ENOENT ? exit_code::kNotFound : exit_code::kCannotInvoke);
    }

    if (!foreground) {
        // Ensure child process group is established without racing exec.
        ::setpgid(pid, pid);
    }

    auto send_to_target = [&](int sig) {
        const pid_t target = foreground ? pid : -pid;
        ::kill(target, sig);
        // If sending a non-KILL/non-CONT signal, also send SIGCONT so stopped children receive it.
        if (sig != SIGKILL && sig != SIGCONT && sig != SIGSTOP) {
            ::kill(target, SIGCONT);
        }
    };

    const auto start = std::chrono::steady_clock::now();
    const bool has_timeout = timeout_sec > 0.0 && !std::isinf(timeout_sec);
    const bool has_kill_after = kill_after_sec > 0.0 && !std::isinf(kill_after_sec);

    bool timed_out = false;
    bool sent_term = false;
    bool sent_kill = false;
    auto term_sent_at = start;

    int child_exit_code = 0;
    int terminating_sig = 0;

    for (;;) {
        // Forward any external signal received by timeout itself.
        if (const int ext_sig = static_cast<int>(g_received_signal); ext_sig != 0) {
            g_received_signal = 0;
            if (verbose) {
                error_msg(prog, "sending signal {} to command '{}'", format_signal_name(ext_sig), cmd[0]);
            }
            send_to_target(ext_sig);
        }

        int status = 0;
        const pid_t w = ::waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            if (WIFEXITED(status)) {
                child_exit_code = WEXITSTATUS(status);
            } else if (WIFSIGNALED(status)) {
                terminating_sig = WTERMSIG(status);
                child_exit_code = 128 + terminating_sig;
            }
            break;
        }
        if (w < 0 && errno != EINTR) {
            error_msg(prog, "error waiting for command: {}", io::errno_message(errno));
            return exit_code::kInternalError;
        }

        const auto now = std::chrono::steady_clock::now();
        const double elapsed = std::chrono::duration<double>(now - start).count();

        if (has_timeout && !sent_term && elapsed >= timeout_sec) {
            timed_out = true;
            sent_term = true;
            term_sent_at = now;
            if (term_signal == SIGKILL) sent_kill = true;
            if (verbose) {
                error_msg(prog, "sending signal {} to command '{}'", format_signal_name(term_signal), cmd[0]);
            }
            send_to_target(term_signal);
        } else if (sent_term && !sent_kill && has_kill_after) {
            const double since_term = std::chrono::duration<double>(now - term_sent_at).count();
            if (since_term >= kill_after_sec) {
                sent_kill = true;
                if (verbose) {
                    error_msg(prog, "sending signal KILL to command '{}'", cmd[0]);
                }
                send_to_target(SIGKILL);
            }
        }

        // Compute tight bounded sleep (max 2ms) so short timeouts stay crisp without spinning CPU.
        auto wait_slice = std::chrono::milliseconds(2);
        if (has_timeout && !sent_term) {
            const double rem = timeout_sec - elapsed;
            if (rem > 0.0 && rem < 0.002) {
                wait_slice = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::duration<double>(rem));
                if (wait_slice.count() == 0) {
                    std::this_thread::sleep_for(std::chrono::microseconds(200));
                    continue;
                }
            }
        }
        std::this_thread::sleep_for(wait_slice);
    }

    if (timed_out) {
        if (preserve_status) {
            return child_exit_code;
        }
        if (sent_kill && terminating_sig == SIGKILL) {
            return 128 + SIGKILL; // 137
        }
        return exit_code::kTimeout; // 124
    }

    return child_exit_code;
}
#endif

} // namespace

int main(int argc, char* argv[]) {
    io::init_stdio(false, false);
    const std::string prog = args::program_name(argc, argv, "timeout");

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
        print_version("timeout");
        return exit_code::kSuccess;
    }

    const bool preserve_status = parsed->has_id(kPreserveStatus);
    const bool foreground = parsed->has_id(kForeground);
    const bool verbose = parsed->has('v');

    int term_signal = SIGTERM;
    if (auto sig_str = parsed->last_value('s')) {
        auto sig = platform::signal_from_name(*sig_str);
        if (!sig || *sig < 0) {
            error_msg(prog, "'{}': invalid signal", *sig_str);
            print_try_help(prog);
            return exit_code::kInternalError;
        }
        term_signal = *sig;
    }

    double kill_after_sec = 0.0;
    if (auto ka_str = parsed->last_value('k')) {
        auto dur = parse::parse_duration_seconds(*ka_str);
        if (!dur) {
            error_msg(prog, "{}", dur.error());
            print_try_help(prog);
            return exit_code::kInternalError;
        }
        kill_after_sec = *dur;
    }

    if (parsed->operands.size() < 2) {
        error_msg(prog, "missing operand");
        print_try_help(prog);
        return exit_code::kInternalError;
    }

    auto duration = parse::parse_duration_seconds(parsed->operands[0]);
    if (!duration) {
        error_msg(prog, "{}", duration.error());
        print_try_help(prog);
        return exit_code::kInternalError;
    }

    std::vector<std::string> cmd(parsed->operands.begin() + 1, parsed->operands.end());

#if !defined(_WIN32)
    return run_posix_timeout(prog, cmd, *duration, term_signal, kill_after_sec,
                             foreground, preserve_status, verbose);
#else
    const double eff_timeout = std::isinf(*duration) ? 0.0 : *duration;
    const double eff_kill_after = std::isinf(kill_after_sec) ? 0.0 : kill_after_sec;
    auto res = platform::run_with_timeout(cmd, eff_timeout, term_signal, eff_kill_after, foreground);
    if (!res) {
        error_msg(prog, "{}", res.error());
        return exit_code::kNotFound;
    }
    if (res->timed_out) {
        if (verbose) {
            error_msg(prog, "sending signal {} to command '{}'", format_signal_name(term_signal), cmd[0]);
        }
        return preserve_status ? res->exit_code : exit_code::kTimeout;
    }
    return res->exit_code;
#endif
}
