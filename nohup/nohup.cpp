// ============================================================================
// nohup — run a command immune to hangups, with output to a non-tty (GNU drop-in)
//
// Key Modern C++26 concepts used:
//   - std::expected for clean SIGHUP/exec error handling
//   - std::println / std::format for GNU-exact terminal redirection notices
//   - RAII file-descriptor guard for saved stderr across redirection
//   - constexpr option specs with stop_at_first_operand=true
//
// Algorithm design:
//   1. Parse --help / --version with stop_at_first_operand=true; exit 125 on
//      missing operand or invalid option.
//   2. Probe TTY status of stdin (0), stdout (1), and stderr (2) before any
//      descriptor redirection.
//   3. Ignore SIGHUP via coreutils::platform::ignore_sighup().
//   4. Redirect stdin from /dev/null (or NUL on Windows) if stdin is a TTY.
//   5. If stdout is a TTY (or closed), open nohup.out (falling back to
//      $HOME/nohup.out with mode 0600 on POSIX) for append and dup onto fd 1.
//   6. Emit the standard GNU redirection notice to stderr, then if stderr is a
//      TTY, save a CLOEXEC duplicate of original stderr (for exec error output)
//      and dup stdout onto fd 2.
//   7. Exec COMMAND via coreutils::platform::exec_command, reporting failures
//      to the saved stderr with exit code 127 (ENOENT) or 126 (cannot invoke).
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <format>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

using namespace coreutils;

enum OptId : int {
    kHelp = 1000,
    kVersion,
};

constexpr std::array<args::OptionSpec, 2> kOptions{{
    {'\0', "help", args::ArgRequirement::None, kHelp},
    {'\0', "version", args::ArgRequirement::None, kVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} COMMAND [ARG]...", prog);
    std::println("  or:  {} OPTION", prog);
    std::println("Run COMMAND, ignoring hangup signals.\n");
    std::println("      --help     display this help and exit");
    std::println("      --version  output version information and exit\n");
    std::println("If standard input is a terminal, redirect it from an unreadable file.");
    std::println("If standard output is a terminal, append output to 'nohup.out' if possible,");
    std::println("'$HOME/nohup.out' otherwise.");
    std::println("If standard error is a terminal, redirect it to standard output.");
    std::println("To save output to FILE, use '{} COMMAND > FILE'.", prog);
}

struct FdGuard {
    int fd = -1;
    ~FdGuard() {
        if (fd >= 0) {
#if defined(_WIN32)
            _close(fd);
#else
            ::close(fd);
#endif
        }
    }
    FdGuard(const FdGuard&) = delete;
    FdGuard& operator=(const FdGuard&) = delete;
    explicit FdGuard(int f = -1) noexcept : fd(f) {}
};

int open_append_nohup(const std::filesystem::path& p) noexcept {
#if defined(_WIN32)
    return _wopen(p.wstring().c_str(), _O_WRONLY | _O_CREAT | _O_APPEND, _S_IREAD | _S_IWRITE);
#else
    return ::open(p.c_str(), O_WRONLY | O_CREAT | O_APPEND, static_cast<mode_t>(0600));
#endif
}

int open_dev_null() noexcept {
#if defined(_WIN32)
    return _open("NUL", _O_RDONLY);
#else
    return ::open("/dev/null", O_RDONLY);
#endif
}

bool dup_to_fd(int src_fd, int dst_fd) noexcept {
#if defined(_WIN32)
    return _dup2(src_fd, dst_fd) != -1;
#else
    return ::dup2(src_fd, dst_fd) != -1;
#endif
}

int dup_cloexec(int src_fd) noexcept {
#if defined(_WIN32)
    return _dup(src_fd);
#elif defined(F_DUPFD_CLOEXEC)
    return ::fcntl(src_fd, F_DUPFD_CLOEXEC, 3);
#else
    const int d = ::dup(src_fd);
    if (d >= 0) ::fcntl(d, F_SETFD, FD_CLOEXEC);
    return d;
#endif
}

void write_saved_error(int saved_stderr_fd, std::string_view prog, std::string_view msg) {
    const std::string line = std::format("{}: {}\n", prog, msg);
    if (saved_stderr_fd >= 0) {
#if defined(_WIN32)
        (void)_write(saved_stderr_fd, line.data(), static_cast<unsigned int>(line.size()));
#else
        const auto written = ::write(saved_stderr_fd, line.data(), line.size());
        (void)written;
#endif
    } else {
        std::print(stderr, "{}", line);
    }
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
    const std::string prog = args::program_name(argc, argv, "nohup");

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
        print_version("nohup");
        return exit_code::kSuccess;
    }

    if (parsed->operands.empty()) {
        error_msg(prog, "missing operand");
        print_try_help(prog);
        return exit_code::kInternalError;
    }

    const bool ignoring_input = platform::is_tty(0);
    const bool stdout_is_tty = platform::is_tty(1);
    const bool stderr_is_tty = platform::is_tty(2);

#if !defined(_WIN32)
    const bool stdout_is_closed = (!stdout_is_tty && ::fcntl(1, F_GETFD) == -1 && errno == EBADF);
#else
    const bool stdout_is_closed = false;
#endif
    const bool redirecting_stdout = stdout_is_tty || (stdout_is_closed && stderr_is_tty);

    if (auto res = platform::ignore_sighup(); !res) {
        error_msg(prog, "{}", res.error());
        return exit_code::kInternalError;
    }

    // Redirect stdin from /dev/null (or NUL) if attached to a terminal.
    if (ignoring_input) {
        FdGuard null_fd(open_dev_null());
        if (null_fd.fd < 0) {
            error_msg(prog, "failed to render standard input unusable: {}", io::errno_message(errno));
            return exit_code::kInternalError;
        }
        if (!dup_to_fd(null_fd.fd, 0)) {
            error_msg(prog, "failed to redirect standard input: {}", io::errno_message(errno));
            return exit_code::kInternalError;
        }
    }

    // Redirect stdout to nohup.out (or $HOME/nohup.out) if stdout is a terminal.
    std::string chosen_output_path;
    if (redirecting_stdout) {
        std::filesystem::path local_out("nohup.out");
        FdGuard out_fd(open_append_nohup(local_out));
        int first_err = errno;

        if (out_fd.fd >= 0) {
            chosen_output_path = local_out.string();
        } else {
            auto home = platform::get_env_var("HOME");
#if defined(_WIN32)
            if (!home) home = platform::get_env_var("USERPROFILE");
#endif
            if (home && !home->empty()) {
                std::filesystem::path home_out = std::filesystem::path(*home) / "nohup.out";
                out_fd.fd = open_append_nohup(home_out);
                if (out_fd.fd >= 0) {
                    chosen_output_path = home_out.string();
                } else {
                    const int second_err = errno;
                    error_msg(prog, "failed to open '{}': {}", local_out.string(), io::errno_message(first_err));
                    error_msg(prog, "failed to open '{}': {}", home_out.string(), io::errno_message(second_err));
                    return exit_code::kInternalError;
                }
            } else {
                error_msg(prog, "failed to open '{}': {}", local_out.string(), io::errno_message(first_err));
                return exit_code::kInternalError;
            }
        }

        if (!dup_to_fd(out_fd.fd, 1)) {
            error_msg(prog, "failed to redirect standard output: {}", io::errno_message(errno));
            return exit_code::kInternalError;
        }

        if (ignoring_input) {
            error_msg(prog, "ignoring input and appending output to '{}'", chosen_output_path);
        } else {
            error_msg(prog, "appending output to '{}'", chosen_output_path);
        }
    } else if (ignoring_input) {
        if (stderr_is_tty) {
            error_msg(prog, "ignoring input and redirecting stderr to stdout");
        } else {
            error_msg(prog, "ignoring input");
        }
    } else if (stderr_is_tty) {
        error_msg(prog, "redirecting stderr to stdout");
    }

    // Flush diagnostics before redirecting stderr.
    std::fflush(stderr);

    FdGuard saved_stderr;
    if (stderr_is_tty) {
        saved_stderr.fd = dup_cloexec(2);
        if (!dup_to_fd(1, 2)) {
            write_saved_error(saved_stderr.fd, prog,
                              std::format("failed to redirect standard error: {}", io::errno_message(errno)));
            return exit_code::kInternalError;
        }
    }

    auto exec_res = platform::exec_command(parsed->operands);
    if (!exec_res) {
        write_saved_error(saved_stderr.fd, prog, std::format("failed to run command {}", exec_res.error()));
        return exec_failure_exit_code(exec_res.error());
    }
    return *exec_res;
}
