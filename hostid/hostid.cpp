// ============================================================================
// hostid — print the numeric identifier for the current host (GNU Coreutils)
// ============================================================================
//
// Utility overview:
//   Prints the 32-bit numeric host identifier in 8-character zero-padded
//   lowercase hexadecimal notation (e.g., "007f0101").
//
// Key Modern C++26 concepts demonstrated:
//   - `std::println("{:08x}", ...)` compile-time checked format strings.
//   - `std::array` of `coreutils::args::OptionSpec` for declarative CLI parsing.
//   - `std::expected` error handling with GNU-compliant diagnostics.
//
// Algorithm design:
//   1. Parse `--help` and `--version`, rejecting any unexpected flags or
//      positional operands with exit code 1.
//   2. Query `coreutils::platform::get_hostid()` (POSIX `gethostid(3)` masked
//      to 32 bits, or Win32 volume serial number) and print `{:08x}`.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <print>
#include <string>
#include <string_view>

namespace {

enum OptionId : int {
    kOptHelp = 256,
    kOptVersion,
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]", prog);
    std::println("Print the numeric identifier (in hexadecimal) for the current host.");
    std::println("");
    std::println("      --help     display this help and exit");
    std::println("      --version  output version information and exit");
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);

    const std::string prog = coreutils::args::program_name(argc, argv, "hostid");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;

    static constexpr std::array<OptionSpec, 2> kOptions{{
        {'\0', "help",    ArgRequirement::None, kOptHelp},
        {'\0', "version", ArgRequirement::None, kOptVersion},
    }};

    auto parsed = coreutils::args::parse(argc, argv, kOptions);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->has_id(kOptHelp)) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kOptVersion)) {
        coreutils::print_version("hostid");
        return coreutils::exit_code::kSuccess;
    }

    if (!parsed->operands.empty()) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands.front());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const std::uint32_t id = coreutils::platform::get_hostid();
    std::println("{:08x}", id);

    return coreutils::exit_code::kSuccess;
}
