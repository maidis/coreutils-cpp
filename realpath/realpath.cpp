// realpath — print the resolved canonical path.
// C++26 showcase: std::filesystem::{canonical, weakly_canonical, proximate}.

#include <filesystem>
#include <optional>
#include <print>
#include <span>
#include <string_view>
#include <vector>

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));

    bool must_exist = false;
    bool zero = false;
    std::optional<fs::path> relative_to;
    std::vector<fs::path> paths;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: realpath [-emz] [--relative-to=DIR] FILE...\nPrint the resolved path.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("realpath (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-e" || arg == "--canonicalize-existing")) { must_exist = true; continue; }
        if (!opts_done && (arg == "-m" || arg == "--canonicalize-missing")) { must_exist = false; continue; }
        if (!opts_done && (arg == "-z" || arg == "--zero")) { zero = true; continue; }
        if (!opts_done && arg.starts_with("--relative-to=")) {
            relative_to = arg.substr(14);
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-') { std::println(stderr, "realpath: unrecognized option '{}'", arg); return 1; }
        paths.emplace_back(arg);
    }

    if (paths.empty()) {
        std::println(stderr, "realpath: missing operand");
        return 1;
    }

    std::error_code base_ec;
    const fs::path base = relative_to ? fs::weakly_canonical(*relative_to, base_ec) : fs::path{};

    int status = 0;
    const char delim = zero ? '\0' : '\n';
    for (const auto& p : paths) {
        std::error_code ec;
        fs::path resolved = must_exist ? fs::canonical(p, ec) : fs::weakly_canonical(p, ec);
        if (ec) {
            std::println(stderr, "realpath: '{}': {}", p.string(), ec.message());
            status = 1;
            continue;
        }
        if (relative_to) {
            resolved = fs::proximate(resolved, base, ec);
        }
        std::print("{}{}", resolved.string(), delim);
    }
    return status;
}
