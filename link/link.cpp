// link — create a hard link to an existing file.
// C++26 showcase: std::filesystem::create_hard_link, std::error_code, std::span.

#include <filesystem>
#include <print>
#include <span>
#include <string_view>

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));
    if (argc == 2 && std::string_view(args[1]) == "--help") {
        std::println("Usage: link FILE1 FILE2\nCreate a hard link named FILE2 to existing FILE1.");
        return 0;
    }
    if (argc == 2 && std::string_view(args[1]) == "--version") { std::println("link (coreutils-cpp C++26)"); return 0; }
    const std::size_t start = (argc >= 2 && std::string_view(args[1]) == "--") ? 2 : 1;
    if (args.size() - start != 2) {
        std::println(stderr, "link: {}", (args.size() - start) < 2 ? "missing operand" : "extra operand");
        return 1;
    }

    std::error_code ec;
    fs::create_hard_link(args[start], args[start + 1], ec);
    if (ec) {
        std::println(stderr, "link: cannot create link '{}' to '{}': {}", args[start + 1], args[start], ec.message());
        return 1;
    }
    return 0;
}
