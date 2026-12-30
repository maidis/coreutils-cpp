// users — print the user names of users currently logged in to the current host.
#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <print>
#include <string>
#include <vector>

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "users");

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
        std::println("Usage: {} [OPTION]... [FILE]", prog);
        std::println("Output who is currently logged in according to FILE.\n");
        std::println("      --help     display this help and exit");
        std::println("      --version  output version information and exit");
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(1001)) {
        coreutils::print_version("users");
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->operands.size() > 1) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[1]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    auto sessions = coreutils::platform::get_login_sessions();
    std::vector<std::string> names;
    for (const auto& s : sessions) {
        if (s.is_user_process && !s.user.empty()) {
            names.push_back(s.user);
        }
    }
    std::ranges::sort(names);
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (i > 0) std::print(" ");
        std::print("{}", names[i]);
    }
    std::println("");
    return coreutils::exit_code::kSuccess;
}
