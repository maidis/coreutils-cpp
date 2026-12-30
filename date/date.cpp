// ============================================================================
// date - print or set the system date and time
// ============================================================================
//
// Utility overview:
//   Displays the current time or a parsed timestamp (-d, -f, -r) in local time
//   or UTC (-u) using customizable +FORMAT strings, ISO 8601 (-I), RFC 5322
//   (-R), or RFC 3339 (--rfc-3339). Supports full strftime specifiers plus
//   GNU extensions (%N with optional width, %s, %:z, %::z, %:::z, %q, %P,
//   %k, %l, and %- / %_ / %0 / %^ / %# padding & case modifiers).
//
// Key C++26 concepts & design:
//   - Custom single-pass format engine delegating standard specifiers to
//     std::strftime while implementing GNU extensions and padding flags
//     portably across macOS, Linux, and Windows.
//   - Portable UTC offset derivation via localtime/gmtime + timegm without
//     relying on non-standard tm_gmtoff struct fields.
//   - Flexible date parsing via coreutils::parse::parse_date_string with
//     built-in RFC 2822/5322 fallback parsing.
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
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum OptId {
    kOptHelp = 256,
    kOptVersion,
    kOptRfc3339,
};

constexpr std::array<coreutils::args::OptionSpec, 11> kOptionSpecs = {{
    {'d', "date",       coreutils::args::ArgRequirement::Required, 'd'},
    {'f', "file",       coreutils::args::ArgRequirement::Required, 'f'},
    {'I', "iso-8601",   coreutils::args::ArgRequirement::Optional, 'I'},
    {'R', "rfc-email",  coreutils::args::ArgRequirement::None,     'R'},
    {'\0', "rfc-3339",  coreutils::args::ArgRequirement::Required, kOptRfc3339},
    {'r', "reference",  coreutils::args::ArgRequirement::Required, 'r'},
    {'s', "set",        coreutils::args::ArgRequirement::Required, 's'},
    {'u', "utc",        coreutils::args::ArgRequirement::None,     'u'},
    {'\0', "universal", coreutils::args::ArgRequirement::None,     'u'},
    {'\0', "help",      coreutils::args::ArgRequirement::None,     kOptHelp},
    {'\0', "version",   coreutils::args::ArgRequirement::None,     kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [+FORMAT]", prog);
    std::println("Display date and time in the given FORMAT.");
    std::println("");
    std::println("  -d, --date=STRING          display time described by STRING, not 'now'");
    std::println("  -f, --file=DATEFILE        like --date; once for each line of DATEFILE");
    std::println("  -I[FMT], --iso-8601[=FMT]  output date/time in ISO 8601 format.");
    std::println("                               FMT='date' (default), 'hours', 'minutes',");
    std::println("                               'seconds', or 'ns'");
    std::println("  -R, --rfc-email            output date and time in RFC 5322 format");
    std::println("      --rfc-3339=FMT         output date/time in RFC 3339 format.");
    std::println("                               FMT='date', 'seconds', or 'ns'");
    std::println("  -r, --reference=FILE       display the last modification time of FILE");
    std::println("  -u, --utc, --universal     print Coordinated Universal Time (UTC)");
    std::println("      --help                 display this help and exit");
    std::println("      --version              output version information and exit");
}

/// Pure C++20/26 <chrono> UTC calendar-to-epoch conversion (no platform timegm/#ifdef needed).
std::int64_t timegm_portable(std::tm tm_val) noexcept {
    using namespace std::chrono;
    const sys_days sd{year{tm_val.tm_year + 1900} /
                      month{static_cast<unsigned>(tm_val.tm_mon + 1)} /
                      day{static_cast<unsigned>(tm_val.tm_mday)}};
    const sys_seconds tp = sd + hours{tm_val.tm_hour} + minutes{tm_val.tm_min} + seconds{tm_val.tm_sec};
    return tp.time_since_epoch().count();
}

std::tm gmtime_portable(std::int64_t sec) noexcept {
    std::tm out{};
    const auto t = static_cast<std::time_t>(sec);
#if defined(_WIN32)
    gmtime_s(&out, &t);
#else
    ::gmtime_r(&t, &out);
#endif
    return out;
}

std::tm localtime_portable(std::int64_t sec) noexcept {
    std::tm out{};
    const auto t = static_cast<std::time_t>(sec);
#if defined(_WIN32)
    localtime_s(&out, &t);
#else
    ::localtime_r(&t, &out);
#endif
    return out;
}

coreutils::parse::Timestamp current_timestamp() noexcept {
    const auto tp = std::chrono::system_clock::now();
    const auto secs = std::chrono::floor<std::chrono::seconds>(tp);
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(tp - secs);
    return coreutils::parse::Timestamp{
        .seconds = secs.time_since_epoch().count(),
        .nanoseconds = static_cast<std::int32_t>(ns.count()),
    };
}

// Fallback parser for RFC 2822 / RFC 5322 dates like "Mon, 14 Aug 2006 02:34:56 -0600".
std::optional<coreutils::parse::Timestamp> try_parse_rfc2822(std::string_view s) {
    static constexpr std::array<std::string_view, 12> kMonths = {
        "jan", "feb", "mar", "apr", "may", "jun",
        "jul", "aug", "sep", "oct", "nov", "dec"
    };

    // Strip optional leading "Day, "
    if (const std::size_t comma = s.find(','); comma != std::string_view::npos && comma <= 10) {
        s.remove_prefix(comma + 1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);

    auto parse_int = [](std::string_view sv, int& out) noexcept -> bool {
        if (sv.empty()) return false;
        auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), out);
        return ec == std::errc{} && ptr == sv.data() + sv.size();
    };

    // Tokenize whitespace-separated fields using std::string_view (zero heap allocation)
    std::vector<std::string_view> tokens;
    std::size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        const std::size_t start = i;
        while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        if (i > start) tokens.push_back(s.substr(start, i - start));
    }
    if (tokens.size() < 3) return std::nullopt;

    int day = 0, year = 0, hour = 0, min = 0, sec = 0;
    if (!parse_int(tokens[0], day) || !parse_int(tokens[2], year)) return std::nullopt;

    std::string mon_low(tokens[1]);
    std::ranges::transform(mon_low, mon_low.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (mon_low.size() > 3) mon_low.resize(3);

    int month_idx = -1;
    for (int m = 0; m < 12; ++m) {
        if (kMonths[static_cast<std::size_t>(m)] == mon_low) {
            month_idx = m;
            break;
        }
    }
    if (month_idx < 0) return std::nullopt;

    if (tokens.size() >= 4) {
        const std::string_view hms = tokens[3];
        const std::size_t c1 = hms.find(':');
        if (c1 == std::string_view::npos) return std::nullopt;
        const std::size_t c2 = hms.find(':', c1 + 1);
        if (!parse_int(hms.substr(0, c1), hour)) return std::nullopt;
        if (c2 == std::string_view::npos) {
            if (!parse_int(hms.substr(c1 + 1), min)) return std::nullopt;
        } else {
            if (!parse_int(hms.substr(c1 + 1, c2 - c1 - 1), min) ||
                !parse_int(hms.substr(c2 + 1), sec)) {
                return std::nullopt;
            }
        }
    }

    std::tm tm_val{};
    tm_val.tm_year = year - 1900;
    tm_val.tm_mon = month_idx;
    tm_val.tm_mday = day;
    tm_val.tm_hour = hour;
    tm_val.tm_min = min;
    tm_val.tm_sec = sec;

    if (tokens.size() >= 5) {
        const std::string_view tz = tokens[4];
        int offset_sec = 0;
        if (tz == "GMT" || tz == "UTC" || tz == "UT" || tz == "Z") {
            offset_sec = 0;
        } else if ((tz.starts_with('+') || tz.starts_with('-')) && tz.size() >= 5) {
            const int sign = (tz[0] == '-') ? -1 : 1;
            const std::string_view body = tz.substr(1);
            int tzh = 0, tzm = 0;
            if (body.size() >= 5 && body[2] == ':' &&
                parse_int(body.substr(0, 2), tzh) && parse_int(body.substr(3, 2), tzm)) {
                offset_sec = sign * (tzh * 3600 + tzm * 60);
            } else if (body.size() >= 4 &&
                       parse_int(body.substr(0, 2), tzh) && parse_int(body.substr(2, 2), tzm)) {
                offset_sec = sign * (tzh * 3600 + tzm * 60);
            }
        }
        return coreutils::parse::Timestamp{timegm_portable(tm_val) - offset_sec, 0};
    }

    tm_val.tm_isdst = -1;
    return coreutils::parse::Timestamp{static_cast<std::int64_t>(std::mktime(&tm_val)), 0};
}

std::expected<coreutils::parse::Timestamp, std::string>
parse_date_flexible(std::string_view s, coreutils::parse::Timestamp now) {
    if (auto res = coreutils::parse::parse_date_string(s, now)) {
        return *res;
    }
    if (auto rfc = try_parse_rfc2822(s)) {
        return *rfc;
    }
    return std::unexpected(std::format("invalid date '{}'", s));
}

std::string format_tz_offset(std::int64_t offset_sec, int colons) {
    const char sign = offset_sec < 0 ? '-' : '+';
    const std::int64_t abs_sec = offset_sec < 0 ? -offset_sec : offset_sec;
    const std::int64_t hh = abs_sec / 3600;
    const std::int64_t mm = (abs_sec % 3600) / 60;
    const std::int64_t ss = abs_sec % 60;

    if (colons == 0) {
        return std::format("{}{:02}{:02}", sign, hh, mm);
    }
    if (colons == 1) {
        return std::format("{}{:02}:{:02}", sign, hh, mm);
    }
    if (colons == 2) {
        return std::format("{}{:02}:{:02}:{:02}", sign, hh, mm, ss);
    }
    // colons >= 3 (%:::z): minimal necessary precision.
    if (ss != 0) return std::format("{}{:02}:{:02}:{:02}", sign, hh, mm, ss);
    if (mm != 0) return std::format("{}{:02}:{:02}", sign, hh, mm);
    return std::format("{}{:02}", sign, hh);
}

std::string run_strftime_single(const std::tm& tm_val, std::string_view spec) {
    std::string fmt(spec);
    std::array<char, 256> buf{};
    const std::size_t n = std::strftime(buf.data(), buf.size(), fmt.c_str(), &tm_val);
    return std::string(buf.data(), n);
}

std::string apply_modifiers(std::string s,
                            char pad_flag,
                            bool upper_flag,
                            bool swap_case_flag,
                            std::optional<std::size_t> width,
                            bool numeric_field) {
    if (pad_flag == '-') {
        // Strip leading zeros and spaces (keep at least one character).
        std::size_t pos = 0;
        while (pos + 1 < s.size() && (s[pos] == '0' || s[pos] == ' ')) {
            ++pos;
        }
        s.erase(0, pos);
    } else if (pad_flag == '_') {
        // Replace leading zeros with spaces (keep last digit).
        for (std::size_t i = 0; i + 1 < s.size() && s[i] == '0'; ++i) {
            s[i] = ' ';
        }
    } else if (pad_flag == '0') {
        // Replace leading spaces with zeros.
        for (std::size_t i = 0; i < s.size() && s[i] == ' '; ++i) {
            s[i] = '0';
        }
    }

    if (width && s.size() < *width) {
        const char fill = (pad_flag == '_') ? ' ' : ((pad_flag == '0' || numeric_field) ? '0' : ' ');
        if (pad_flag != '-') {
            s.insert(0, *width - s.size(), fill);
        }
    }

    if (upper_flag) {
        for (char& c : s) {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
    } else if (swap_case_flag) {
        const bool all_upper = std::ranges::all_of(s, [](unsigned char c) {
            return !std::isalpha(c) || std::isupper(c);
        });
        for (char& c : s) {
            const auto uc = static_cast<unsigned char>(c);
            c = static_cast<char>(all_upper ? std::tolower(uc) : std::toupper(uc));
        }
    }

    return s;
}

std::string format_timestamp(const coreutils::parse::Timestamp& ts, bool utc, std::string_view fmt) {
    const std::tm tm_val = utc ? gmtime_portable(ts.seconds) : localtime_portable(ts.seconds);
    const std::int64_t tz_offset = utc ? 0 : (timegm_portable(tm_val) - ts.seconds);

    std::string out;
    out.reserve(fmt.size() + 32);

    for (std::size_t i = 0; i < fmt.size(); ++i) {
        if (fmt[i] != '%' || i + 1 >= fmt.size()) {
            out.push_back(fmt[i]);
            continue;
        }

        const std::size_t start_i = i;
        ++i;

        // Parse GNU flags (-, _, 0, ^, #).
        char pad_flag = '\0';
        bool upper_flag = false;
        bool swap_case_flag = false;
        while (i < fmt.size()) {
            const char c = fmt[i];
            if (c == '-' || c == '_' || c == '0') {
                pad_flag = c;
                ++i;
            } else if (c == '^') {
                upper_flag = true;
                ++i;
            } else if (c == '#') {
                swap_case_flag = true;
                ++i;
            } else {
                break;
            }
        }

        // Parse optional numeric width.
        std::optional<std::size_t> width;
        if (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i]))) {
            std::size_t w = 0;
            while (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i]))) {
                w = w * 10 + static_cast<std::size_t>(fmt[i] - '0');
                ++i;
            }
            width = w;
        }

        // Parse optional colons for %:z, %::z, %:::z.
        int colons = 0;
        while (i < fmt.size() && fmt[i] == ':') {
            ++colons;
            ++i;
        }

        // Parse optional POSIX E / O modifier.
        char eo_mod = '\0';
        if (i < fmt.size() && (fmt[i] == 'E' || fmt[i] == 'O')) {
            eo_mod = fmt[i++];
        }

        if (i >= fmt.size()) {
            out.append(fmt.substr(start_i));
            break;
        }

        const char spec = fmt[i];
        std::string piece;
        bool numeric = false;

        switch (spec) {
            case '%':
                out.push_back('%');
                continue;
            case 'n':
                out.push_back('\n');
                continue;
            case 't':
                out.push_back('\t');
                continue;
            case 's':
                piece = std::to_string(ts.seconds);
                numeric = true;
                break;
            case 'N': {
                std::int32_t ns = ts.nanoseconds;
                if (ns < 0) ns = 0;
                if (ns > 999'999'999) ns = 999'999'999;
                std::string full = std::format("{:09d}", ns);
                if (width && *width > 0 && *width < 9) {
                    piece = full.substr(0, *width);
                } else {
                    piece = full;
                    if (width && *width > 9) {
                        piece.append(*width - 9, '0');
                    }
                }
                width.reset(); // Already applied truncation/extension.
                numeric = true;
                break;
            }
            case 'z':
                piece = format_tz_offset(tz_offset, colons);
                break;
            case 'Z':
                if (utc) {
                    piece = "UTC";
                } else {
                    piece = run_strftime_single(tm_val, "%Z");
                }
                break;
            case 'q':
                piece = std::to_string((tm_val.tm_mon / 3) + 1);
                numeric = true;
                break;
            case 'P': {
                piece = run_strftime_single(tm_val, "%p");
                for (char& c : piece) {
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                }
                break;
            }
            case 'k':
                piece = std::format("{:2d}", tm_val.tm_hour);
                numeric = true;
                break;
            case 'l': {
                int h12 = tm_val.tm_hour % 12;
                if (h12 == 0) h12 = 12;
                piece = std::format("{:2d}", h12);
                numeric = true;
                break;
            }
            case 'T':
                piece = std::format("{:02d}:{:02d}:{:02d}", tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec);
                break;
            case 'F':
                piece = std::format("{:04d}-{:02d}-{:02d}", tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday);
                break;
            case 'R':
                piece = std::format("{:02d}:{:02d}", tm_val.tm_hour, tm_val.tm_min);
                break;
            case 'D':
                piece = std::format("{:02d}/{:02d}/{:02d}", tm_val.tm_mon + 1, tm_val.tm_mday,
                                    (tm_val.tm_year + 1900) % 100);
                break;
            default: {
                if (colons > 0) {
                    out.append(fmt.substr(start_i, i - start_i + 1));
                    continue;
                }
                std::string single = "%";
                if (eo_mod != '\0') single.push_back(eo_mod);
                single.push_back(spec);
                piece = run_strftime_single(tm_val, single);
                static constexpr std::string_view kNumericSpecs = "CdgGHImjMSuUVwWyY";
                numeric = (kNumericSpecs.find(spec) != std::string_view::npos);
                break;
            }
        }

        out += apply_modifiers(std::move(piece), pad_flag, upper_flag, swap_case_flag, width, numeric);
    }

    return out;
}

std::expected<std::string, std::string> iso_8601_format(std::string_view spec, bool utc) {
    const std::string tz = utc ? "+00:00" : "%:z";
    if (spec.empty() || spec == "date") return "%Y-%m-%d";
    if (spec == "hours")   return "%Y-%m-%dT%H" + tz;
    if (spec == "minutes") return "%Y-%m-%dT%H:%M" + tz;
    if (spec == "seconds") return "%Y-%m-%dT%H:%M:%S" + tz;
    if (spec == "ns")      return "%Y-%m-%dT%H:%M:%S,%N" + tz;
    return std::unexpected(std::format("invalid argument '{}' for '--iso-8601'", spec));
}

std::expected<std::string, std::string> rfc_3339_format(std::string_view spec) {
    if (spec == "date")    return "%Y-%m-%d";
    if (spec == "seconds") return "%Y-%m-%d %H:%M:%S%:z";
    if (spec == "ns")      return "%Y-%m-%d %H:%M:%S.%N%:z";
    return std::unexpected(std::format("invalid argument '{}' for '--rfc-3339'", spec));
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "date");

    auto parsed = coreutils::args::parse(argc, argv, kOptionSpecs);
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
        coreutils::print_version("date");
        return coreutils::exit_code::kSuccess;
    }

    bool utc = false;
    std::optional<std::string> date_str;
    std::optional<std::string> date_file;
    std::optional<std::string> ref_file;
    std::optional<std::string> set_str;
    std::optional<std::string> preset_format;
    bool saw_iso = false;
    std::string iso_spec;
    bool saw_rfc_email = false;
    bool saw_rfc_3339 = false;
    std::string rfc3339_spec;

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'd': date_str = *opt.value; break;
            case 'f': date_file = *opt.value; break;
            case 'I':
                saw_iso = true;
                iso_spec = opt.value.value_or("date");
                break;
            case 'R':
                saw_rfc_email = true;
                break;
            case kOptRfc3339:
                saw_rfc_3339 = true;
                rfc3339_spec = *opt.value;
                break;
            case 'r': ref_file = *opt.value; break;
            case 's': set_str = *opt.value; break;
            case 'u': utc = true; break;
            default: break;
        }
    }

    if (set_str) {
        coreutils::error_msg(prog, "cannot set date: Operation not permitted");
        return coreutils::exit_code::kFailure;
    }

    const int date_sources =
        (date_str.has_value() ? 1 : 0) + (date_file.has_value() ? 1 : 0) + (ref_file.has_value() ? 1 : 0);
    if (date_sources > 1) {
        coreutils::error_msg(prog, "the options to specify dates for printing are mutually exclusive");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const int format_presets = (saw_iso ? 1 : 0) + (saw_rfc_email ? 1 : 0) + (saw_rfc_3339 ? 1 : 0);
    if (format_presets > 1) {
        coreutils::error_msg(prog, "multiple output formats specified");
        return coreutils::exit_code::kFailure;
    }

    if (saw_iso) {
        auto f = iso_8601_format(iso_spec, utc);
        if (!f) {
            coreutils::error_msg(prog, "{}", f.error());
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        preset_format = *f;
    } else if (saw_rfc_email) {
        preset_format = "%a, %d %b %Y %H:%M:%S %z";
    } else if (saw_rfc_3339) {
        auto f = rfc_3339_format(rfc3339_spec);
        if (!f) {
            coreutils::error_msg(prog, "{}", f.error());
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        preset_format = *f;
    }

    std::string fmt = preset_format.value_or("%a %b %e %H:%M:%S %Z %Y");
    if (!parsed->operands.empty()) {
        if (parsed->operands.size() > 1) {
            coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[1]);
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        if (!parsed->operands[0].starts_with('+')) {
            coreutils::error_msg(prog, "invalid date '{}'", parsed->operands[0]);
            return coreutils::exit_code::kFailure;
        }
        if (preset_format.has_value()) {
            coreutils::error_msg(prog, "multiple output formats specified");
            return coreutils::exit_code::kFailure;
        }
        fmt = parsed->operands[0].substr(1);
    }

    const auto now = current_timestamp();

    // Batch mode: -f / --file
    if (date_file) {
        auto fp = coreutils::io::open_input(*date_file, false);
        if (!fp) {
            coreutils::error_msg(prog, "{}: {}", *date_file, fp.error());
            return coreutils::exit_code::kFailure;
        }
        int exit_status = coreutils::exit_code::kSuccess;
        std::string line;
        for (;;) {
            auto r = coreutils::io::read_record(fp->get(), line, '\n');
            if (!r) {
                coreutils::error_msg(prog, "{}: {}", *date_file, r.error());
                return coreutils::exit_code::kFailure;
            }
            if (!*r) break;
            while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
                line.pop_back();
            }
            auto ts = parse_date_flexible(line, now);
            if (!ts) {
                coreutils::error_msg(prog, "{}", ts.error());
                exit_status = coreutils::exit_code::kFailure;
                continue;
            }
            std::println("{}", format_timestamp(*ts, utc, fmt));
        }
        return exit_status;
    }

    coreutils::parse::Timestamp target = now;
    if (ref_file) {
        auto st = coreutils::platform::stat_file(std::filesystem::path(*ref_file), true);
        if (!st) {
            coreutils::error_msg(prog, "{}: {}", *ref_file, st.error());
            return coreutils::exit_code::kFailure;
        }
        target = coreutils::parse::Timestamp{st->mtime_sec, st->mtime_nsec};
    } else if (date_str) {
        auto ts = parse_date_flexible(*date_str, now);
        if (!ts) {
            coreutils::error_msg(prog, "{}", ts.error());
            return coreutils::exit_code::kFailure;
        }
        target = *ts;
    }

    std::println("{}", format_timestamp(target, utc, fmt));
    return coreutils::exit_code::kSuccess;
}
