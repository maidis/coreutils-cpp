// true — do nothing, successfully.
// C++26 showcase: <cstdlib>, <print>, <string_view>.

#include <cstdlib>
#include <print>
#include <string_view>

int main(int argc, char* argv[]) {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::println("Usage: true\nExit with a status code indicating success (0).");
    }
    if (argc == 2 && std::string_view(argv[1]) == "--version") { std::println("true (coreutils-cpp C++26)"); return 0; }
    return EXIT_SUCCESS;
}
