/**
 * @file pwd.cpp
 * @brief GNU Coreutils `pwd` — print name of current/working directory.
 *
 * Key C++26 concepts & idioms:
 *  - Declarative CLI option parsing via `coreutils::args::parse` and `std::expected`.
 *  - `std::filesystem::current_path` and `std::filesystem::canonical` with
 *    non-throwing `std::error_code` overloads.
 *  - Cross-platform `coreutils::platform::stat_file` and `get_env_var` for
 *    logical `$PWD` verification without platform-specific syscalls in `main`.
 *
 * Algorithm & GNU compliance:
 *  - Supports `-L`/`--logical` and `-P`/`--physical` (last specified wins).
 *  - Defaults to physical mode (`-P`), unless `POSIXLY_CORRECT` is set in the
 *    environment (matching GNU Coreutils `src/pwd.c`).
 *  - In logical mode (`-L`), validates `$PWD` strictly:
 *      1. Must be set and absolute (starts with `'/'` on POSIX).
 *      2. Must not contain any `.` or `..` path components.
 *      3. Must resolve to the exact same directory inode & device as `.`
 *         (checked via `stat_file` dev/ino equality, plus `std::filesystem::equivalent`
 *         on Windows where `_stat64` inode numbers may be zero).
 *    If any check fails, transparently falls back to physical mode (`-P`).
 *  - Warns on extra non-option operands and still prints the working directory.
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <print>
#include <string>
#include <string_view>

namespace {

enum OptId : int {
    kOptHelp = 256,
    kOptVersion,
};

constexpr std::array<coreutils::args::OptionSpec, 4> kOptions{{
    {'L', "logical",  coreutils::args::ArgRequirement::None, 'L'},
    {'P', "physical", coreutils::args::ArgRequirement::None, 'P'},
    {'\0', "help",    coreutils::args::ArgRequirement::None, kOptHelp},
    {'\0', "version", coreutils::args::ArgRequirement::None, kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println(
        "Usage: {} [OPTION]...\n"
        "Print the full filename of the current working directory.\n"
        "\n"
        "  -L, --logical   use PWD from environment, even if it contains symlinks\n"
        "  -P, --physical  avoid all symlinks\n"
        "      --help        display this help and exit\n"
        "      --version     output version information and exit\n"
        "\n"
        "If no option is specified, -P is assumed.",
        prog);
}

[[nodiscard]] constexpr bool is_sep(char c) noexcept {
#if defined(_WIN32)
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

/// Check that `path` contains no "." or ".." path components.
[[nodiscard]] bool has_dot_component(std::string_view path) noexcept {
    std::size_t i = 0;
    while (i < path.size()) {
        while (i < path.size() && is_sep(path[i])) {
            ++i;
        }
        const std::size_t start = i;
        while (i < path.size() && !is_sep(path[i])) {
            ++i;
        }
        const std::string_view comp = path.substr(start, i - start);
        if (comp == "." || comp == "..") {
            return true;
        }
    }
    return false;
}

/// Validate `$PWD` per GNU `logical_getcwd()`. Returns the logical path if valid.
[[nodiscard]] std::optional<std::string> get_logical_cwd() {
    auto pwd_opt = coreutils::platform::get_env_var("PWD");
    if (!pwd_opt || pwd_opt->empty()) {
        return std::nullopt;
    }

    const std::string& pwd = *pwd_opt;
    const std::filesystem::path pwd_path(pwd);

#if defined(_WIN32)
    if (!pwd_path.is_absolute()) {
        return std::nullopt;
    }
#else
    if (pwd[0] != '/') {
        return std::nullopt;
    }
#endif

    if (has_dot_component(pwd)) {
        return std::nullopt;
    }

    const auto st_pwd = coreutils::platform::stat_file(pwd_path, true);
    const auto st_dot = coreutils::platform::stat_file(std::filesystem::path("."), true);
    if (!st_pwd || !st_dot) {
        return std::nullopt;
    }

#if defined(_WIN32)
    std::error_code ec;
    if (!std::filesystem::equivalent(pwd_path, std::filesystem::path("."), ec) || ec) {
        return std::nullopt;
    }
#else
    if (st_pwd->ino != st_dot->ino || st_pwd->dev != st_dot->dev) {
        return std::nullopt;
    }
#endif

    return pwd;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "pwd");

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
        coreutils::print_version("pwd");
        return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                        : coreutils::exit_code::kFailure;
    }

    bool logical = coreutils::platform::get_env_var("POSIXLY_CORRECT").has_value();
    for (const auto& opt : parsed->options) {
        if (opt.id == 'L') logical = true;
        else if (opt.id == 'P') logical = false;
    }

    if (!parsed->operands.empty()) {
        coreutils::error_msg(prog, "ignoring non-option arguments");
    }

    if (logical) {
        if (auto logical_dir = get_logical_cwd()) {
            std::println("{}", *logical_dir);
            return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                            : coreutils::exit_code::kFailure;
        }
    }

    std::error_code ec;
    const std::filesystem::path cwd = std::filesystem::current_path(ec);
    if (ec) {
        coreutils::error_msg(prog, "cannot determine current directory: {}", ec.message());
        return coreutils::exit_code::kFailure;
    }

    std::error_code canon_ec;
    const std::filesystem::path physical = std::filesystem::canonical(cwd, canon_ec);
    const std::string out = (!canon_ec ? physical : cwd).string();

    std::println("{}", out);
    return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                    : coreutils::exit_code::kFailure;
}
