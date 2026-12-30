// arch — print machine hardware name (same as uname -m).
#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <print>

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "arch");

    constexpr std::array<coreutils::args::OptionSpec, 2> kOpts = {{
        {'\0', "help", coreutils::args::ArgRequirement::None, 1000},
        {'\0', "version", coreutils::args::ArgRequirement::None, 1001},
    }};
    auto parsed = coreutils::args::parse(argc, argv, kOpts);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (parsed->has_id(1000)) {
        std::println("Usage: {} [OPTION]...", prog);
        std::println("Print machine architecture.\n");
        std::println("      --help     display this help and exit");
        std::println("      --version  output version information and exit");
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(1001)) {
        coreutils::print_version("arch");
        return coreutils::exit_code::kSuccess;
    }
    if (!parsed->operands.empty()) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands.front());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    const auto info = coreutils::platform::get_system_info();
    std::println("{}", info.machine.empty() ? "unknown" : info.machine);
    return coreutils::exit_code::kSuccess;
}
