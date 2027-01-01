// readlink — print resolved symbolic links or canonical file names.
// C++26 showcase: std::filesystem::{read_symlink, canonical, weakly_canonical}.

#include <filesystem>
#include <print>
#include <span>
#include <string_view>
#include <vector>

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));

    enum class Mode { Raw, Canonical, Existing, Missing };
    Mode mode = Mode::Raw;
    bool no_newline = false;
    std::vector<fs::path> paths;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: readlink [-f|-e|-m] [-n] FILE...\nPrint value of a symbolic link or canonical file name.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("readlink (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'f') mode = Mode::Canonical;
                else if (c == 'e') mode = Mode::Existing;
                else if (c == 'm') mode = Mode::Missing;
                else if (c == 'n') no_newline = true;
                else {
                    std::println(stderr, "readlink: invalid option -- '{}'", c);
                    return 1;
                }
            }
            continue;
        }
        if (!opts_done && arg.starts_with("--")) {
            std::println(stderr, "readlink: unrecognized option '{}'", arg);
            return 1;
        }
        paths.emplace_back(arg);
    }

    if (paths.empty()) {
        std::println(stderr, "readlink: missing operand");
        return 1;
    }

    int status = 0;
    for (const auto& p : paths) {
        std::error_code ec;
        fs::path out;
        switch (mode) {
            case Mode::Raw:       out = fs::read_symlink(p, ec); break;
            case Mode::Existing:  out = fs::canonical(p, ec); break;
            case Mode::Canonical:
            case Mode::Missing:   out = fs::weakly_canonical(p, ec); break;
        }
        if (ec) {
            status = 1;
            continue;
        }
        if (no_newline && paths.size() == 1) std::print("{}", out.string());
        else std::println("{}", out.string());
    }
    return status;
}
