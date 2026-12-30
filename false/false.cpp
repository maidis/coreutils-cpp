/**
 * @file false.cpp
 * @brief GNU Coreutils `false` — do nothing, unsuccessfully (exit status 1).
 *
 * Key C++26 concepts & idioms:
 *  - `std::string_view` for zero-allocation command-line inspection.
 *  - `std::println` for type-safe formatted output.
 *  - `constexpr` exit status codes from `coreutils::exit_code`.
 *
 * Algorithm & GNU compliance:
 *  - Recognizes `--help` and `--version` ONLY when given as the sole
 *    command-line argument (`argc == 2`), matching GNU Coreutils `src/false.c`.
 *  - Per POSIX and GNU Coreutils semantics, `false` ALWAYS exits with
 *    status 1 (`EXIT_FAILURE`), even after displaying `--help` or `--version`.
 *  - All other arguments are silently ignored.
 */

#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <print>
#include <string_view>

namespace {

void print_help() {
    std::println(
        "Usage: false [ignored command line arguments]\n"
        "  or:  false OPTION\n"
        "Exit with a status code indicating failure.\n"
        "\n"
        "      --help        display this help and exit\n"
        "      --version     output version information and exit\n"
        "\n"
        "NOTE: your shell may have its own version of false, which usually supersedes\n"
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
            return coreutils::exit_code::kFailure;
        }
        if (arg == "--version") {
            coreutils::print_version("false");
            return coreutils::exit_code::kFailure;
        }
    }

    return coreutils::exit_code::kFailure;
}
