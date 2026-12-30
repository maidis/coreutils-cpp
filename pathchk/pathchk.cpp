// pathchk — check whether file names are valid or portable.
//
// Key C++26 & design concepts:
//   - constexpr lookup predicate for the POSIX Portable Filename Character Set
//     ([A-Za-z0-9._-])
//   - Component-level inspection checking POSIX limits (_POSIX_PATH_MAX = 256,
//     _POSIX_NAME_MAX = 14) under -p, empty/leading-hyphen rules under -P, and
//     underlying filesystem limits via pathconf/lstat (POSIX) or Win32 limits
//   - Declarative CLI parsing via coreutils::args::OptionSpec
//
// Algorithm:
//   1. Parse options (-p, -P, --portability, --help, --version).
//   2. For each NAME operand:
//      a. Reject empty names (under -P or on POSIX where "" is always invalid).
//      b. Under -P, reject any path component beginning with '-'.
//      c. Under -p, validate every non-'/' byte against [A-Za-z0-9._-], enforce
//         total path length <= 255 (_POSIX_PATH_MAX - 1) and every component
//         length <= 14 (_POSIX_NAME_MAX).
//      d. Without -p, verify the path against the host filesystem's actual
//         PATH_MAX / NAME_MAX limits and detect non-directory / inaccessible
//         prefixes.
//   3. Exit 0 if all names are valid, 1 otherwise.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <cctype>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <filesystem>
#include <print>
#include <string>
#include <string_view>

#if !defined(_WIN32)
#  include <sys/stat.h>
#  include <unistd.h>
#endif

namespace {

enum OptId : int {
    kOptHelp = 1000,
    kOptVersion,
    kOptPortability,
};

constexpr std::size_t kPosixPathMax = 256; // Includes terminating NUL -> max length 255
constexpr std::size_t kPosixNameMax = 14;  // Excludes terminating NUL -> max length 14

struct PathchkOptions {
    bool check_basic_portability = false; // -p
    bool check_extra_portability = false; // -P
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... NAME...", prog);
    std::println("Diagnose invalid or unportable file names.");
    std::println("");
    std::println("  -p                  check for most POSIX systems");
    std::println("  -P                  check for empty names and leading \"-\"");
    std::println("      --portability   check for all POSIX systems (equivalent to -p -P)");
    std::println("      --help          display this help and exit");
    std::println("      --version       output version information and exit");
}

constexpr bool is_portable_char(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ||
           (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') ||
           c == '.' || c == '_' || c == '-';
}

bool is_sep(char c) noexcept {
#if defined(_WIN32)
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

bool validate_leading_hyphen(std::string_view path, std::string_view prog) {
    std::size_t i = 0;
    while (i < path.size()) {
        while (i < path.size() && is_sep(path[i])) ++i;
        if (i < path.size() && path[i] == '-') {
            coreutils::error_msg(prog, "leading '-' in a component of file name '{}'", path);
            return false;
        }
        while (i < path.size() && !is_sep(path[i])) ++i;
    }
    return true;
}

bool validate_portable_chars(std::string_view path, std::string_view prog) {
    for (char c : path) {
        if (c == '/') continue;
        if (!is_portable_char(c)) {
            coreutils::error_msg(prog, "non-portable character '{}' in file name '{}'", c, path);
            return false;
        }
    }
    return true;
}

#if !defined(_WIN32)
std::size_t query_path_max(const std::string& dir) noexcept {
    errno = 0;
    const long v = ::pathconf(dir.c_str(), _PC_PATH_MAX);
    if (v > 0) return static_cast<std::size_t>(v);
#ifdef PATH_MAX
    return static_cast<std::size_t>(PATH_MAX);
#else
    return 4096;
#endif
}

std::size_t query_name_max(const std::string& dir) noexcept {
    errno = 0;
    const long v = ::pathconf(dir.c_str(), _PC_NAME_MAX);
    if (v > 0) return static_cast<std::size_t>(v);
#ifdef NAME_MAX
    return static_cast<std::size_t>(NAME_MAX);
#else
    return 255;
#endif
}
#endif

bool validate_file_name(std::string_view path, const PathchkOptions& opts, std::string_view prog) {
    if (opts.check_extra_portability && !validate_leading_hyphen(path, prog)) {
        return false;
    }

    if (path.empty()) {
        if (opts.check_extra_portability) {
            coreutils::error_msg(prog, "empty file name");
        } else {
            coreutils::error_msg(prog, "'': No such file or directory");
        }
        return false;
    }

    if (opts.check_basic_portability) {
        if (!validate_portable_chars(path, prog)) {
            return false;
        }
    } else {
#if defined(_WIN32)
        // Check for illegal Windows filename characters in non-root components.
        std::size_t start = 0;
        if (path.size() >= 2 && std::isalpha(static_cast<unsigned char>(path[0])) && path[1] == ':') {
            start = 2;
        }
        for (std::size_t i = start; i < path.size(); ++i) {
            const char c = path[i];
            if (is_sep(c)) continue;
            if (static_cast<unsigned char>(c) < 32 ||
                c == '<' || c == '>' || c == ':' || c == '"' || c == '|' || c == '?' || c == '*') {
                coreutils::error_msg(prog, "invalid character '{}' in file name '{}'", c, path);
                return false;
            }
        }
#else
        // Check whether existing path prefix has any non-ENOENT error (e.g. ENOTDIR, EACCES, ELOOP).
        std::string copy(path);
        struct stat st{};
        if (::lstat(copy.c_str(), &st) != 0) {
            if (errno != ENOENT) {
                coreutils::error_msg(prog, "'{}': {}", path, coreutils::io::errno_message(errno));
                return false;
            }
        }
#endif
    }

    // Determine applicable path_max and name_max limits.
    std::size_t path_max = kPosixPathMax;
    std::size_t name_max = kPosixNameMax;

    if (!opts.check_basic_portability) {
#if defined(_WIN32)
        path_max = 260;
        name_max = 255;
#else
        const std::string base_dir = (!path.empty() && path[0] == '/') ? "/" : ".";
        path_max = query_path_max(base_dir);
        name_max = query_name_max(base_dir);
#endif
    }

    // POSIX PATH_MAX includes the terminating NUL byte -> max string length is path_max - 1.
    if (path_max > 0 && path.size() >= path_max) {
        coreutils::error_msg(prog, "limit {} exceeded by length {} of file name '{}'",
                             path_max - 1, path.size(), path);
        return false;
    }

    // Validate each component length against name_max.
    std::size_t i = 0;
    while (i < path.size()) {
        while (i < path.size() && is_sep(path[i])) ++i;
        const std::size_t comp_start = i;
        while (i < path.size() && !is_sep(path[i])) ++i;
        const std::size_t comp_len = i - comp_start;
        if (comp_len == 0) continue;

        std::size_t cur_name_max = name_max;
#if !defined(_WIN32)
        if (!opts.check_basic_portability && comp_start > 0) {
            // Query component parent directory's actual _PC_NAME_MAX if it exists.
            std::string parent(path.substr(0, comp_start));
            struct stat pst{};
            if (::stat(parent.c_str(), &pst) == 0 && S_ISDIR(pst.st_mode)) {
                cur_name_max = query_name_max(parent);
            }
        }
#endif
        if (comp_len > cur_name_max) {
            const std::string_view comp = path.substr(comp_start, comp_len);
            coreutils::error_msg(prog, "limit {} exceeded by length {} of file name component '{}'",
                                 cur_name_max, comp_len, comp);
            return false;
        }
    }

    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "pathchk");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;
    static constexpr OptionSpec kSpecs[] = {
        {'p', "",            ArgRequirement::None, 'p'},
        {'P', "",            ArgRequirement::None, 'P'},
        {'\0', "portability",ArgRequirement::None, kOptPortability},
        {'\0', "help",       ArgRequirement::None, kOptHelp},
        {'\0', "version",    ArgRequirement::None, kOptVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, kSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    PathchkOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kOptHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kOptVersion:
                coreutils::print_version("pathchk");
                return coreutils::exit_code::kSuccess;
            case 'p':
                opts.check_basic_portability = true;
                break;
            case 'P':
                opts.check_extra_portability = true;
                break;
            case kOptPortability:
                opts.check_basic_portability = true;
                opts.check_extra_portability = true;
                break;
            default:
                break;
        }
    }

    if (parsed->operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    int exit_status = coreutils::exit_code::kSuccess;
    for (const auto& name : parsed->operands) {
        if (!validate_file_name(name, opts, prog)) {
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
