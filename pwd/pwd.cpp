// pwd — print name of current/working directory.
// C++26 showcase: std::filesystem::current_path, std::error_code, std::println.

#include <filesystem>
#include <print>
#include <string_view>

int main(int argc, char* argv[]) {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::println("Usage: pwd\nPrint the full filename of the current working directory.");
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--version") { std::println("pwd (coreutils-cpp C++26)"); return 0; }
    if (argc > 1 && std::string_view(argv[1]) != "-P" && std::string_view(argv[1]) != "-L") {
        std::println(stderr, "pwd: unrecognized option '{}'", argv[1]);
        return 1;
    }

    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);
    if (ec) {
        std::println(stderr, "pwd: {}", ec.message());
        return 1;
    }

    std::println("{}", cwd.string());
    return 0;
}
