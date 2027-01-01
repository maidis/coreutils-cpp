// nproc — print the number of processing units available.
// C++26 showcase: std::thread::hardware_concurrency, std::from_chars, std::print.

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <print>
#include <span>
#include <string_view>
#include <thread>

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    std::uint64_t ignore = 0;

    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (arg == "--help") {
            std::println("Usage: nproc [--all] [--ignore=N]\nPrint the number of available processing units.");
            return 0;
        }
        if (arg == "--version") { std::println("nproc (coreutils-cpp C++26)"); return 0; }
        if (arg == "--all") continue;
        if (arg.starts_with("--ignore=")) {
            const std::string_view val = arg.substr(9);
            auto [ptr, ec] = std::from_chars(val.data(), val.data() + val.size(), ignore);
            if (ec != std::errc{} || ptr != val.data() + val.size()) {
                std::println(stderr, "nproc: invalid number: '{}'", val);
                return 1;
            }
        } else {
            std::println(stderr, "nproc: unrecognized option '{}'", arg);
            return 1;
        }
    }

    const std::uint64_t count = std::max<std::uint64_t>(1, std::thread::hardware_concurrency());
    const std::uint64_t result = (ignore >= count) ? 1 : (count - ignore);
    std::println("{}", result);
    return 0;
}
