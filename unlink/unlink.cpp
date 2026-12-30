// unlink - call the unlink function to remove the specified file
//
// Modern C++26 concepts used:
//   - std::expected for explicit OS error propagation without exceptions
//   - std::println / std::format for type-safe GNU-compatible diagnostics
//   - Cross-platform POSIX ::unlink / Win32 non-directory removal guard
//
// Algorithm design:
//   Validates that exactly one positional operand is given (refusing extra or
//   missing operands) and invokes the platform unlink primitive, guaranteeing
//   that directories are never removed (unlike std::filesystem::remove).

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <expected>
#include <filesystem>
#include <format>
#include <print>
#include <string>
#include <string_view>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <unistd.h>
#endif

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
    std::println("Usage: {} FILE", prog);
    std::println("  or:  {} OPTION", prog);
    std::println("Call the unlink function to remove the specified FILE.");
    std::println("");
    std::println("      --help        display this help and exit");
    std::println("      --version     output version information and exit");
}

std::expected<void, std::string> unlink_file(const std::filesystem::path& path) {
#if defined(_WIN32)
    std::error_code ec;
    const auto st = std::filesystem::symlink_status(path, ec);
    if (ec) {
        return std::unexpected(std::format("cannot unlink '{}': {}", path.string(), ec.message()));
    }
    if (!std::filesystem::exists(st) && !std::filesystem::is_symlink(st)) {
        return std::unexpected(std::format("cannot unlink '{}': No such file or directory", path.string()));
    }
    if (std::filesystem::is_directory(st) && !std::filesystem::is_symlink(st)) {
        return std::unexpected(std::format("cannot unlink '{}': Is a directory", path.string()));
    }
    if (!DeleteFileW(path.wstring().c_str())) {
        std::filesystem::remove(path, ec);
        if (ec) {
            return std::unexpected(std::format("cannot unlink '{}': {}", path.string(), ec.message()));
        }
    }
    return {};
#else
    if (::unlink(path.c_str()) != 0) {
        return std::unexpected(std::format("cannot unlink '{}': {}", path.string(), coreutils::io::errno_message(errno)));
    }
    return {};
#endif
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "unlink");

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
        coreutils::print_version("unlink");
        return coreutils::exit_code::kSuccess;
    }

    const auto& operands = parsed->operands;
    if (operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (operands.size() > 1) {
        coreutils::error_msg(prog, "extra operand '{}'", operands[1]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (auto res = unlink_file(std::filesystem::path(operands[0])); !res) {
        coreutils::error_msg(prog, "{}", res.error());
        return coreutils::exit_code::kFailure;
    }

    return coreutils::exit_code::kSuccess;
}
