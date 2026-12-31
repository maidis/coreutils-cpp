// unlink — remove a single non-directory file.
// C++26 showcase: std::filesystem::remove, std::filesystem::symlink_status.

#include <filesystem>
#include <print>
#include <span>
#include <string_view>

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));
    if (argc == 2 && std::string_view(args[1]) == "--help") {
        std::println("Usage: unlink FILE\nRemove a single specified non-directory FILE.");
        return 0;
    }
    if (argc != 2) {
        std::println(stderr, "unlink: {}", argc < 2 ? "missing operand" : "extra operand");
        return 1;
    }

    const fs::path target(args[1]);
    std::error_code ec;
    const auto st = fs::symlink_status(target, ec);
    if (ec || !fs::exists(st)) {
        std::println(stderr, "unlink: cannot unlink '{}': No such file or directory", target.string());
        return 1;
    }
    if (fs::is_directory(st)) {
        std::println(stderr, "unlink: cannot unlink '{}': Is a directory", target.string());
        return 1;
    }
    if (!fs::remove(target, ec) || ec) {
        std::println(stderr, "unlink: cannot unlink '{}': {}", target.string(), ec.message());
        return 1;
    }
    return 0;
}
