/**
 * @file basename.cpp
 * @brief GNU Coreutils `basename` — strip directory and suffix from filenames.
 *
 * Key C++26 concepts & idioms:
 *  - Declarative option table with `coreutils::args::parse` and `std::expected`.
 *  - Zero-copy pure string-view path decomposition (`std::string_view`), avoiding
 *    `std::filesystem::path::filename()` pitfalls on trailing slashes and `"///"`.
 *  - Binary-safe output via `coreutils::io::write_all` for `-z`/`--zero` NUL lines.
 *
 * Algorithm & GNU compliance:
 *  - Supports `-a`/`--multiple`, `-s`/`--suffix=SUFFIX` (implies `-a`),
 *    `-z`/`--zero`, `--`, `--help`, and `--version`.
 *  - Supports the classic two-argument form `basename NAME SUFFIX` when neither
 *    `-a` nor `-s` is specified, rejecting 3+ operands without `-a`/`-s`.
 *  - Stripping rules:
 *      1. Empty input yields `""`.
 *      2. Trailing slashes are stripped; if the path consists solely of slashes
 *         (`"/"`, `"///"`), the result is `"/"` and no suffix is removed.
 *      3. Otherwise, the component after the final remaining slash is extracted.
 *      4. If `suffix` is non-empty and strictly shorter than the extracted name
 *         (so `basename .txt .txt` preserves `.txt`), and the name ends with
 *         `suffix`, the trailing `suffix` is removed.
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cstdio>
#include <optional>
#include <print>
#include <string>
#include <string_view>

namespace {

enum OptId : int {
    kOptHelp = 256,
    kOptVersion,
};

constexpr std::array<coreutils::args::OptionSpec, 5> kOptions{{
    {'a', "multiple", coreutils::args::ArgRequirement::None,     'a'},
    {'s', "suffix",   coreutils::args::ArgRequirement::Required, 's'},
    {'z', "zero",     coreutils::args::ArgRequirement::None,     'z'},
    {'\0', "help",    coreutils::args::ArgRequirement::None,     kOptHelp},
    {'\0', "version", coreutils::args::ArgRequirement::None,     kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println(
        "Usage: {} NAME [SUFFIX]\n"
        "  or:  {} OPTION... NAME...\n"
        "Print NAME with any leading directory components removed.\n"
        "If specified, also remove a trailing SUFFIX.\n"
        "\n"
        "  -a, --multiple       support multiple arguments and treat each as a NAME\n"
        "  -s, --suffix=SUFFIX  remove a trailing SUFFIX; implies -a\n"
        "  -z, --zero           end each output line with NUL, not newline\n"
        "      --help        display this help and exit\n"
        "      --version     output version information and exit",
        prog, prog);
}

[[nodiscard]] constexpr bool is_slash(char c) noexcept {
#if defined(_WIN32)
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

[[nodiscard]] std::string_view compute_basename(std::string_view path,
                                                std::optional<std::string_view> suffix) noexcept {
    if (path.empty()) {
        return {};
    }

    // Strip all trailing slashes.
    std::size_t end = path.size();
    while (end > 0 && is_slash(path[end - 1])) {
        --end;
    }

    // All characters were slashes (e.g. "/", "///") -> result is "/".
    if (end == 0) {
        return path.substr(0, 1);
    }

    // Find the last slash before `end`.
    std::size_t start = end;
    while (start > 0 && !is_slash(path[start - 1])) {
        --start;
    }

    std::string_view base = path.substr(start, end - start);

    // Strip suffix only if it is strictly shorter than `base`.
    if (suffix && !suffix->empty() && base.size() > suffix->size() && base.ends_with(*suffix)) {
        base.remove_suffix(suffix->size());
    }

    return base;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "basename");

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
        coreutils::print_version("basename");
        return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                        : coreutils::exit_code::kFailure;
    }

    bool multiple = parsed->has('a');
    std::optional<std::string_view> suffix = parsed->last_value('s');
    if (suffix.has_value()) {
        multiple = true;
    }
    const bool zero_terminated = parsed->has('z');
    if (zero_terminated) {
        coreutils::io::set_binary_mode(stdout);
    }

    const auto& operands = parsed->operands;
    if (operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (!multiple && operands.size() > 2) {
        coreutils::error_msg(prog, "extra operand '{}'", operands[2]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const char delim = zero_terminated ? '\0' : '\n';
    std::string out;
    out.reserve(128);

    if (multiple) {
        for (const std::string& name : operands) {
            out.append(compute_basename(name, suffix));
            out.push_back(delim);
        }
    } else {
        const std::optional<std::string_view> two_arg_suffix =
            (operands.size() == 2) ? std::optional<std::string_view>(operands[1]) : std::nullopt;
        out.append(compute_basename(operands[0], two_arg_suffix));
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
