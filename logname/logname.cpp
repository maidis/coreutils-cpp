/**
 * @file logname.cpp
 * @brief GNU Coreutils `logname` — print user's login name.
 *
 * Key C++26 concepts & idioms:
 *  - Declarative CLI option parsing via `coreutils::args::parse` and `std::expected`.
 *  - `std::optional` handling for `coreutils::platform::current_login_name()`.
 *  - `std::println` for concise, type-safe output.
 *
 * Algorithm & GNU compliance:
 *  - Supports `--help` and `--version`; rejects any unknown option or extra
 *    positional operand with a diagnostic to `stderr` and exit status 1.
 *  - Queries the controlling session login name (`getlogin()` / `$LOGNAME` on
 *    POSIX, `GetUserNameA` on Windows). If unavailable, prints `"no login name"`
 *    to `stderr` and exits with status 1.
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
        "Usage: {} [OPTION]\n"
        "Print the user's login name.\n"
        "\n"
        "      --help        display this help and exit\n"
        "      --version     output version information and exit",
        prog);
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "logname");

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
        coreutils::print_version("logname");
        return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                        : coreutils::exit_code::kFailure;
    }

    if (!parsed->operands.empty()) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands.front());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const auto login = coreutils::platform::current_login_name();
    if (!login || login->empty()) {
        coreutils::error_msg(prog, "no login name");
        return coreutils::exit_code::kFailure;
    }

    std::println("{}", *login);
    return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                    : coreutils::exit_code::kFailure;
}
