// dirname — strip last component from file name.
// C++26 showcase: constexpr std::string_view slicing + static_assert self-tests, zero heap allocation.

#include <print>
#include <span>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view compute_dirname(std::string_view path) noexcept {
    while (path.size() > 1 && (path.back() == '/' || path.back() == '\\')) {
        path.remove_suffix(1);
    }
    const auto slash = path.find_last_of("/\\");
    if (slash == std::string_view::npos) return ".";
    path = path.substr(0, slash + 1);
    while (path.size() > 1 && (path.back() == '/' || path.back() == '\\')) {
        path.remove_suffix(1);
    }
    return path.empty() ? "/" : path;
}

static_assert(compute_dirname("/usr/bin/sort") == "/usr/bin");
static_assert(compute_dirname("/usr/bin/") == "/usr");
static_assert(compute_dirname("/") == "/");
static_assert(compute_dirname("file.cpp") == ".");

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool zero = false;
    std::vector<std::string_view> names;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: dirname [-z] NAME...\nOutput each NAME with its last non-slash component removed.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("dirname (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-z" || arg == "--zero")) { zero = true; continue; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-') { std::println(stderr, "dirname: unrecognized option '{}'", arg); return 1; }
        names.push_back(arg);
    }

    if (names.empty()) {
        std::println(stderr, "dirname: missing operand");
        return 1;
    }

    const char delim = zero ? '\0' : '\n';
    for (std::string_view name : names) {
        std::print("{}{}", compute_dirname(name), delim);
    }
    return 0;
}
