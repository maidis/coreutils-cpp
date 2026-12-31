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
    if (argc != 3) {
        std::println(stderr, "link: {}", argc < 3 ? "missing operand" : "extra operand");
        return 1;
    }

    std::error_code ec;
    fs::create_hard_link(args[1], args[2], ec);
    if (ec) {
        std::println(stderr, "link: cannot create link '{}' to '{}': {}", args[2], args[1], ec.message());
        return 1;
    }
    return 0;
}
