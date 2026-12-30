/**
 * @file dirname.cpp
 * @brief GNU Coreutils `dirname` — strip last component from file name.
 *
 * Key C++26 concepts & idioms:
 *  - Declarative CLI option table with `coreutils::args::parse` and `std::expected`.
 *  - Zero-copy `std::string_view` lexical path slicing that preserves `..`
 *    without touching the filesystem or normalizing components.
 *  - Binary-safe NUL byte emission (`'\0'`) for `-z`/`--zero` via `write_all`.
 *
 * Algorithm & GNU compliance:
 *  - Supports `-z`/`--zero`, multiple operands, `--`, `--help`, and `--version`.
 *  - Pure lexical GNU semantics (never resolves `..` or symlinks):
 *      - `""`       -> `"."`
 *      - `"/"`      -> `"/"`
 *      - `"///"`    -> `"/"`
 *      - `"foo"`    -> `"."`
 *      - `"foo/"`   -> `"."`
 *      - `"/foo"`   -> `"/"`
 *      - `"a/b/.."` -> `"a/b"`
 *      - `"a//b/"`  -> `"a"`
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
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

constexpr std::array<coreutils::args::OptionSpec, 3> kOptions{{
    {'z', "zero",     coreutils::args::ArgRequirement::None, 'z'},
    {'\0', "help",    coreutils::args::ArgRequirement::None, kOptHelp},
    {'\0', "version", coreutils::args::ArgRequirement::None, kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println(
        "Usage: {} [OPTION] NAME...\n"
        "Output each NAME with its last non-slash component and trailing slashes\n"
        "removed; if NAME contains no /'s, output '.' (meaning the current directory).\n"
        "\n"
        "  -z, --zero     end each output line with NUL, not newline\n"
        "      --help        display this help and exit\n"
        "      --version     output version information and exit",
        prog);
}

[[nodiscard]] constexpr bool is_slash(char c) noexcept {
#if defined(_WIN32)
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

[[nodiscard]] std::string compute_dirname(std::string_view path) {
    if (path.empty()) {
        return ".";
    }

#if defined(_WIN32)
    // Preserve Windows drive prefix (e.g. "C:") if present.
    std::string_view drive;
    if (path.size() >= 2 &&
        ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
        path[1] == ':') {
        drive = path.substr(0, 2);
        path.remove_prefix(2);
        if (path.empty()) {
            return std::string(drive) + ".";
        }
    }
#endif

    // 1. Strip trailing slashes.
    std::size_t end = path.size();
    while (end > 0 && is_slash(path[end - 1])) {
        --end;
    }

    // All characters were slashes (e.g., "/", "///") -> "/".
    if (end == 0) {
#if defined(_WIN32)
        return std::string(drive) + std::string(path.substr(0, 1));
#else
        return "/";
#endif
    }

    // 2. Strip the final non-slash component.
    while (end > 0 && !is_slash(path[end - 1])) {
        --end;
    }

    // No slash remained before the component (e.g. "foo", "foo/") -> ".".
    if (end == 0) {
#if defined(_WIN32)
        return drive.empty() ? std::string(".") : (std::string(drive) + ".");
#else
        return ".";
#endif
    }

    // 3. Strip trailing slashes from the resulting directory prefix.
    while (end > 0 && is_slash(path[end - 1])) {
        --end;
    }

    // Everything before the last component was slashes (e.g. "/foo", "///foo") -> "/".
    if (end == 0) {
#if defined(_WIN32)
        return std::string(drive) + std::string(path.substr(0, 1));
#else
        return "/";
#endif
    }

#if defined(_WIN32)
    return std::string(drive) + std::string(path.substr(0, end));
#else
    return std::string(path.substr(0, end));
#endif
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "dirname");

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
        coreutils::print_version("dirname");
        return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                        : coreutils::exit_code::kFailure;
    }

    if (parsed->operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const bool zero_terminated = parsed->has('z');
    if (zero_terminated) {
        coreutils::io::set_binary_mode(stdout);
    }
    const char delim = zero_terminated ? '\0' : '\n';

    std::string out;
    out.reserve(128);
    for (const std::string& operand : parsed->operands) {
        out.append(compute_dirname(operand));
        out.push_back(delim);
    }

    if (auto res = coreutils::io::write_all(stdout, out); !res) {
        coreutils::error_msg(prog, "write error: {}", res.error());
        return coreutils::exit_code::kFailure;
    }

    if (std::fflush(stdout) != 0) {
        coreutils::error_msg(prog, "write error");
        return coreutils::exit_code::kFailure;
    }
    return coreutils::exit_code::kSuccess;
}
