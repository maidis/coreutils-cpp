// basename — strip directory and suffix from filenames.
// C++26 showcase: constexpr std::string_view slicing + static_assert self-tests, std::span, std::print.

#include <print>
#include <span>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view compute_basename(std::string_view path, std::string_view suffix) noexcept {
    if (path.empty()) return {};
    while (path.size() > 1 && (path.back() == '/' || path.back() == '\\')) {
        path.remove_suffix(1);
    }
    if (path == "/" || path == "\\") return "/";

    if (const auto slash = path.find_last_of("/\\"); slash != std::string_view::npos) {
        path.remove_prefix(slash + 1);
    }
    if (!suffix.empty() && path.size() > suffix.size() && path.ends_with(suffix)) {
        path.remove_suffix(suffix.size());
    }
    return path;
}

static_assert(compute_basename("/usr/bin/sort", "") == "sort");
static_assert(compute_basename("/usr/bin/sort///", "") == "sort");
static_assert(compute_basename("foo.cpp", ".cpp") == "foo");
static_assert(compute_basename(".cpp", ".cpp") == ".cpp");
static_assert(compute_basename("/", "") == "/");

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool multiple = false;
    bool zero = false;
    std::string_view suffix;
    std::vector<std::string_view> names;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: basename [-az] [-s SUFFIX] NAME...\nStrip directory and suffix from filenames.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("basename (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-a" || arg == "--multiple")) { multiple = true; continue; }
        if (!opts_done && (arg == "-z" || arg == "--zero")) { zero = true; continue; }
        if (!opts_done && (arg == "-s" || arg == "--suffix") && i + 1 < args.size()) {
            suffix = args[++i];
            multiple = true;
            continue;
        }
        if (!opts_done && arg.starts_with("--suffix=")) {
            suffix = arg.substr(9);
            multiple = true;
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-') { std::println(stderr, "basename: unrecognized option '{}'", arg); return 1; }
        names.push_back(arg);
    }

    if (names.empty()) {
        std::println(stderr, "basename: missing operand");
        return 1;
    }

    const char delim = zero ? '\0' : '\n';
    if (!multiple) {
        if (names.size() > 2) {
            std::println(stderr, "basename: extra operand '{}'", names[2]);
            return 1;
        }
        const std::string_view suf = (names.size() == 2) ? names[1] : suffix;
        std::print("{}{}", compute_basename(names[0], suf), delim);
    } else {
        for (std::string_view n : names) {
            std::print("{}{}", compute_basename(n, suffix), delim);
        }
    }
    return 0;
}
