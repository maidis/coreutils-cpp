// ============================================================================
// sleep — delay for a specified amount of time (GNU Coreutils drop-in)
//
// Key Modern C++26 concepts used:
//   - std::chrono steady_clock and duration conversions for accurate delays
//   - std::expected via coreutils::parse::parse_duration_seconds
//   - std::println for clean help/version and stderr diagnostics
//
// Algorithm design:
//   1. Parse --help / --version and ensure at least one duration operand is
//      provided (exit 1 on missing or invalid operand, with zero debug output).
//   2. Validate every NUMBER[SUFFIX] operand (s/m/h/d, floating-point, and inf)
//      before sleeping so all syntax errors are reported up front.
//   3. Sum all durations into a double total_seconds. For infinite or huge
//      durations, sleep in safe bounded chunks (avoiding 64-bit nanosecond
//      overflow); for normal durations, sleep accurately using steady_clock.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <print>
#include <string>
#include <string_view>
#include <thread>

namespace {

using namespace coreutils;

enum OptId : int {
    kHelp = 1000,
    kVersion,
};

constexpr std::array<args::OptionSpec, 2> kOptions{{
    {'\0', "help", args::ArgRequirement::None, kHelp},
    {'\0', "version", args::ArgRequirement::None, kVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} NUMBER[SUFFIX]...", prog);
    std::println("  or:  {} OPTION", prog);
    std::println("Pause for NUMBER seconds.  SUFFIX may be 's' for seconds (the default),");
    std::println("'m' for minutes, 'h' for hours or 'd' for days.  NUMBER need not be an");
    std::println("integer.  Given two or more arguments, pause for the amount of time");
    std::println("specified by the sum of their values.\n");
    std::println("      --help     display this help and exit");
    std::println("      --version  output version information and exit");
}

void sleep_accurately(double seconds) {
    if (seconds <= 0.0) {
        return;
    }

    if (std::isinf(seconds)) {
        for (;;) {
            std::this_thread::sleep_for(std::chrono::hours(24));
        }
    }

    // Sleep in chunks of at most 1 day (86400s) so nanosecond arithmetic never overflows.
    constexpr double kChunkSeconds = 86400.0;
    double remaining = seconds;
    while (remaining > kChunkSeconds) {
        std::this_thread::sleep_for(std::chrono::hours(24));
        remaining -= kChunkSeconds;
    }

    if (remaining > 0.0) {
        const auto dur = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::duration<double>(remaining));
        if (dur.count() > 0) {
            const auto target = std::chrono::steady_clock::now() + dur;
            std::this_thread::sleep_until(target);
        }
    }
}

} // namespace

int main(int argc, char* argv[]) {
    io::init_stdio(false, false);
    const std::string prog = args::program_name(argc, argv, "sleep");

    auto parsed = args::parse(argc, argv, kOptions);
    if (!parsed) {
        error_msg(prog, "{}", parsed.error());
        print_try_help(prog);
        return exit_code::kFailure;
    }

    if (parsed->has_id(kHelp)) {
        print_help(prog);
        return exit_code::kSuccess;
    }
    if (parsed->has_id(kVersion)) {
        print_version("sleep");
        return exit_code::kSuccess;
    }

    if (parsed->operands.empty()) {
        error_msg(prog, "missing operand");
        print_try_help(prog);
        return exit_code::kFailure;
    }

    double total_seconds = 0.0;
    bool ok = true;
    for (const auto& operand : parsed->operands) {
        auto dur = parse::parse_duration_seconds(operand);
        if (!dur) {
            error_msg(prog, "{}", dur.error());
            ok = false;
        } else {
            total_seconds += *dur;
        }
    }

    if (!ok) {
        print_try_help(prog);
        return exit_code::kFailure;
    }

    sleep_accurately(total_seconds);
    return exit_code::kSuccess;
}
