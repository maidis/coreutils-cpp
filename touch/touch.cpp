// touch - change file timestamps
//
// Modern C++26 concepts used:
//   - std::chrono::system_clock for nanosecond-precision current timestamps
//   - std::expected / std::optional for strict POSIX -t stamp parsing and time selection
//   - coreutils::parse::parse_date_string and coreutils::platform::set_file_times
//
// Algorithm design:
//   Resolves target access and modification timestamps from one of: current wall
//   clock, -t [[CC]YY]MMDDhhmm[.ss], -r/--reference=FILE, or -d/--date=STRING
//   (supporting combining -r and -d so relative dates anchor on the reference file).
//   Creates missing files unless -c/--no-create or -h/--no-dereference is set,
//   supports "-" for stdout on POSIX via futimens, and applies nanosecond updates.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <print>
#include <string>
#include <string_view>

#if !defined(_WIN32)
#  include <fcntl.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

namespace {

using coreutils::args::ArgRequirement;
using coreutils::args::OptionSpec;
using coreutils::platform::TimeSpec;

enum OptId : int {
    kOptHelp = 256,
    kOptVersion,
    kOptTime,
};

constexpr std::array<OptionSpec, 11> kOptions{{
    {'a', {}, ArgRequirement::None, 'a'},
    {'c', "no-create", ArgRequirement::None, 'c'},
    {'d', "date", ArgRequirement::Required, 'd'},
    {'f', {}, ArgRequirement::None, 'f'},
    {'h', "no-dereference", ArgRequirement::None, 'h'},
    {'m', {}, ArgRequirement::None, 'm'},
    {'r', "reference", ArgRequirement::Required, 'r'},
    {'t', {}, ArgRequirement::Required, 't'},
    {'\0', "time", ArgRequirement::Required, kOptTime},
    {'\0', "help", ArgRequirement::None, kOptHelp},
    {'\0', "version", ArgRequirement::None, kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... FILE...", prog);
    std::println("Update the access and modification times of each FILE to the current time.");
    std::println("");
    std::println("A FILE argument that does not exist is created empty, unless -c or -h");
    std::println("is supplied.");
    std::println("");
    std::println("A FILE argument string of - is handled specially and causes touch to");
    std::println("change the times of the file associated with standard output.");
    std::println("");
    std::println("  -a                     change only the access time");
    std::println("  -c, --no-create        do not create any files");
    std::println("  -d, --date=STRING      parse STRING and use it instead of current time");
    std::println("  -f                     (ignored)");
    std::println("  -h, --no-dereference   affect each symbolic link instead of any referenced");
    std::println("                         file (useful only on systems that can change the");
    std::println("                         timestamps of a symlink)");
    std::println("  -m                     change only the modification time");
    std::println("  -r, --reference=FILE   use this file's times instead of current time");
    std::println("  -t STAMP               use [[CC]YY]MMDDhhmm[.ss] instead of current time");
    std::println("      --time=WORD        change the specified time:");
    std::println("                           WORD is access, atime, or use: equivalent to -a");
    std::println("                           WORD is modify or mtime: equivalent to -m");
    std::println("      --help             display this help and exit");
    std::println("      --version          output version information and exit");
}

TimeSpec current_time_spec() noexcept {
    const auto now = std::chrono::system_clock::now();
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
    std::int64_t sec = ns / 1'000'000'000LL;
    std::int32_t nsec = static_cast<std::int32_t>(ns % 1'000'000'000LL);
    if (nsec < 0) {
        nsec += 1'000'000'000;
        --sec;
    }
    return {sec, nsec};
}

std::tm local_tm(std::time_t t) noexcept {
    std::tm out{};
#if defined(_WIN32)
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}

bool is_leap_year(int year) noexcept {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

int days_in_month(int year, int month) noexcept {
    static constexpr std::array<int, 12> kDays{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month == 2 && is_leap_year(year)) return 29;
    return kDays[static_cast<std::size_t>(month - 1)];
}

std::expected<TimeSpec, std::string> parse_posix_timestamp(std::string_view spec) {
    std::string_view main_part = spec;
    int sec = 0;

    if (const std::size_t dot = spec.find('.'); dot != std::string_view::npos) {
        const std::string_view sec_str = spec.substr(dot + 1);
        main_part = spec.substr(0, dot);
        if (sec_str.size() != 2 || !std::isdigit(static_cast<unsigned char>(sec_str[0])) ||
            !std::isdigit(static_cast<unsigned char>(sec_str[1]))) {
            return std::unexpected(std::format("invalid date format '{}'", spec));
        }
        sec = (sec_str[0] - '0') * 10 + (sec_str[1] - '0');
        if (sec < 0 || sec > 60) {
            return std::unexpected(std::format("invalid date format '{}'", spec));
        }
    }

    if (main_part.size() != 8 && main_part.size() != 10 && main_part.size() != 12) {
        return std::unexpected(std::format("invalid date format '{}'", spec));
    }
    for (char c : main_part) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return std::unexpected(std::format("invalid date format '{}'", spec));
        }
    }

    auto two_digits = [&](std::size_t pos) noexcept -> int {
        return (main_part[pos] - '0') * 10 + (main_part[pos + 1] - '0');
    };

    int year = 0;
    std::size_t pos = 0;
    if (main_part.size() == 8) {
        const std::tm cur = local_tm(std::time(nullptr));
        year = cur.tm_year + 1900;
    } else if (main_part.size() == 10) {
        const int yy = two_digits(0);
        year = (yy >= 69) ? (1900 + yy) : (2000 + yy);
        pos = 2;
    } else {
        year = two_digits(0) * 100 + two_digits(2);
        pos = 4;
    }

    const int month = two_digits(pos);
    const int day = two_digits(pos + 2);
    const int hour = two_digits(pos + 4);
    const int minute = two_digits(pos + 6);

    if (month < 1 || month > 12 || day < 1 || day > days_in_month(year, month) ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59) {
        return std::unexpected(std::format("invalid date format '{}'", spec));
    }

    std::tm tm_val{};
    tm_val.tm_year = year - 1900;
    tm_val.tm_mon = month - 1;
    tm_val.tm_mday = day;
    tm_val.tm_hour = hour;
    tm_val.tm_min = minute;
    tm_val.tm_sec = sec;
    tm_val.tm_isdst = -1;

    const std::time_t epoch = std::mktime(&tm_val);
    if (epoch == static_cast<std::time_t>(-1)) {
        return std::unexpected(std::format("invalid date format '{}'", spec));
    }
    return TimeSpec{static_cast<std::int64_t>(epoch), 0};
}

std::expected<void, std::string> touch_stdout(std::optional<TimeSpec> atime, std::optional<TimeSpec> mtime) {
#if defined(_WIN32)
    (void)atime;
    (void)mtime;
    return std::unexpected("setting times of '-': not supported on Windows");
#else
    struct timespec ts[2]{};
    if (atime) {
        ts[0].tv_sec = static_cast<time_t>(atime->sec);
        ts[0].tv_nsec = static_cast<long>(atime->nsec);
    } else {
        ts[0].tv_nsec = UTIME_OMIT;
    }
    if (mtime) {
        ts[1].tv_sec = static_cast<time_t>(mtime->sec);
        ts[1].tv_nsec = static_cast<long>(mtime->nsec);
    } else {
        ts[1].tv_nsec = UTIME_OMIT;
    }
    if (::futimens(STDOUT_FILENO, ts) != 0) {
        return std::unexpected(std::format("setting times of '-': {}", coreutils::io::errno_message(errno)));
    }
    return {};
#endif
}

std::expected<void, std::string> ensure_file_exists(const std::filesystem::path& path) {
#if defined(_WIN32)
    std::error_code ec;
    if (std::filesystem::exists(path, ec)) return {};
    std::ofstream ofs(path, std::ios::binary | std::ios::app);
    if (!ofs) {
        return std::unexpected(std::format("cannot touch '{}': cannot create file", path.string()));
    }
    return {};
#else
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_NONBLOCK, 0666);
    if (fd >= 0) {
        ::close(fd);
        return {};
    }
    const int err = errno;
    // If path is an existing directory (EISDIR) or existing read-only file (EACCES),
    // utimensat may still succeed if the caller owns the file.
    if (err == EISDIR || err == EACCES) {
        struct stat st{};
        if (::stat(path.c_str(), &st) == 0) {
            return {};
        }
    }
    return std::unexpected(std::format("cannot touch '{}': {}", path.string(), coreutils::io::errno_message(err)));
#endif
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "touch");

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
        coreutils::print_version("touch");
        return coreutils::exit_code::kSuccess;
    }

    bool change_atime = false;
    bool change_mtime = false;
    bool no_create = false;
    bool no_deref = false;
    std::optional<std::string> date_str;
    std::optional<std::string> ref_file;
    std::optional<std::string> stamp_str;

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'a': change_atime = true; break;
            case 'm': change_mtime = true; break;
            case 'c': no_create = true; break;
            case 'h': no_deref = true; break;
            case 'f': break; // Ignored for POSIX compatibility
            case 'd': date_str = opt.value; break;
            case 'r': ref_file = opt.value; break;
            case 't': stamp_str = opt.value; break;
            case kOptTime: {
                const std::string_view w = opt.value ? std::string_view(*opt.value) : std::string_view{};
                if (w == "access" || w == "atime" || w == "use") {
                    change_atime = true;
                } else if (w == "modify" || w == "mtime") {
                    change_mtime = true;
                } else {
                    coreutils::error_msg(prog, "invalid argument '{}' for '--time'", w);
                    coreutils::print_try_help(prog);
                    return coreutils::exit_code::kFailure;
                }
                break;
            }
            default: break;
        }
    }

    if (!change_atime && !change_mtime) {
        change_atime = true;
        change_mtime = true;
    }

    if (stamp_str && (date_str || ref_file)) {
        coreutils::error_msg(prog, "cannot specify times from more than one source");
        return coreutils::exit_code::kFailure;
    }

    if (parsed->operands.empty()) {
        coreutils::error_msg(prog, "missing file operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    TimeSpec target_atime = current_time_spec();
    TimeSpec target_mtime = target_atime;

    if (ref_file) {
        auto st = coreutils::platform::stat_file(std::filesystem::path(*ref_file), !no_deref);
        if (!st) {
            coreutils::error_msg(prog, "failed to get attributes of '{}': {}", *ref_file, st.error());
            return coreutils::exit_code::kFailure;
        }
        target_atime = {st->atime_sec, st->atime_nsec};
        target_mtime = {st->mtime_sec, st->mtime_nsec};
    }

    if (date_str) {
        // When both -r and -d are specified, anchor relative dates on the reference timestamps.
        if (ref_file) {
            auto pa = coreutils::parse::parse_date_string(
                *date_str, coreutils::parse::Timestamp{target_atime.sec, target_atime.nsec});
            if (!pa) {
                coreutils::error_msg(prog, "invalid date format '{}'", *date_str);
                return coreutils::exit_code::kFailure;
            }
            auto pm = coreutils::parse::parse_date_string(
                *date_str, coreutils::parse::Timestamp{target_mtime.sec, target_mtime.nsec});
            if (!pm) {
                coreutils::error_msg(prog, "invalid date format '{}'", *date_str);
                return coreutils::exit_code::kFailure;
            }
            target_atime = {pa->seconds, pa->nanoseconds};
            target_mtime = {pm->seconds, pm->nanoseconds};
        } else {
            auto p = coreutils::parse::parse_date_string(*date_str);
            if (!p) {
                coreutils::error_msg(prog, "invalid date format '{}'", *date_str);
                return coreutils::exit_code::kFailure;
            }
            target_atime = {p->seconds, p->nanoseconds};
            target_mtime = target_atime;
        }
    } else if (stamp_str) {
        auto p = parse_posix_timestamp(*stamp_str);
        if (!p) {
            coreutils::error_msg(prog, "{}", p.error());
            return coreutils::exit_code::kFailure;
        }
        target_atime = *p;
        target_mtime = *p;
    }

    const std::optional<TimeSpec> opt_atime = change_atime ? std::optional<TimeSpec>(target_atime) : std::nullopt;
    const std::optional<TimeSpec> opt_mtime = change_mtime ? std::optional<TimeSpec>(target_mtime) : std::nullopt;

    int exit_status = coreutils::exit_code::kSuccess;

    for (const auto& operand : parsed->operands) {
        if (operand == "-") {
            if (auto res = touch_stdout(opt_atime, opt_mtime); !res) {
                coreutils::error_msg(prog, "{}", res.error());
                exit_status = coreutils::exit_code::kFailure;
            }
            continue;
        }

        const std::filesystem::path p(operand);
        if (no_deref) {
            // GNU touch -h never creates missing files.
            auto st = coreutils::platform::stat_file(p, false);
            if (!st) {
                if (!no_create) {
                    coreutils::error_msg(prog, "cannot touch '{}': No such file or directory", operand);
                    exit_status = coreutils::exit_code::kFailure;
                }
                continue;
            }
            if (auto res = coreutils::platform::set_file_times(p, opt_atime, opt_mtime, false); !res) {
                coreutils::error_msg(prog, "{}", res.error());
                exit_status = coreutils::exit_code::kFailure;
            }
            continue;
        }

        if (no_create) {
            auto st = coreutils::platform::stat_file(p, true);
            if (!st) {
                // -c silently skips nonexistent files.
                continue;
            }
        } else {
            if (auto created = ensure_file_exists(p); !created) {
                coreutils::error_msg(prog, "{}", created.error());
                exit_status = coreutils::exit_code::kFailure;
                continue;
            }
        }

        if (auto res = coreutils::platform::set_file_times(p, opt_atime, opt_mtime, true); !res) {
            coreutils::error_msg(prog, "{}", res.error());
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
