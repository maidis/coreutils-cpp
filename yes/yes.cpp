// yes — output a string repeatedly until killed.
// C++26 showcase: std::span, std::ranges::views::drop, buffered stdout writing.

#include <cstdio>
#include <print>
#include <ranges>
#include <span>
#include <string>
#include <string_view>

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    if (argc == 2 && std::string_view(args[1]) == "--help") {
        std::println("Usage: yes [STRING]...\nRepeatedly output a line with all specified STRING(s), or 'y'.");
        return 0;
    }
    if (argc == 2 && std::string_view(args[1]) == "--version") { std::println("yes (coreutils-cpp C++26)"); return 0; }

    std::string line = "y";
    if (argc > 1) {
        line.clear();
        for (const char* arg : args | std::views::drop(1)) {
            if (!line.empty()) line.push_back(' ');
            line += arg;
        }
    }
    line.push_back('\n');

    // Fill a 64 KiB page buffer once so each fwrite emits thousands of lines at once.
    std::string buffer;
    buffer.reserve(65536 + line.size());
    while (buffer.size() < 65536) buffer += line;

    while (std::fwrite(buffer.data(), 1, buffer.size(), stdout) == buffer.size()) {}
    return 0;
}
