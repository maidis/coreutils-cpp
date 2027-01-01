// false — do nothing, unsuccessfully.
// C++26 showcase: <cstdlib>, <print>, <string_view>.

#include <cstdlib>
#include <print>
#include <string_view>

int main(int argc, char* argv[]) {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::println("Usage: false\nExit with a status code indicating failure (1).");
    }
    if (argc == 2 && std::string_view(argv[1]) == "--version") { std::println("false (coreutils-cpp C++26)"); }
    return EXIT_FAILURE;
}
