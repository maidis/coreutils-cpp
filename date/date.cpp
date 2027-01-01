// date — print date and time using pure C++26 <chrono> calendar types.
// C++26 showcase: std::chrono::{system_clock, sys_days, year_month_day, weekday, hh_mm_ss},
//                 monadic std::expected (.transform / .or_else), std::from_chars, std::format.

#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>

namespace {

using namespace std::chrono;

std::expected<sys_seconds, std::string> parse_date(std::string_view s) {
    if (s.empty()) return std::unexpected("empty date");

    if (s.starts_with('@')) {
        std::int64_t epoch = 0;
        const std::string_view rest = s.substr(1);
        auto [ptr, ec] = std::from_chars(rest.data(), rest.data() + rest.size(), epoch);
        if (ec != std::errc{} || ptr != rest.data() + rest.size()) {
            return std::unexpected(std::format("invalid epoch '{}'", s));
        }
        return sys_seconds{seconds{epoch}};
    }

    // ISO-8601 UTC: YYYY-MM-DD([T ]HH:MM(:SS)?)?Z?
    auto take_int = [](std::string_view& sv, std::size_t n, int& out) -> bool {
        if (sv.size() < n) return false;
        auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + n, out);
        if (ec != std::errc{} || ptr != sv.data() + n) return false;
        sv.remove_prefix(n);
        return true;
    };

    std::string_view cur = s;
    int y = 0, m = 1, d = 1, hh = 0, mm = 0, ss = 0;
    if (!take_int(cur, 4, y) || !cur.starts_with('-')) return std::unexpected(std::format("invalid date '{}'", s));
    cur.remove_prefix(1);
    if (!take_int(cur, 2, m) || !cur.starts_with('-')) return std::unexpected(std::format("invalid date '{}'", s));
    cur.remove_prefix(1);
    if (!take_int(cur, 2, d)) return std::unexpected(std::format("invalid date '{}'", s));

    if (!cur.empty() && (cur[0] == 'T' || cur[0] == ' ')) {
        cur.remove_prefix(1);
        if (!take_int(cur, 2, hh) || !cur.starts_with(':')) return std::unexpected(std::format("invalid time '{}'", s));
        cur.remove_prefix(1);
        if (!take_int(cur, 2, mm)) return std::unexpected(std::format("invalid time '{}'", s));
        if (cur.starts_with(':')) {
            cur.remove_prefix(1);
            if (!take_int(cur, 2, ss)) return std::unexpected(std::format("invalid time '{}'", s));
        }
    }
    if (cur == "Z" || cur == "z") cur.remove_prefix(1);
    if (!cur.empty()) return std::unexpected(std::format("invalid date '{}'", s));

    const year_month_day ymd{year{y} / month{static_cast<unsigned>(m)} / day{static_cast<unsigned>(d)}};
    if (!ymd.ok()) return std::unexpected(std::format("invalid calendar date '{}'", s));
    return sys_days{ymd} + hours{hh} + minutes{mm} + seconds{ss};
}

std::string format_utc(sys_seconds tp, std::string_view fmt) {
    constexpr std::array<std::string_view, 7> kWdays{"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    constexpr std::array<std::string_view, 12> kMonths{
        "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };

    const auto dp = floor<days>(tp);
    const year_month_day ymd{dp};
    const weekday wd{dp};
    const hh_mm_ss hms{tp - dp};
    const int yr = static_cast<int>(ymd.year());
    const unsigned mo = static_cast<unsigned>(ymd.month());
    const unsigned dy = static_cast<unsigned>(ymd.day());

    std::string out;
    for (std::size_t i = 0; i < fmt.size(); ++i) {
        if (fmt[i] != '%' || i + 1 >= fmt.size()) {
            out.push_back(fmt[i]);
            continue;
        }
        switch (fmt[++i]) {
            case 'Y': out += std::format("{:04d}", yr); break;
            case 'm': out += std::format("{:02d}", mo); break;
            case 'd': out += std::format("{:02d}", dy); break;
            case 'H': out += std::format("{:02}", hms.hours().count()); break;
            case 'M': out += std::format("{:02}", hms.minutes().count()); break;
            case 'S': out += std::format("{:02}", hms.seconds().count()); break;
            case 'F': out += std::format("{:04d}-{:02d}-{:02d}", yr, mo, dy); break;
            case 'T': out += std::format("{:02}:{:02}:{:02}", hms.hours().count(), hms.minutes().count(), hms.seconds().count()); break;
            case 'a': out += kWdays[wd.c_encoding()]; break;
            case 'b': out += kMonths[mo - 1]; break;
            case 's': out += std::to_string(tp.time_since_epoch().count()); break;
            case 'Z': out += "UTC"; break;
            case '%': out.push_back('%'); break;
            default:  out.push_back('%'); out.push_back(fmt[i]); break;
        }
    }
    return out;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    std::optional<std::string_view> date_str;
    std::string_view fmt = "%a %b %d %H:%M:%S %Z %Y";

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: date [-u] [-d @EPOCH|ISO-8601] [+FORMAT]\nDisplay UTC date and time via C++26 <chrono>.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("date (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-u" || arg == "--utc")) continue;
        if (!opts_done && (arg == "-I" || arg == "--iso-8601")) { fmt = "%Y-%m-%d"; continue; }
        if (!opts_done && (arg == "-d" || arg == "--date") && i + 1 < args.size()) { date_str = args[++i]; continue; }
        if (arg.starts_with('+')) { fmt = arg.substr(1); continue; }
        std::println(stderr, "date: invalid operand '{}'", arg);
        return 1;
    }

    const auto tp = date_str
        ? parse_date(*date_str)
        : std::expected<sys_seconds, std::string>{floor<seconds>(system_clock::now())};

    return tp
        .transform([&](sys_seconds t) {
            std::println("{}", format_utc(t, fmt));
            return 0;
        })
        .or_else([](std::string_view err) -> std::expected<int, std::string> {
            std::println(stderr, "date: {}", err);
            return 1;
        })
        .value();
}
