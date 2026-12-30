#include "coreutils/parse.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <format>
#include <limits>
#include <sstream>

namespace coreutils::parse {

std::expected<std::int64_t, std::string> parse_int64(std::string_view s, int base) {
    if (s.empty()) return std::unexpected("empty integer");
    std::size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    std::size_t end = s.size();
    while (end > i && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    s = s.substr(i, end - i);
    if (s.empty()) return std::unexpected("empty integer");
    if (s[0] == '+') s.remove_prefix(1);
    if (s.empty()) return std::unexpected("invalid integer");

    std::int64_t value = 0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value, base);
    if (ec == std::errc::result_out_of_range) {
        return std::unexpected(std::format("integer out of range: '{}'", s));
    }
    if (ec != std::errc{} || ptr != s.data() + s.size()) {
        return std::unexpected(std::format("invalid integer: '{}'", s));
    }
    return value;
}

std::expected<std::uint64_t, std::string> parse_uint64(std::string_view s, int base) {
    if (s.empty()) return std::unexpected("empty unsigned integer");
    std::size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    std::size_t end = s.size();
    while (end > i && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    s = s.substr(i, end - i);
    if (s.empty()) return std::unexpected("empty unsigned integer");
    if (s[0] == '+') s.remove_prefix(1);
    if (s.empty()) return std::unexpected("invalid unsigned integer");

    std::uint64_t value = 0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value, base);
    if (ec == std::errc::result_out_of_range) {
        return std::unexpected(std::format("unsigned integer out of range: '{}'", s));
    }
    if (ec != std::errc{} || ptr != s.data() + s.size()) {
        return std::unexpected(std::format("invalid unsigned integer: '{}'", s));
    }
    return value;
}

namespace {

template <typename T>
concept HasFloatFromChars = requires(const char* p, T& v) {
    std::from_chars(p, p, v, std::chars_format::general);
};

template <typename T = double>
std::expected<T, std::string> parse_float_impl(std::string_view orig, std::string_view s, bool neg) {
    if constexpr (HasFloatFromChars<T>) {
        T val = 0.0;
        std::from_chars_result res{};
        if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
            const std::string_view hex = s.substr(2);
            res = std::from_chars(hex.data(), hex.data() + hex.size(), val, std::chars_format::hex);
            if (res.ptr != hex.data() + hex.size() || res.ptr == hex.data()) {
                return std::unexpected(std::format("invalid floating point argument: '{}'", orig));
            }
        } else {
            res = std::from_chars(s.data(), s.data() + s.size(), val, std::chars_format::general);
            if (res.ptr != s.data() + s.size() || res.ptr == s.data()) {
                return std::unexpected(std::format("invalid floating point argument: '{}'", orig));
            }
        }
        if (res.ec == std::errc::result_out_of_range) {
            val = (val == 0.0) ? 0.0 : std::numeric_limits<T>::infinity();
        } else if (res.ec != std::errc{}) {
            return std::unexpected(std::format("invalid floating point argument: '{}'", orig));
        }
        return neg ? -val : val;
    } else {
        // Fallback for older Apple libc++ (e.g. Xcode 16.x) lacking floating-point std::from_chars
        std::string copy(s);
        char* endptr = nullptr;
        errno = 0;
        const T val = static_cast<T>(std::strtod(copy.c_str(), &endptr));
        if (endptr != copy.c_str() + copy.size() || endptr == copy.c_str()) {
            return std::unexpected(std::format("invalid floating point argument: '{}'", orig));
        }
        return neg ? -val : val;
    }
}

} // namespace

std::expected<double, std::string> parse_double(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    if (s.empty()) return std::unexpected("empty number");

    const std::string_view orig = s;
    bool neg = false;
    if (s[0] == '+') {
        s.remove_prefix(1);
    } else if (s[0] == '-') {
        neg = true;
        s.remove_prefix(1);
    }
    if (s.empty()) return std::unexpected(std::format("invalid floating point argument: '{}'", orig));

    return parse_float_impl<double>(orig, s, neg);
}

std::expected<std::uint64_t, std::string> parse_size(std::string_view s) {
    if (s.empty()) return std::unexpected("empty size");
    std::size_t pos = 0;
    if (s[0] == '+') ++pos;
    std::size_t num_end = pos;
    while (num_end < s.size() && std::isdigit(static_cast<unsigned char>(s[num_end]))) {
        ++num_end;
    }
    if (num_end == pos) {
        return std::unexpected(std::format("invalid size: '{}'", s));
    }

    auto base_val = parse_uint64(s.substr(pos, num_end - pos));
    if (!base_val) return std::unexpected(base_val.error());

    const std::string_view suffix = s.substr(num_end);
    if (suffix.empty()) return *base_val;

    auto mul_pow = [](std::uint64_t factor, int power) -> std::uint64_t {
        std::uint64_t r = 1;
        for (int k = 0; k < power; ++k) r *= factor;
        return r;
    };

    std::uint64_t mult = 1;
    if (suffix == "c") mult = 1;
    else if (suffix == "w") mult = 2;
    else if (suffix == "b") mult = 512;
    else if (suffix == "kB") mult = 1000ULL;
    else if (suffix == "K" || suffix == "k" || suffix == "KiB") mult = 1024ULL;
    else if (suffix == "MB") mult = mul_pow(1000ULL, 2);
    else if (suffix == "M" || suffix == "MiB") mult = mul_pow(1024ULL, 2);
    else if (suffix == "GB") mult = mul_pow(1000ULL, 3);
    else if (suffix == "G" || suffix == "GiB") mult = mul_pow(1024ULL, 3);
    else if (suffix == "TB") mult = mul_pow(1000ULL, 4);
    else if (suffix == "T" || suffix == "TiB") mult = mul_pow(1024ULL, 4);
    else if (suffix == "PB") mult = mul_pow(1000ULL, 5);
    else if (suffix == "P" || suffix == "PiB") mult = mul_pow(1024ULL, 5);
    else if (suffix == "EB") mult = mul_pow(1000ULL, 6);
    else if (suffix == "E" || suffix == "EiB") mult = mul_pow(1024ULL, 6);
    else {
        return std::unexpected(std::format("invalid suffix in size: '{}'", s));
    }

    if (*base_val > std::numeric_limits<std::uint64_t>::max() / mult) {
        return std::unexpected(std::format("size overflow: '{}'", s));
    }
    return *base_val * mult;
}

std::expected<double, std::string> parse_duration_seconds(std::string_view s) {
    if (s.empty()) return std::unexpected("invalid time interval ''");
    double multiplier = 1.0;
    std::string_view num_part = s;

    const char last = s.back();
    if (last == 's' || last == 'm' || last == 'h' || last == 'd') {
        num_part = s.substr(0, s.size() - 1);
        switch (last) {
            case 's': multiplier = 1.0; break;
            case 'm': multiplier = 60.0; break;
            case 'h': multiplier = 3600.0; break;
            case 'd': multiplier = 86400.0; break;
        }
    }

    auto val = parse_double(num_part);
    if (!val || std::isnan(*val) || *val < 0.0) {
        return std::unexpected(std::format("invalid time interval '{}'", s));
    }
    return *val * multiplier;
}

std::expected<std::uint32_t, std::string>
apply_chmod_mode(std::string_view mode_spec, std::uint32_t current_mode, bool is_dir, std::uint32_t umask_val) {
    if (mode_spec.empty()) {
        return std::unexpected("invalid mode: ''");
    }

    // Octal mode check: all digits in '0'..'7'
    const bool all_octal = std::ranges::all_of(mode_spec, [](char c) { return c >= '0' && c <= '7'; });
    if (all_octal) {
        if (mode_spec.size() > 4 && mode_spec.find_first_not_of('0') != std::string_view::npos &&
            mode_spec.size() - mode_spec.find_first_not_of('0') > 4) {
            return std::unexpected(std::format("invalid mode: '{}'", mode_spec));
        }
        auto val = parse_uint64(mode_spec, 8);
        if (!val || *val > 07777) {
            return std::unexpected(std::format("invalid mode: '{}'", mode_spec));
        }
        return static_cast<std::uint32_t>(*val);
    }

    // Symbolic mode: comma-separated clauses [ugoa]*([+-=][rwxXstugo]*)+
    std::uint32_t mode = current_mode & 07777U;
    std::size_t pos = 0;

    while (pos <= mode_spec.size()) {
        std::size_t comma = mode_spec.find(',', pos);
        if (comma == std::string_view::npos) comma = mode_spec.size();
        const std::string_view clause = mode_spec.substr(pos, comma - pos);
        if (clause.empty()) {
            return std::unexpected(std::format("invalid mode: '{}'", mode_spec));
        }

        std::size_t idx = 0;
        bool who_u = false, who_g = false, who_o = false, who_specified = false;
        while (idx < clause.size()) {
            const char c = clause[idx];
            if (c == 'u') { who_u = true; who_specified = true; ++idx; }
            else if (c == 'g') { who_g = true; who_specified = true; ++idx; }
            else if (c == 'o') { who_o = true; who_specified = true; ++idx; }
            else if (c == 'a') { who_u = who_g = who_o = true; who_specified = true; ++idx; }
            else break;
        }
        if (!who_specified) {
            who_u = who_g = who_o = true;
        }
        if (idx >= clause.size() || (clause[idx] != '+' && clause[idx] != '-' && clause[idx] != '=')) {
            return std::unexpected(std::format("invalid mode: '{}'", mode_spec));
        }

        while (idx < clause.size()) {
            const char op = clause[idx++];
            if (op != '+' && op != '-' && op != '=') {
                return std::unexpected(std::format("invalid mode: '{}'", mode_spec));
            }

            std::uint32_t perm_bits = 0; // rwx in 3-bit slot
            bool set_suid = false, set_sgid = false, set_sticky = false;
            bool copied = false;

            while (idx < clause.size() && clause[idx] != '+' && clause[idx] != '-' && clause[idx] != '=') {
                const char p = clause[idx++];
                switch (p) {
                    case 'r': perm_bits |= 04; break;
                    case 'w': perm_bits |= 02; break;
                    case 'x': perm_bits |= 01; break;
                    case 'X':
                        if (is_dir || (mode & 0111U) != 0) perm_bits |= 01;
                        break;
                    case 's':
                        if (who_u) set_suid = true;
                        if (who_g) set_sgid = true;
                        break;
                    case 't':
                        set_sticky = true;
                        break;
                    case 'u':
                        if (!copied) { perm_bits |= (mode >> 6) & 07U; copied = true; }
                        else return std::unexpected(std::format("invalid mode: '{}'", mode_spec));
                        break;
                    case 'g':
                        if (!copied) { perm_bits |= (mode >> 3) & 07U; copied = true; }
                        else return std::unexpected(std::format("invalid mode: '{}'", mode_spec));
                        break;
                    case 'o':
                        if (!copied) { perm_bits |= mode & 07U; copied = true; }
                        else return std::unexpected(std::format("invalid mode: '{}'", mode_spec));
                        break;
                    default:
                        return std::unexpected(std::format("invalid mode: '{}'", mode_spec));
                }
            }

            std::uint32_t value_mask = 0;
            if (who_u) { value_mask |= (perm_bits << 6); }
            if (who_g) { value_mask |= (perm_bits << 3); }
            if (who_o) { value_mask |= perm_bits; }

            if (!who_specified) {
                value_mask &= ~umask_val;
            }
            if (set_suid) { value_mask |= 04000U; }
            if (set_sgid) { value_mask |= 02000U; }
            if (set_sticky) { value_mask |= 01000U; }

            if (op == '+') {
                mode |= value_mask;
            } else if (op == '-') {
                mode &= ~value_mask;
            } else { // '='
                if (who_u) mode &= ~04700U;
                if (who_g) mode &= ~02070U;
                if (who_o) mode &= ~01007U;
                if (!who_specified) {
                    // Preserve bits masked by umask? POSIX says '=' clears all non-masked bits
                    mode &= (umask_val & 0777U);
                }
                mode |= value_mask;
            }
        }

        if (comma == mode_spec.size()) break;
        pos = comma + 1;
    }

    return mode;
}

namespace {

/// Pure C++20/26 <chrono> UTC calendar-to-epoch conversion (no platform timegm/#ifdef needed).
std::int64_t utc_to_epoch(int year, unsigned mon, unsigned day, int hour, int min, int sec) noexcept {
    using namespace std::chrono;
    const sys_days sd{std::chrono::year{year} / std::chrono::month{mon} / std::chrono::day{day}};
    const sys_seconds tp = sd + hours{hour} + minutes{min} + seconds{sec};
    return tp.time_since_epoch().count();
}

/// Consume an unsigned integer prefix of length in [min_digits, max_digits] using std::from_chars.
bool consume_uint(std::string_view& sv, int& out, std::size_t min_digits = 1, std::size_t max_digits = 9) noexcept {
    std::size_t n = 0;
    while (n < sv.size() && n < max_digits && std::isdigit(static_cast<unsigned char>(sv[n]))) {
        ++n;
    }
    if (n < min_digits) return false;
    int v = 0;
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + n, v);
    if (ec != std::errc{} || ptr != sv.data() + n) return false;
    out = v;
    sv.remove_prefix(n);
    return true;
}

std::tm localtime_portable(std::time_t t) {
    std::tm out{};
#if defined(_WIN32)
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}

} // namespace

std::expected<Timestamp, std::string>
parse_date_string(std::string_view s, std::optional<Timestamp> now_opt) {
    // Trim whitespace
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);

    Timestamp now{};
    if (now_opt) {
        now = *now_opt;
    } else {
        auto tp = std::chrono::system_clock::now();
        auto secs = std::chrono::floor<std::chrono::seconds>(tp);
        auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(tp - secs);
        now.seconds = secs.time_since_epoch().count();
        now.nanoseconds = static_cast<std::int32_t>(ns.count());
    }

    if (s.empty()) {
        // GNU date -d "" returns midnight today
        std::tm lt = localtime_portable(static_cast<std::time_t>(now.seconds));
        lt.tm_hour = 0; lt.tm_min = 0; lt.tm_sec = 0; lt.tm_isdst = -1;
        return Timestamp{static_cast<std::int64_t>(std::mktime(&lt)), 0};
    }

    // @epoch[.nanos]
    if (s.starts_with('@')) {
        std::string_view rest = s.substr(1);
        std::size_t dot = rest.find('.');
        auto sec = parse_int64(dot == std::string_view::npos ? rest : rest.substr(0, dot));
        if (!sec) return std::unexpected(std::format("invalid date '{}'", s));
        std::int32_t nsec = 0;
        if (dot != std::string_view::npos) {
            std::string frac(rest.substr(dot + 1));
            if (frac.size() > 9) frac.resize(9);
            while (frac.size() < 9) frac.push_back('0');
            auto nf = parse_int64(frac);
            if (!nf || *nf < 0) return std::unexpected(std::format("invalid date '{}'", s));
            nsec = static_cast<std::int32_t>(*nf);
        }
        return Timestamp{*sec, nsec};
    }

    // Lowercase copy for keyword / relative matching
    std::string lower(s);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (lower == "now") return now;
    if (lower == "today") return now;
    if (lower == "yesterday") return Timestamp{now.seconds - 86400, now.nanoseconds};
    if (lower == "tomorrow") return Timestamp{now.seconds + 86400, now.nanoseconds};

    // Weekday names: "monday", "next friday", "last tuesday", "this sunday"
    {
        auto parse_weekday = [](std::string_view w) noexcept -> int {
            if (w == "sun" || w == "sunday") return 0;
            if (w == "mon" || w == "monday") return 1;
            if (w == "tue" || w == "tues" || w == "tuesday") return 2;
            if (w == "wed" || w == "wednesday") return 3;
            if (w == "thu" || w == "thur" || w == "thurs" || w == "thursday") return 4;
            if (w == "fri" || w == "friday") return 5;
            if (w == "sat" || w == "saturday") return 6;
            return -1;
        };
        std::istringstream wiss(lower);
        std::string w1, w2, w3;
        if (wiss >> w1 && !(wiss >> w2)) {
            const int target_wd = parse_weekday(w1);
            if (target_wd >= 0) {
                std::tm lt = localtime_portable(static_cast<std::time_t>(now.seconds));
                int diff = (target_wd - lt.tm_wday + 7) % 7;
                lt.tm_mday += diff;
                lt.tm_hour = 0; lt.tm_min = 0; lt.tm_sec = 0; lt.tm_isdst = -1;
                return Timestamp{static_cast<std::int64_t>(std::mktime(&lt)), 0};
            }
        } else {
            wiss.clear();
            wiss.str(lower);
            if ((wiss >> w1 >> w2) && !(wiss >> w3)) {
                const int target_wd = parse_weekday(w2);
                if (target_wd >= 0 && (w1 == "next" || w1 == "last" || w1 == "this")) {
                    std::tm lt = localtime_portable(static_cast<std::time_t>(now.seconds));
                    int diff = (target_wd - lt.tm_wday + 7) % 7;
                    if (w1 == "next" && diff == 0) diff = 7;
                    else if (w1 == "last") diff = (diff == 0) ? -7 : (diff - 7);
                    lt.tm_mday += diff;
                    lt.tm_hour = 0; lt.tm_min = 0; lt.tm_sec = 0; lt.tm_isdst = -1;
                    return Timestamp{static_cast<std::int64_t>(std::mktime(&lt)), 0};
                }
            }
        }
    }

    // Relative offset: e.g. "+2 days", "-3 hours", "5 minutes ago", "1 week"
    {
        std::istringstream iss(lower);
        std::string tok1, tok2, tok3;
        if (iss >> tok1 >> tok2) {
            bool ago = false;
            if (iss >> tok3) {
                if (tok3 == "ago") ago = true;
                else tok3 = "INVALID";
            }
            if (tok3 != "INVALID") {
                std::int64_t qty = 0;
                bool ok_qty = false;
                if (tok1 == "next") { qty = 1; ok_qty = true; }
                else if (tok1 == "last") { qty = -1; ok_qty = true; }
                else if (auto n = parse_int64(tok1)) { qty = *n; ok_qty = true; }

                if (ok_qty) {
                    if (ago) qty = -qty;
                    std::tm lt = localtime_portable(static_cast<std::time_t>(now.seconds));
                    lt.tm_isdst = -1;
                    if (tok2 == "second" || tok2 == "seconds" || tok2 == "sec" || tok2 == "secs") {
                        return Timestamp{now.seconds + qty, now.nanoseconds};
                    } else if (tok2 == "minute" || tok2 == "minutes" || tok2 == "min" || tok2 == "mins") {
                        return Timestamp{now.seconds + qty * 60, now.nanoseconds};
                    } else if (tok2 == "hour" || tok2 == "hours" || tok2 == "hr" || tok2 == "hrs") {
                        return Timestamp{now.seconds + qty * 3600, now.nanoseconds};
                    } else if (tok2 == "day" || tok2 == "days") {
                        lt.tm_mday += static_cast<int>(qty);
                        return Timestamp{static_cast<std::int64_t>(std::mktime(&lt)), now.nanoseconds};
                    } else if (tok2 == "week" || tok2 == "weeks") {
                        lt.tm_mday += static_cast<int>(qty * 7);
                        return Timestamp{static_cast<std::int64_t>(std::mktime(&lt)), now.nanoseconds};
                    } else if (tok2 == "month" || tok2 == "months") {
                        lt.tm_mon += static_cast<int>(qty);
                        return Timestamp{static_cast<std::int64_t>(std::mktime(&lt)), now.nanoseconds};
                    } else if (tok2 == "year" || tok2 == "years") {
                        lt.tm_year += static_cast<int>(qty);
                        return Timestamp{static_cast<std::int64_t>(std::mktime(&lt)), now.nanoseconds};
                    }
                }
            }
        }
    }

    // ISO-8601 parsing: YYYY-MM-DD([T ]HH:MM(:SS(.nnnnnnnnn)?)?(Z|[+-]HH:?MM)?)?
    {
        std::string_view cur = s;
        int year = 0, mon = 1, day = 1, hour = 0, min = 0, sec = 0;
        if (consume_uint(cur, year, 4, 4) && cur.starts_with('-') &&
            (cur.remove_prefix(1), consume_uint(cur, mon, 1, 2)) && cur.starts_with('-') &&
            (cur.remove_prefix(1), consume_uint(cur, day, 1, 2))) {
            std::int32_t nsec = 0;
            bool is_utc = false;
            bool has_tz = false;
            int tz_offset_sec = 0;

            if (!cur.empty() && (cur[0] == 'T' || cur[0] == 't' || cur[0] == ' ')) {
                cur.remove_prefix(1);
                while (!cur.empty() && cur[0] == ' ') cur.remove_prefix(1);
                if (consume_uint(cur, hour, 1, 2) && cur.starts_with(':')) {
                    cur.remove_prefix(1);
                    consume_uint(cur, min, 1, 2);
                    if (cur.starts_with(':')) {
                        cur.remove_prefix(1);
                        consume_uint(cur, sec, 1, 2);
                        if (cur.starts_with('.')) {
                            cur.remove_prefix(1);
                            std::string frac;
                            while (!cur.empty() && std::isdigit(static_cast<unsigned char>(cur[0]))) {
                                if (frac.size() < 9) frac.push_back(cur[0]);
                                cur.remove_prefix(1);
                            }
                            while (frac.size() < 9) frac.push_back('0');
                            if (auto nf = parse_int64(frac)) nsec = static_cast<std::int32_t>(*nf);
                        }
                    }
                }
            }

            while (!cur.empty() && cur[0] == ' ') cur.remove_prefix(1);
            if (!cur.empty()) {
                if (cur[0] == 'Z' || cur[0] == 'z') {
                    is_utc = true;
                    has_tz = true;
                } else if (cur[0] == '+' || cur[0] == '-') {
                    const int sign = (cur[0] == '-') ? -1 : 1;
                    cur.remove_prefix(1);
                    int tzh = 0, tzm = 0;
                    if (consume_uint(cur, tzh, 2, 2)) {
                        if (cur.starts_with(':')) cur.remove_prefix(1);
                        consume_uint(cur, tzm, 2, 2);
                        tz_offset_sec = sign * (tzh * 3600 + tzm * 60);
                        has_tz = true;
                    }
                }
            }

            if (is_utc || has_tz) {
                const std::int64_t t = utc_to_epoch(year, static_cast<unsigned>(mon),
                                                    static_cast<unsigned>(day), hour, min, sec) - tz_offset_sec;
                return Timestamp{t, nsec};
            }
            std::tm tm_val{};
            tm_val.tm_year = year - 1900;
            tm_val.tm_mon = mon - 1;
            tm_val.tm_mday = day;
            tm_val.tm_hour = hour;
            tm_val.tm_min = min;
            tm_val.tm_sec = sec;
            tm_val.tm_isdst = -1;
            return Timestamp{static_cast<std::int64_t>(std::mktime(&tm_val)), nsec};
        }
    }

    // Time-only HH:MM(:SS)? -> today at that time
    {
        std::string_view cur = s;
        int h = 0, m = 0, sec = 0;
        if (consume_uint(cur, h, 1, 2) && cur.starts_with(':')) {
            cur.remove_prefix(1);
            if (consume_uint(cur, m, 1, 2)) {
                bool ok = true;
                if (cur.starts_with(':')) {
                    cur.remove_prefix(1);
                    ok = consume_uint(cur, sec, 1, 2);
                }
                if (ok && cur.empty()) {
                    std::tm lt = localtime_portable(static_cast<std::time_t>(now.seconds));
                    lt.tm_hour = h;
                    lt.tm_min = m;
                    lt.tm_sec = sec;
                    lt.tm_isdst = -1;
                    return Timestamp{static_cast<std::int64_t>(std::mktime(&lt)), 0};
                }
            }
        }
    }

    return std::unexpected(std::format("invalid date '{}'", s));
}

namespace {

void append_utf8(std::string& out, std::uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

int hex_val(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

} // namespace

std::string unescape_string(std::string_view s, bool octal_zero_prefix, bool* stopped) {
    std::string out;
    out.reserve(s.size());
    if (stopped) *stopped = false;

    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 >= s.size()) {
            out.push_back(s[i]);
            continue;
        }
        const char next = s[++i];
        switch (next) {
            case '\\': out.push_back('\\'); break;
            case 'a': out.push_back('\a'); break;
            case 'b': out.push_back('\b'); break;
            case 'c':
                if (stopped) *stopped = true;
                return out;
            case 'e':
            case 'E': out.push_back('\x1B'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'v': out.push_back('\v'); break;
            case 'x': {
                int v = 0, digits = 0;
                while (digits < 2 && i + 1 < s.size()) {
                    int h = hex_val(s[i + 1]);
                    if (h < 0) break;
                    v = (v << 4) | h;
                    ++i;
                    ++digits;
                }
                if (digits > 0) out.push_back(static_cast<char>(v));
                else { out.push_back('\\'); out.push_back('x'); }
                break;
            }
            case 'u':
            case 'U': {
                const int want = (next == 'u') ? 4 : 8;
                std::uint32_t cp = 0;
                int digits = 0;
                while (digits < want && i + 1 < s.size()) {
                    int h = hex_val(s[i + 1]);
                    if (h < 0) break;
                    cp = (cp << 4) | static_cast<std::uint32_t>(h);
                    ++i;
                    ++digits;
                }
                if (digits > 0) append_utf8(out, cp);
                else { out.push_back('\\'); out.push_back(next); }
                break;
            }
            default: {
                if (octal_zero_prefix && next == '0') {
                    int v = 0, digits = 0;
                    while (digits < 3 && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '7') {
                        v = (v << 3) | (s[++i] - '0');
                        ++digits;
                    }
                    out.push_back(static_cast<char>(v & 0xFF));
                } else if (!octal_zero_prefix && next >= '0' && next <= '7') {
                    int v = next - '0';
                    int digits = 1;
                    while (digits < 3 && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '7') {
                        v = (v << 3) | (s[++i] - '0');
                        ++digits;
                    }
                    out.push_back(static_cast<char>(v & 0xFF));
                } else {
                    out.push_back('\\');
                    out.push_back(next);
                }
                break;
            }
        }
    }
    return out;
}

} // namespace coreutils::parse
