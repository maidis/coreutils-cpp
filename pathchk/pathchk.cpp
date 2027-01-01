// pathchk — check whether file names are valid or portable.
// C++26 showcase: std::string_view, std::ranges::all_of, constexpr POSIX character validation.

#include <algorithm>
#include <print>
#include <span>
#include <string_view>
#include <vector>

namespace {

constexpr bool is_posix_portable_char(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
}

constexpr bool is_posix_portable_path(std::string_view path) noexcept {
    if (path.empty() || path.size() >= 256) return false;
    std::size_t pos = 0;
    while (pos < path.size()) {
        while (pos < path.size() && (path[pos] == '/' || path[pos] == '\\')) ++pos;
        const std::size_t start = pos;
        while (pos < path.size() && path[pos] != '/' && path[pos] != '\\') ++pos;
        const std::string_view comp = path.substr(start, pos - start);
        if (comp.empty()) continue;
        if (comp.size() > 14 || comp.front() == '-') return false;
        if (!std::ranges::all_of(comp, is_posix_portable_char)) return false;
    }
    return true;
}

static_assert(is_posix_portable_path("good_name.txt"));
static_assert(!is_posix_portable_path("-leading-dash"));
static_assert(!is_posix_portable_path("has space.txt"));
static_assert(!is_posix_portable_path("component_longer_than_14"));

bool check_path(std::string_view path, bool check_posix, bool check_extra) {
    if (path.empty()) {
        if (check_extra) {
            std::println(stderr, "pathchk: empty file name");
            return false;
        }
        return true;
    }

    const std::size_t max_path = check_posix ? 256 : 4096;
    const std::size_t max_comp = check_posix ? 14 : 255;

    if (path.size() >= max_path) {
        std::println(stderr, "pathchk: limit {} exceeded by length {} of file name '{}'", max_path, path.size(), path);
        return false;
    }

    std::size_t pos = 0;
    while (pos < path.size()) {
        while (pos < path.size() && (path[pos] == '/' || path[pos] == '\\')) ++pos;
        const std::size_t start = pos;
        while (pos < path.size() && path[pos] != '/' && path[pos] != '\\') ++pos;
        const std::string_view comp = path.substr(start, pos - start);
        if (comp.empty()) continue;

        if (check_extra && comp.front() == '-') {
            std::println(stderr, "pathchk: leading '-' in a component of file name '{}'", path);
            return false;
        }
        if (comp.size() > max_comp) {
            std::println(stderr, "pathchk: limit {} exceeded by length {} of file name component '{}'",
                         max_comp, comp.size(), comp);
            return false;
        }
        if (check_posix && !std::ranges::all_of(comp, is_posix_portable_char)) {
            std::println(stderr, "pathchk: non-portable character in file name '{}'", path);
            return false;
        }
    }
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool check_posix = false;
    bool check_extra = false;
    std::vector<std::string_view> names;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: pathchk [-pP] [--portability] NAME...\nDiagnose invalid or unportable file names.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("pathchk (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg == "--portability") { check_posix = check_extra = true; continue; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'p') check_posix = true;
                else if (c == 'P') check_extra = true;
                else {
                    std::println(stderr, "pathchk: invalid option -- '{}'", c);
                    return 1;
                }
            }
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-') { std::println(stderr, "pathchk: unrecognized option '{}'", arg); return 1; }
        names.push_back(arg);
    }

    if (names.empty()) {
        std::println(stderr, "pathchk: missing operand");
        return 1;
    }

    int status = 0;
    for (std::string_view n : names) {
        if (!check_path(n, check_posix, check_extra)) status = 1;
    }
    return status;
}
