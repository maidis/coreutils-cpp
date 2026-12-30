/**
 * @file whoami.cpp
 * @brief GNU Coreutils `whoami` — print effective user name.
 *
 * Key C++26 concepts & idioms:
 *  - Declarative CLI option parsing with `coreutils::args::parse` and `std::expected`.
 *  - Cross-platform effective user resolution via `coreutils::platform::current_username()`.
 *  - `std::println` for clean formatted output.
 *
 * Algorithm & GNU compliance:
 *  - Supports `--help` and `--version`; rejects any unknown option or extra
 *    positional operand with a diagnostic to `stderr` and exit status 1.
 *  - Queries the effective user identity (equivalent to `id -un` on POSIX, and
 *    `GetUserNameA` on Windows) and prints it followed by a newline.
 */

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

enum OptId : int {
    kOptHelp = 256,
    kOptVersion,
};

constexpr std::array<coreutils::args::OptionSpec, 2> kOptions{{
    {'\0', "help",    coreutils::args::ArgRequirement::None, kOptHelp},
    {'\0', "version", coreutils::args::ArgRequirement::None, kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println(
        "Usage: {} [OPTION]...\n"
        "Print the user name associated with the current effective user ID.\n"
        "Same as id -un.\n"
        "\n"
        "      --help        display this help and exit\n"
        "      --version     output version information and exit",
        prog);
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "whoami");

    const auto parsed = coreutils::args::parse(argc, argv, kOptions);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->has_id(kOptHelp)) {
        print_help(prog);
        return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                        : coreutils::exit_code::kFailure;
    }
    if (parsed->has_id(kOptVersion)) {
        coreutils::print_version("whoami");
        return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                        : coreutils::exit_code::kFailure;
    }

    if (!parsed->operands.empty()) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands.front());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const std::string username = coreutils::platform::current_username();
    if (username.empty()) {
        coreutils::error_msg(prog, "cannot find name for user ID {}", coreutils::platform::current_euid());
        return coreutils::exit_code::kFailure;
    }

    std::println("{}", username);
    return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                    : coreutils::exit_code::kFailure;
}
