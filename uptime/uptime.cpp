// ============================================================================
// uptime — tell how long the system has been running (GNU Coreutils drop-in)
// ============================================================================
//
// Utility overview:
//   Displays the current local time, how long the system has been running,
//   how many users are currently logged on, and the 1-, 5-, and 15-minute
//   system load averages. Also supports `-p/--pretty` for human-readable
//   duration formatting and `-s/--since` for the ISO boot timestamp.
//
// Key Modern C++26 concepts demonstrated:
//   - `std::chrono::system_clock` with thread-safe local time conversion
//     (`localtime_r` on POSIX, `localtime_s` on Windows).
//   - `std::format` / `std::println` for exact GNU column & floating-point
//     formatting (`{:.2f}`).
//   - `std::expected` error handling from `coreutils::platform::get_uptime_info`.
//
// Algorithm design:
//   1. Parse `-p/--pretty`, `-s/--since`, `--help`, and `--version`.
//   2. Query `coreutils::platform::get_uptime_info()` (sysctl `KERN_BOOTTIME`
//      on macOS, `sysinfo(2)` on Linux, `GetTickCount64` on Windows).
//   3. Format according to the selected mode:
//      - `-s/--since`: subtract `uptime_seconds` from `now` and format as
//        `YYYY-MM-DD HH:MM:SS`.
//      - `-p/--pretty`: decompose seconds into weeks, days, hours, minutes
//        and join non-zero parts with `", "` (or `"up 0 minutes"`).
//      - default: ` HH:MM:SS up [X day(s), ]HH:MM|M min, N user(s)[, load average: a, b, c]`.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum OptionId : int {
    kOptHelp = 256,
    kOptVersion,
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]", prog);
    std::println("Print the current time, the length of time the system has been up,");
    std::println("the number of users on the system, and the average number of jobs");
    std::println("in the run queue over the last 1, 5 and 15 minutes.");
    std::println("");
    std::println("  -p, --pretty   show uptime in pretty format");
    std::println("  -s, --since    system up since, in yyyy-mm-dd HH:MM:SS format");
    std::println("      --help     display this help and exit");
    std::println("      --version  output version information and exit");
}

std::optional<std::tm> to_local_tm(std::time_t t) noexcept {
    std::tm out{};
#if defined(_WIN32)
    if (localtime_s(&out, &t) != 0) {
        return std::nullopt;
    }
#else
    if (::localtime_r(&t, &out) == nullptr) {
        return std::nullopt;
    }
#endif
    return out;
}

void print_pretty(std::int64_t uptime_seconds) {
    const std::int64_t safe_secs = std::max<std::int64_t>(0, uptime_seconds);
    const std::int64_t total_mins = safe_secs / 60;
    const std::int64_t mins  = total_mins % 60;
    const std::int64_t hours = (total_mins / 60) % 24;
    const std::int64_t total_days = total_mins / (60 * 24);
    const std::int64_t weeks = total_days / 7;
    const std::int64_t days  = total_days % 7;

    std::vector<std::string> parts;
    auto push_unit = [&parts](std::int64_t count, std::string_view singular, std::string_view plural) {
        if (count > 0) {
            parts.push_back(std::format("{} {}", count, count == 1 ? singular : plural));
        }
    };

    push_unit(weeks, "week", "weeks");
    push_unit(days, "day", "days");
    push_unit(hours, "hour", "hours");
    push_unit(mins, "minute", "minutes");

    if (parts.empty()) {
        std::println("up 0 minutes");
        return;
    }

    std::print("up ");
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            std::print(", ");
        }
        std::print("{}", parts[i]);
    }
    std::println("");
}

void print_since(std::time_t now_time, std::int64_t uptime_seconds) {
    const std::time_t boot_time = now_time - static_cast<std::time_t>(std::max<std::int64_t>(0, uptime_seconds));
    const auto tm_opt = to_local_tm(boot_time);
    if (!tm_opt) {
        std::println("1970-01-01 00:00:00");
        return;
    }
    std::println("{:04d}-{:02d}-{:02d} {:02d}:{:02d}:{:02d}",
                 tm_opt->tm_year + 1900,
                 tm_opt->tm_mon + 1,
                 tm_opt->tm_mday,
                 tm_opt->tm_hour,
                 tm_opt->tm_min,
                 tm_opt->tm_sec);
}

void print_default(std::time_t now_time, const coreutils::platform::UptimeInfo& info) {
    if (const auto now_tm = to_local_tm(now_time)) {
        std::print(" {:02d}:{:02d}:{:02d}", now_tm->tm_hour, now_tm->tm_min, now_tm->tm_sec);
    } else {
        std::print(" ??:??:??");
    }

    const std::int64_t safe_secs = std::max<std::int64_t>(0, info.uptime_seconds);
    const std::int64_t total_mins = safe_secs / 60;
    const std::int64_t days  = total_mins / (60 * 24);
    const std::int64_t hours = (total_mins / 60) % 24;
    const std::int64_t mins  = total_mins % 60;

    std::print(" up ");
    if (days > 0) {
        std::print("{} {}, ", days, days == 1 ? "day" : "days");
    }
    if (hours > 0) {
        std::print("{:2d}:{:02d}", hours, mins);
    } else {
        std::print("{} min", mins);
    }

    std::print(",  {} {}", info.logged_in_users, info.logged_in_users == 1 ? "user" : "users");

    if (info.has_load_avg) {
        std::print(",  load average: {:.2f}, {:.2f}, {:.2f}",
                   info.load_avg[0], info.load_avg[1], info.load_avg[2]);
    }
    std::println("");
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);

    const std::string prog = coreutils::args::program_name(argc, argv, "uptime");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;

    static constexpr std::array<OptionSpec, 4> kOptions{{
        {'p', "pretty",  ArgRequirement::None, 0},
        {'s', "since",   ArgRequirement::None, 0},
        {'h', "help",    ArgRequirement::None, kOptHelp},
        {'V', "version", ArgRequirement::None, kOptVersion},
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
        coreutils::print_version("uptime");
        return coreutils::exit_code::kSuccess;
    }

    if (parsed->operands.size() > 1) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[1]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    // If a custom FILE operand was passed, verify it exists (GNU uptime accepts [FILE]).
    if (parsed->operands.size() == 1) {
        if (auto st = coreutils::platform::stat_file(parsed->operands[0]); !st) {
            coreutils::error_msg(prog, "{}", st.error());
            return coreutils::exit_code::kFailure;
        }
    }

    auto info = coreutils::platform::get_uptime_info();
    if (!info) {
        coreutils::error_msg(prog, "couldn't get boot time: {}", info.error());
        return coreutils::exit_code::kFailure;
    }

    const std::time_t now_time = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());

    if (parsed->has('s')) {
        print_since(now_time, info->uptime_seconds);
    } else if (parsed->has('p')) {
        print_pretty(info->uptime_seconds);
    } else {
        print_default(now_time, *info);
    }

    return coreutils::exit_code::kSuccess;
}
