// ============================================================================
// nproc — print the number of processing units available (GNU Coreutils)
// ============================================================================
//
// Utility overview:
//   Prints the number of processing units available to the current process,
//   which may be fewer than the number of online/installed processors due to
//   CPU affinity masks or OpenMP environment constraints (`OMP_NUM_THREADS`
//   and `OMP_THREAD_LIMIT`), without linking against OpenMP.
//
// Key Modern C++26 concepts demonstrated:
//   - `std::optional` for clean representation of optional environment limits.
//   - `std::from_chars` / `coreutils::parse::parse_uint64` for fast,
//     locale-independent strict integer parsing.
//   - `std::println` and `std::expected` for concise CLI error handling.
//
// Algorithm design:
//   1. Parse `--all`, `--ignore=N`, `--help`, and `--version`.
//   2. When `--all` is set, query `available_processors(true)` directly.
//   3. Otherwise, inspect `OMP_THREAD_LIMIT` and `OMP_NUM_THREADS` (parsing
//      the first positive integer before any comma/whitespace, matching
//      gnulib's `parse_omp_threads`):
//      - If `OMP_NUM_THREADS` yields a positive value, use it clamped by
//        `OMP_THREAD_LIMIT` (if valid).
//      - Otherwise use `available_processors(false)` clamped by
//        `OMP_THREAD_LIMIT` (if valid).
//   4. Subtract `ignore` while clamping the final result to at least 1.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <limits>
#include <optional>
#include <print>
#include <string>
#include <string_view>

namespace {

enum OptionId : int {
    kOptAll = 256,
    kOptIgnore,
    kOptHelp,
    kOptVersion,
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]...", prog);
    std::println("Print the number of processing units available to the current process,");
    std::println("which may be less than the number of online processors");
    std::println("");
    std::println("      --all      print the number of installed processors");
    std::println("      --ignore=N  if possible, exclude N processing units");
    std::println("      --help     display this help and exit");
    std::println("      --version  output version information and exit");
}

/// Parse an OpenMP thread count environment variable following gnulib semantics:
/// skips leading ASCII whitespace, parses a positive unsigned integer, and
/// requires the remainder to be empty, whitespace, or start with ',' (for
/// nested `OMP_NUM_THREADS` lists like "4,2"). Returns nullopt if unset/invalid.
std::optional<std::uint64_t> parse_omp_threads(std::optional<std::string> env_val) {
    if (!env_val) {
        return std::nullopt;
    }

    std::string_view sv(*env_val);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) {
        sv.remove_prefix(1);
    }
    if (sv.empty() || !std::isdigit(static_cast<unsigned char>(sv.front()))) {
        return std::nullopt;
    }

    std::uint64_t value = 0;
    const char* begin = sv.data();
    const char* end = sv.data() + sv.size();
    auto [ptr, ec] = std::from_chars(begin, end, value, 10);

    if (ec == std::errc::result_out_of_range) {
        value = std::numeric_limits<std::uint64_t>::max();
        // Advance past remaining digits to validate trailing delimiter.
        ptr = begin;
        while (ptr < end && std::isdigit(static_cast<unsigned char>(*ptr))) {
            ++ptr;
        }
    } else if (ec != std::errc{}) {
        return std::nullopt;
    }

    if (value == 0) {
        return std::nullopt;
    }

    // Trailing characters must be empty, whitespace, or comma.
    if (ptr < end && *ptr != ',' && !std::isspace(static_cast<unsigned char>(*ptr))) {
        return std::nullopt;
    }

    return value;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);

    const std::string prog = coreutils::args::program_name(argc, argv, "nproc");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;

    static constexpr std::array<OptionSpec, 4> kOptions{{
        {'\0', "all",     ArgRequirement::None,     kOptAll},
        {'\0', "ignore",  ArgRequirement::Required, kOptIgnore},
        {'\0', "help",    ArgRequirement::None,     kOptHelp},
        {'\0', "version", ArgRequirement::None,     kOptVersion},
    }};

    auto parsed = coreutils::args::parse(argc, argv, kOptions);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->has_id(kOptHelp)) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kOptVersion)) {
        coreutils::print_version("nproc");
        return coreutils::exit_code::kSuccess;
    }

    if (!parsed->operands.empty()) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands.front());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const bool show_all = parsed->has_id(kOptAll);
    std::uint64_t ignore_count = 0;

    for (const auto& opt : parsed->options) {
        if (opt.id == kOptIgnore && opt.value) {
            // Trim leading/trailing whitespace just as GNU xstrtoumax does.
            std::string_view sv(*opt.value);
            while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) {
                sv.remove_prefix(1);
            }
            auto num = coreutils::parse::parse_uint64(sv, 10);
            if (!num) {
                coreutils::error_msg(prog, "invalid number: '{}'", *opt.value);
                return coreutils::exit_code::kFailure;
            }
            ignore_count = *num;
        }
    }

    std::uint64_t nproc = 1;
    if (show_all) {
        nproc = static_cast<std::uint64_t>(coreutils::platform::available_processors(true));
    } else {
        const auto omp_limit = parse_omp_threads(coreutils::platform::get_env_var("OMP_THREAD_LIMIT"));
        const auto omp_num   = parse_omp_threads(coreutils::platform::get_env_var("OMP_NUM_THREADS"));

        if (omp_num) {
            nproc = *omp_num;
        } else {
            nproc = static_cast<std::uint64_t>(coreutils::platform::available_processors(false));
        }

        if (omp_limit) {
            nproc = std::min(nproc, *omp_limit);
        }
    }

    if (ignore_count >= nproc) {
        nproc = 1;
    } else {
        nproc -= ignore_count;
    }
    nproc = std::max<std::uint64_t>(nproc, 1);

    std::println("{}", nproc);
    return coreutils::exit_code::kSuccess;
}
