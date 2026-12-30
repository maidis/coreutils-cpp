/**
 * @file true.cpp
 * @brief GNU Coreutils `true` — do nothing, successfully (exit status 0).
 *
 * Key C++26 concepts & idioms:
 *  - `std::string_view` for zero-allocation command-line inspection.
 *  - `std::println` for type-safe formatted output.
 *  - `constexpr` exit status codes from `coreutils::exit_code`.
 *
 * Algorithm & GNU compliance:
 *  - Recognizes `--help` and `--version` ONLY when given as the sole
 *    command-line argument (`argc == 2`), matching GNU Coreutils `src/true.c`.
 *  - Ignores all other arguments (including multiple flags or invalid options)
 *    and exits immediately with status 0 (`EXIT_SUCCESS`).
 */

#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <cstdio>
#include <print>
#include <string_view>

namespace {

void print_help() {
    std::println(
        "Usage: true [ignored command line arguments]\n"
        "  or:  true OPTION\n"
        "Exit with a status code indicating success.\n"
        "\n"
        "      --help        display this help and exit\n"
        "      --version     output version information and exit\n"
        "\n"
        "NOTE: your shell may have its own version of true, which usually supersedes\n"
        "the version described here.  Please refer to your shell's documentation\n"
        "for details about the options it supports.");
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();

    if (argc == 2) {
        const std::string_view arg(argv[1]);
        if (arg == "--help") {
            print_help();
            return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                            : coreutils::exit_code::kFailure;
        }
        if (arg == "--version") {
            coreutils::print_version("true");
            return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                            : coreutils::exit_code::kFailure;
        }
    }

    return coreutils::exit_code::kSuccess;
}
