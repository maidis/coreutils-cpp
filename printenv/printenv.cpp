// ============================================================================
// printenv — print all or part of environment (GNU Coreutils drop-in)
//
// Key Modern C++26 concepts used:
//   - std::println / std::expected for clean diagnostics and I/O checks
//   - std::span and constexpr option descriptors
//   - 64 KiB buffered output batching via coreutils::io::write_all
//
// Algorithm design:
//   1. Parse -0/--null, --help, and --version; invalid options exit with status
//      2 (GNU printenv's PRINTENV_FAILURE convention).
//   2. With no operands, stream every NAME=VALUE pair from the process
//      environment into a 64 KiB output buffer terminated by '\n' or '\0'.
//   3. With one or more VARIABLE operands, look up each requested name (any
//      name containing '=' is treated as unset per POSIX/GNU rules), output
//      its value when present, and exit 1 if any requested variable is missing.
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

using namespace coreutils;

enum OptId : int {
    kHelp = 1000,
    kVersion,
};

constexpr std::array<args::OptionSpec, 3> kOptions{{
    {'0', "null", args::ArgRequirement::None, '0'},
    {'\0', "help", args::ArgRequirement::None, kHelp},
    {'\0', "version", args::ArgRequirement::None, kVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [VARIABLE]...", prog);
    std::println("Print the values of the specified environment VARIABLE(s).");
    std::println("If no VARIABLE is specified, print name and value pairs for them all.\n");
    std::println("  -0, --null     end each output line with NUL, not newline");
    std::println("      --help     display this help and exit");
    std::println("      --version  output version information and exit");
}

} // namespace

int main(int argc, char* argv[]) {
    io::init_stdio(false, false);
    const std::string prog = args::program_name(argc, argv, "printenv");

    auto parsed = args::parse(argc, argv, kOptions);
    if (!parsed) {
        error_msg(prog, "{}", parsed.error());
        print_try_help(prog);
        return exit_code::kMisuse;
    }

    if (parsed->has_id(kHelp)) {
        print_help(prog);
        return exit_code::kSuccess;
    }
    if (parsed->has_id(kVersion)) {
        print_version("printenv");
        return exit_code::kSuccess;
    }

    const char delim = parsed->has('0') ? '\0' : '\n';
    std::string out_buf;
    out_buf.reserve(io::kBufferSize);

    auto flush_buf = [&]() -> bool {
        if (out_buf.empty()) return true;
        auto res = io::write_all(stdout, out_buf);
        out_buf.clear();
        if (!res) {
            error_msg(prog, "write error: {}", res.error());
            return false;
        }
        return true;
    };

    if (parsed->operands.empty()) {
        for (const auto& [name, value] : platform::get_environment()) {
            out_buf.append(name);
            out_buf.push_back('=');
            out_buf.append(value);
            out_buf.push_back(delim);
            if (out_buf.size() >= io::kBufferSize && !flush_buf()) {
                return exit_code::kMisuse;
            }
        }
        return flush_buf() ? exit_code::kSuccess : exit_code::kMisuse;
    }

    bool all_found = true;
    for (const auto& var : parsed->operands) {
        if (var.find('=') != std::string::npos) {
            all_found = false;
            continue;
        }
        if (auto val = platform::get_env_var(var)) {
            out_buf.append(*val);
            out_buf.push_back(delim);
            if (out_buf.size() >= io::kBufferSize && !flush_buf()) {
                return exit_code::kMisuse;
            }
        } else {
            all_found = false;
        }
    }

    if (!flush_buf()) {
        return exit_code::kMisuse;
    }
    return all_found ? exit_code::kSuccess : exit_code::kFailure;
}
