// ============================================================================
// tty — print the file name of the terminal connected to standard input
// ============================================================================
//
// Utility overview:
//   Checks whether file descriptor 0 (standard input) refers to a terminal
//   device and prints its device path (e.g., `/dev/ttys001`, `/dev/pts/0`, or
//   `CON` on Windows), or `"not a tty"` otherwise. Supports `-s/--silent/--quiet`
//   to suppress output and communicate purely via exit status.
//
// Key Modern C++26 concepts demonstrated:
//   - Scoped POSIX/GNU exit-code constants (0 = tty, 1 = non-tty, 2 = CLI
//     usage error, 3 = write error).
//   - `std::optional` handling of `coreutils::platform::tty_name(0)`.
//   - Explicit `std::fflush` / `std::ferror` checking for write-error status.
//
// Algorithm design:
//   1. Parse `-s/--silent/--quiet`, `--help`, and `--version`. Any CLI error
//      or extra operand exits with status 2 (`kMisuse`) per POSIX/GNU `tty`.
//   2. Query `coreutils::platform::is_tty(0)`.
//   3. If silent mode is enabled, immediately return 0 (tty) or 1 (not a tty).
//   4. Otherwise print `tty_name(0)` (or `"not a tty"`), flush stdout, verify
//      no write error occurred (exit 3 on write failure), and return 0 or 1.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cstdio>
#include <print>
#include <string>
#include <string_view>

namespace {

inline constexpr int kExitTty        = 0;
inline constexpr int kExitNotTty     = 1;
inline constexpr int kExitCliError   = 2;
inline constexpr int kExitWriteError = 3;

enum OptionId : int {
    kOptHelp = 256,
    kOptVersion,
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]...", prog);
    std::println("Print the file name of the terminal connected to standard input.");
    std::println("");
    std::println("  -s, --silent, --quiet   print nothing, only return an exit status");
    std::println("      --help              display this help and exit");
    std::println("      --version           output version information and exit");
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);

    const std::string prog = coreutils::args::program_name(argc, argv, "tty");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;

    static constexpr std::array<OptionSpec, 4> kOptions{{
        {'s', "silent",   ArgRequirement::None, 's'},
        {'\0', "quiet",   ArgRequirement::None, 's'},
        {'\0', "help",    ArgRequirement::None, kOptHelp},
        {'\0', "version", ArgRequirement::None, kOptVersion},
    }};

    auto parsed = coreutils::args::parse(argc, argv, kOptions);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return kExitCliError;
    }

    if (parsed->has_id(kOptHelp)) {
        print_help(prog);
        return kExitTty;
    }
    if (parsed->has_id(kOptVersion)) {
        coreutils::print_version("tty");
        return kExitTty;
    }

    if (!parsed->operands.empty()) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands.front());
        coreutils::print_try_help(prog);
        return kExitCliError;
    }

    const bool silent = parsed->has_id('s');
    const bool stdin_is_tty = coreutils::platform::is_tty(0);

    if (silent) {
        return stdin_is_tty ? kExitTty : kExitNotTty;
    }

    int exit_status = kExitNotTty;
    if (stdin_is_tty) {
        if (auto name = coreutils::platform::tty_name(0)) {
            std::println("{}", *name);
            exit_status = kExitTty;
        } else {
            std::println("not a tty");
            exit_status = kExitNotTty;
        }
    } else {
        std::println("not a tty");
        exit_status = kExitNotTty;
    }

    if (std::fflush(stdout) != 0 || std::ferror(stdout) != 0) {
        coreutils::error_msg(prog, "write error");
        return kExitWriteError;
    }

    return exit_status;
}
