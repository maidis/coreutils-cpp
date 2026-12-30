// ============================================================================
// who — show who is logged on (GNU Coreutils drop-in replacement)
// ============================================================================
//
// Utility overview:
//   Displays information about users currently logged in and system utmpx
//   records: boot time (-b), dead processes (-d), login processes (-l),
//   init processes (-p), runlevel (-r), clock change (-t), message status
//   (-T/-w/--mesg), idle time and PID (-u), quick user count (-q), headings
//   (-H), short format (-s), all (-a), and current terminal filter (-m or
//   the classic `who am i` / `who am I` two-operand idiom).
//
// Key Modern C++26 concepts demonstrated:
//   - Strongly-typed `RecordKind` enum normalizing POSIX `<utmpx.h>` entries
//     and Windows `coreutils::platform::LoginSession` records.
//   - `std::format` / `std::println` for aligned tabular columns matching GNU.
//   - `std::optional` & `coreutils::platform::stat_file` for portable tty
//     writability (`+`/`-`/`?`) and idle-time computation.
//
// Algorithm design:
//   1. Parse all GNU `who` flags and check operands:
//      - 0 operands: read system utmpx database.
//      - 1 operand: read specified utmpx file (when supported by OS).
//      - 2 operands (e.g., `who am i`): enable `-m` (filter to stdin tty).
//      - >2 operands: report extra operand error and exit 1.
//   2. Collect session records (POSIX `getutxent(3)` with `#ifdef` guards for
//      platform-specific `ut_type` constants, or `get_login_sessions()` on
//      Windows).
//   3. If `-q/--count`, emit space-separated logged-in usernames and `# users=N`.
//   4. Otherwise emit optional column headings (`-H`) and each matching record
//      with aligned columns (`NAME`, `MESG`, `LINE`, `TIME`, `IDLE`, `PID`,
//      `COMMENT`, `EXIT`).
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#  include <netdb.h>
#  include <sys/socket.h>
#  include <utmpx.h>
#endif

namespace {

enum OptionId : int {
    kOptLookup = 256,
    kOptHelp,
    kOptVersion,
};

enum class RecordKind {
    User,
    Boot,
    Dead,
    Login,
    InitProcess,
    RunLevel,
    ClockChange,
    Other,
};

struct WhoRecord {
    RecordKind kind = RecordKind::Other;
    std::string user;
    std::string id;
    std::string line;
    std::string host;
    std::int64_t timestamp = 0;
    std::int64_t pid = 0;
    int exit_term = 0;
    int exit_code = 0;
    bool has_exit = false;
    char runlevel_curr = '\0';
    char runlevel_prev = '\0';
};

struct WhoOptions {
    bool show_boot = false;
    bool show_dead = false;
    bool show_heading = false;
    bool show_login = false;
    bool show_init = false;
    bool show_runlevel = false;
    bool show_time = false;
    bool show_users = false;
    bool show_mesg = false;
    bool short_output = false;
    bool count_only = false;
    bool only_my_line = false;
    bool lookup_host = false;
    bool include_idle = false;
    bool include_exit = false;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [ FILE | ARG1 ARG2 ]", prog);
    std::println("Print information about users who are currently logged in.");
    std::println("");
    std::println("  -a, --all         same as -b -d --login -p -r -t -T -u");
    std::println("  -b, --boot        time of last system boot");
    std::println("  -d, --dead        print dead processes");
    std::println("  -H, --heading     print line of column headings");
    std::println("  -l, --login       print system login processes");
    std::println("      --lookup      attempt to canonicalize hostnames via DNS");
    std::println("  -m                only hostname and user associated with stdin");
    std::println("  -p, --process     print active processes spawned by init");
    std::println("  -q, --count       all login names and number of users logged on");
    std::println("  -r, --runlevel    print current runlevel");
    std::println("  -s, --short       print only name, line, and time (default)");
    std::println("  -t, --time        print last system clock change");
    std::println("  -T, -w, --mesg    add user's message status as +, - or ?");
    std::println("  -u, --users       list users logged in");
    std::println("      --message     same as -T");
    std::println("      --writable    same as -T");
    std::println("      --help        display this help and exit");
    std::println("      --version     output version information and exit");
    std::println("");
    std::println("If FILE is not specified, use system utmp/utmpx database.");
    std::println("If ARG1 ARG2 given, -m presumed: 'am i' or 'mom likes' are usual.");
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

std::string format_time(std::int64_t epoch_sec) {
    const auto tm_opt = to_local_tm(static_cast<std::time_t>(epoch_sec));
    if (!tm_opt) {
        return std::format("{:16}", "");
    }
    return std::format("{:04d}-{:02d}-{:02d} {:02d}:{:02d}",
                       tm_opt->tm_year + 1900,
                       tm_opt->tm_mon + 1,
                       tm_opt->tm_mday,
                       tm_opt->tm_hour,
                       tm_opt->tm_min);
}

std::string canonicalize_host(const std::string& host, bool do_lookup) {
    if (!do_lookup || host.empty()) {
        return host;
    }
#if !defined(_WIN32)
    // Strip optional X11 display suffix (e.g., "host:0.0").
    const std::size_t colon = host.find(':');
    const std::string base = (colon == std::string::npos) ? host : host.substr(0, colon);
    const std::string suffix = (colon == std::string::npos) ? std::string{} : host.substr(colon);
    if (base.empty()) {
        return host;
    }

    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_flags = AI_CANONNAME;
    struct addrinfo* res = nullptr;
    if (::getaddrinfo(base.c_str(), nullptr, &hints, &res) == 0 && res != nullptr) {
        std::string out = host;
        if (res->ai_canonname && res->ai_canonname[0] != '\0') {
            out = std::string(res->ai_canonname) + suffix;
        }
        ::freeaddrinfo(res);
        return out;
    }
#endif
    return host;
}

std::string format_idle(std::int64_t atime_sec, std::int64_t now_sec, std::int64_t boot_sec) {
    if (atime_sec <= 0 || atime_sec > now_sec || (boot_sec > 0 && atime_sec < boot_sec)) {
        return "  ?  ";
    }
    const std::int64_t diff = now_sec - atime_sec;
    if (diff < 60) {
        return "  .  ";
    }
    if (diff < 24 * 3600) {
        const std::int64_t hrs = diff / 3600;
        const std::int64_t mins = (diff % 3600) / 60;
        return std::format("{:02d}:{:02d}", hrs, mins);
    }
    return " old ";
}

struct TtyStatus {
    char mesg = '?';
    std::string idle = "  ?  ";
};

TtyStatus probe_tty(const std::string& line, std::int64_t now_sec, std::int64_t boot_sec) {
    TtyStatus status{};
#if defined(_WIN32)
    (void)line;
    (void)now_sec;
    (void)boot_sec;
    status.mesg = '+';
    status.idle = "  .  ";
#else
    if (line.empty()) {
        return status;
    }
    const std::string dev_path = line.starts_with('/') ? line : ("/dev/" + line);
    auto st = coreutils::platform::stat_file(dev_path, true);
    if (!st) {
        return status;
    }
    status.mesg = (st->mode & 0020U) ? '+' : '-';
    status.idle = format_idle(st->atime_sec, now_sec, boot_sec);
#endif
    return status;
}

std::expected<std::vector<WhoRecord>, std::string> read_records(std::optional<std::string_view> file_path) {
    std::vector<WhoRecord> records;

#if defined(_WIN32)
    if (file_path) {
        if (auto st = coreutils::platform::stat_file(*file_path); !st) {
            return std::unexpected(st.error());
        }
    }
    for (const auto& s : coreutils::platform::get_login_sessions()) {
        WhoRecord r{};
        r.kind = s.is_boot ? RecordKind::Boot : RecordKind::User;
        r.user = s.user;
        r.line = s.line;
        r.host = s.host;
        r.timestamp = s.login_time;
        r.pid = s.pid;
        records.push_back(std::move(r));
    }
    return records;
#else
    if (file_path) {
        if (auto st = coreutils::platform::stat_file(*file_path); !st) {
            return std::unexpected(st.error());
        }
        std::string path_copy(*file_path);
#  if defined(__linux__) || defined(__APPLE__)
        if (::utmpxname(path_copy.c_str()) != 0) {
            return std::unexpected(std::format("cannot open '{}'", *file_path));
        }
#  endif
    }

    auto bounded_str = [](const char* buf, std::size_t max_len) {
        return std::string(buf, ::strnlen(buf, max_len));
    };

    ::setutxent();
    while (struct utmpx* u = ::getutxent()) {
        WhoRecord r{};
        r.user = bounded_str(u->ut_user, sizeof(u->ut_user));
        r.id   = bounded_str(u->ut_id, sizeof(u->ut_id));
        r.line = bounded_str(u->ut_line, sizeof(u->ut_line));
        r.host = bounded_str(u->ut_host, sizeof(u->ut_host));
        r.timestamp = static_cast<std::int64_t>(u->ut_tv.tv_sec);
        r.pid = static_cast<std::int64_t>(u->ut_pid);

        switch (u->ut_type) {
#  ifdef USER_PROCESS
            case USER_PROCESS:
                r.kind = RecordKind::User;
                break;
#  endif
#  ifdef BOOT_TIME
            case BOOT_TIME:
                r.kind = RecordKind::Boot;
                break;
#  endif
#  ifdef DEAD_PROCESS
            case DEAD_PROCESS:
                r.kind = RecordKind::Dead;
#    if defined(__linux__)
                r.exit_term = u->ut_exit.e_termination;
                r.exit_code = u->ut_exit.e_exit;
                r.has_exit = true;
#    endif
                break;
#  endif
#  ifdef LOGIN_PROCESS
            case LOGIN_PROCESS:
                r.kind = RecordKind::Login;
                break;
#  endif
#  ifdef INIT_PROCESS
            case INIT_PROCESS:
                r.kind = RecordKind::InitProcess;
                break;
#  endif
#  ifdef RUN_LVL
            case RUN_LVL:
                r.kind = RecordKind::RunLevel;
                r.runlevel_curr = static_cast<char>(u->ut_pid & 0xFF);
                r.runlevel_prev = static_cast<char>((u->ut_pid >> 8) & 0xFF);
                break;
#  endif
#  ifdef NEW_TIME
            case NEW_TIME:
                r.kind = RecordKind::ClockChange;
                break;
#  endif
            default:
                r.kind = RecordKind::Other;
                break;
        }

        if (r.kind != RecordKind::Other) {
            records.push_back(std::move(r));
        }
    }
    ::endutxent();
    return records;
#endif
}

void print_line(const WhoOptions& opts,
                std::string_view name,
                char mesg,
                std::string_view line,
                std::string_view time_str,
                std::string_view idle_str,
                std::string_view pid_str,
                std::string_view comment_str,
                std::string_view exit_str) {
    std::string row;
    row += std::format("{:<8}", name);

    if (opts.show_mesg) {
        row += std::format(" {}", mesg);
    }

    row += std::format(" {:<12} {:<16}", line, time_str);

    if (!opts.short_output) {
        if (opts.include_idle) {
            row += std::format(" {:<6}", idle_str);
        }
        if (opts.include_idle || opts.show_login || opts.show_init || opts.show_dead) {
            row += std::format(" {:>10}", pid_str);
        }
    }

    if (!comment_str.empty()) {
        row += " ";
        row += comment_str;
    }

    if (!opts.short_output && opts.include_exit && !exit_str.empty()) {
        row += " ";
        row += exit_str;
    }

    // Trim trailing spaces for tidy GNU output.
    while (!row.empty() && row.back() == ' ') {
        row.pop_back();
    }
    std::println("{}", row);
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);

    const std::string prog = coreutils::args::program_name(argc, argv, "who");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;

    static constexpr std::array<OptionSpec, 19> kOptions{{
        {'a', "all",      ArgRequirement::None, 0},
        {'b', "boot",     ArgRequirement::None, 0},
        {'d', "dead",     ArgRequirement::None, 0},
        {'H', "heading",  ArgRequirement::None, 0},
        {'l', "login",    ArgRequirement::None, 0},
        {'\0', "lookup",  ArgRequirement::None, kOptLookup},
        {'m', "",         ArgRequirement::None, 0},
        {'p', "process",  ArgRequirement::None, 0},
        {'q', "count",    ArgRequirement::None, 0},
        {'r', "runlevel", ArgRequirement::None, 0},
        {'s', "short",    ArgRequirement::None, 0},
        {'t', "time",     ArgRequirement::None, 0},
        {'T', "mesg",     ArgRequirement::None, 'T'},
        {'w', "",         ArgRequirement::None, 'T'},
        {'\0', "message", ArgRequirement::None, 'T'},
        {'\0', "writable", ArgRequirement::None, 'T'},
        {'u', "users",    ArgRequirement::None, 0},
        {'\0', "help",    ArgRequirement::None, kOptHelp},
        {'\0', "version", ArgRequirement::None, kOptVersion},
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
        coreutils::print_version("who");
        return coreutils::exit_code::kSuccess;
    }

    WhoOptions opts{};
    bool explicit_filter = false;

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'a':
                opts.show_boot = true;
                opts.show_dead = true;
                opts.show_login = true;
                opts.show_init = true;
                opts.show_runlevel = true;
                opts.show_time = true;
                opts.show_mesg = true;
                opts.show_users = true;
                opts.include_idle = true;
                opts.include_exit = true;
                opts.short_output = false;
                explicit_filter = true;
                break;
            case 'b':
                opts.show_boot = true;
                explicit_filter = true;
                break;
            case 'd':
                opts.show_dead = true;
                opts.include_exit = true;
                explicit_filter = true;
                break;
            case 'H':
                opts.show_heading = true;
                break;
            case 'l':
                opts.show_login = true;
                explicit_filter = true;
                break;
            case kOptLookup:
                opts.lookup_host = true;
                break;
            case 'm':
                opts.only_my_line = true;
                break;
            case 'p':
                opts.show_init = true;
                explicit_filter = true;
                break;
            case 'q':
                opts.count_only = true;
                break;
            case 'r':
                opts.show_runlevel = true;
                explicit_filter = true;
                break;
            case 's':
                opts.short_output = true;
                break;
            case 't':
                opts.show_time = true;
                explicit_filter = true;
                break;
            case 'T':
                opts.show_mesg = true;
                break;
            case 'u':
                opts.show_users = true;
                opts.include_idle = true;
                explicit_filter = true;
                break;
            default:
                break;
        }
    }

    std::optional<std::string_view> utmp_file;
    if (parsed->operands.size() == 1) {
        utmp_file = parsed->operands[0];
    } else if (parsed->operands.size() == 2) {
        // POSIX/GNU idiom: `who am i` / `who am I` / `who mom likes` => -m
        opts.only_my_line = true;
    } else if (parsed->operands.size() > 2) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[2]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (!explicit_filter) {
        opts.show_users = true;
        opts.short_output = true;
    }

    auto records_res = read_records(utmp_file);
    if (!records_res) {
        coreutils::error_msg(prog, "{}", records_res.error());
        return coreutils::exit_code::kFailure;
    }
    const auto& records = *records_res;

    // -q / --count overrides other display options.
    if (opts.count_only) {
        std::size_t count = 0;
        for (const auto& r : records) {
            if (r.kind == RecordKind::User && !r.user.empty()) {
                if (count > 0) {
                    std::print(" ");
                }
                std::print("{}", r.user);
                ++count;
            }
        }
        if (count > 0) {
            std::println("");
        }
        std::println("# users={}", count);
        return coreutils::exit_code::kSuccess;
    }

    // Resolve stdin tty line when -m (or 2 operands) is active.
    std::optional<std::string> my_tty;
    if (opts.only_my_line) {
        auto tty = coreutils::platform::tty_name(0);
        if (!tty) {
            // GNU `who -m` produces no output and exits 0 if stdin is not a tty.
            return coreutils::exit_code::kSuccess;
        }
        std::string_view sv(*tty);
        if (sv.starts_with("/dev/")) {
            sv.remove_prefix(5);
        }
        my_tty = std::string(sv);
    }

    // Find boot timestamp (for idle-time sanity bounds).
    std::int64_t boot_sec = 0;
    for (const auto& r : records) {
        if (r.kind == RecordKind::Boot && r.timestamp > boot_sec) {
            boot_sec = r.timestamp;
        }
    }
    const std::int64_t now_sec = static_cast<std::int64_t>(
        std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));

    if (opts.show_heading) {
        print_line(opts, "NAME", ' ', "LINE", "TIME", "IDLE", "PID", "COMMENT", "EXIT");
    }

    for (const auto& r : records) {
        if (opts.only_my_line) {
            if (r.kind != RecordKind::User || !my_tty || r.line != *my_tty) {
                continue;
            }
        }

        switch (r.kind) {
            case RecordKind::User: {
                if (!opts.show_users || r.user.empty()) {
                    break;
                }
                const auto tty_st = probe_tty(r.line, now_sec, boot_sec);
                const std::string resolved_host = canonicalize_host(r.host, opts.lookup_host);
                const std::string comment = resolved_host.empty()
                                                ? std::string{}
                                                : std::format("({})", resolved_host);
                const std::string pid_str = r.pid > 0 ? std::to_string(r.pid) : std::string{};
                print_line(opts, r.user, tty_st.mesg, r.line, format_time(r.timestamp),
                           tty_st.idle, pid_str, comment, "");
                break;
            }
            case RecordKind::Boot: {
                if (!opts.show_boot) {
                    break;
                }
                print_line(opts, "", ' ', "system boot", format_time(r.timestamp),
                           "", "", "", "");
                break;
            }
            case RecordKind::Login: {
                if (!opts.show_login) {
                    break;
                }
                const std::string comment = r.id.empty() ? std::string{} : std::format("id={}", r.id);
                const std::string pid_str = r.pid > 0 ? std::to_string(r.pid) : std::string{};
                print_line(opts, "LOGIN", ' ', r.line, format_time(r.timestamp),
                           "", pid_str, comment, "");
                break;
            }
            case RecordKind::InitProcess: {
                if (!opts.show_init) {
                    break;
                }
                const std::string comment = r.id.empty() ? std::string{} : std::format("id={}", r.id);
                const std::string pid_str = r.pid > 0 ? std::to_string(r.pid) : std::string{};
                print_line(opts, "", ' ', r.line, format_time(r.timestamp),
                           "", pid_str, comment, "");
                break;
            }
            case RecordKind::Dead: {
                if (!opts.show_dead) {
                    break;
                }
                const std::string comment = r.id.empty() ? std::string{} : std::format("id={}", r.id);
                const std::string pid_str = r.pid > 0 ? std::to_string(r.pid) : std::string{};
                const std::string exit_str = r.has_exit
                                                 ? std::format("term={} exit={}", r.exit_term, r.exit_code)
                                                 : std::string{};
                print_line(opts, "", ' ', r.line, format_time(r.timestamp),
                           "", pid_str, comment, exit_str);
                break;
            }
            case RecordKind::RunLevel: {
                if (!opts.show_runlevel) {
                    break;
                }
                const char curr = (r.runlevel_curr >= 32 && r.runlevel_curr < 127) ? r.runlevel_curr : '?';
                const std::string line = std::format("run-level {}", curr);
                std::string comment;
                if (r.runlevel_prev >= 32 && r.runlevel_prev < 127 && r.runlevel_prev != 'N') {
                    comment = std::format("last={}", r.runlevel_prev);
                }
                print_line(opts, "", ' ', line, format_time(r.timestamp),
                           "", "", comment, "");
                break;
            }
            case RecordKind::ClockChange: {
                if (!opts.show_time) {
                    break;
                }
                print_line(opts, "", ' ', "clock change", format_time(r.timestamp),
                           "", "", "", "");
                break;
            }
            case RecordKind::Other:
                break;
        }
    }

    return coreutils::exit_code::kSuccess;
}
