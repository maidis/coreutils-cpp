// link - call the link function to create a hard link to a file
//
// Modern C++26 concepts used:
//   - std::println / std::expected for structured diagnostics and error handling
//   - constexpr std::array<OptionSpec> declarative CLI specification
//   - std::filesystem::path with cross-platform coreutils::platform::create_hard_link
//
// Algorithm design:
//   Validates that exactly two positional operands (FILE1 and FILE2) are provided
//   (after processing --help, --version, and --), then invokes the OS hard-link
//   primitive directly via coreutils::platform::create_hard_link.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <filesystem>
#include <print>
#include <string_view>

namespace {

using coreutils::args::ArgRequirement;
using coreutils::args::OptionSpec;

enum OptId : int {
    kOptHelp = 256,
    kOptVersion,
};

constexpr std::array<OptionSpec, 2> kOptions{{
    {'\0', "help", ArgRequirement::None, kOptHelp},
    {'\0', "version", ArgRequirement::None, kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} FILE1 FILE2", prog);
    std::println("  or:  {} OPTION", prog);
    std::println("Call the link function to create a link named FILE2 to an existing FILE1.");
    std::println("");
    std::println("      --help        display this help and exit");
    std::println("      --version     output version information and exit");
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "link");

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
        coreutils::print_version("link");
        return coreutils::exit_code::kSuccess;
    }

    const auto& operands = parsed->operands;
    if (operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (operands.size() == 1) {
        coreutils::error_msg(prog, "missing operand after '{}'", operands[0]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (operands.size() > 2) {
        coreutils::error_msg(prog, "extra operand '{}'", operands[2]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const std::filesystem::path target(operands[0]);
    const std::filesystem::path link_path(operands[1]);

    if (auto res = coreutils::platform::create_hard_link(target, link_path); !res) {
        coreutils::error_msg(prog, "{}", res.error());
        return coreutils::exit_code::kFailure;
    }

    return coreutils::exit_code::kSuccess;
}
