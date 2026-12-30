// ============================================================================
// pinky — lightweight finger information lookup program (GNU Coreutils)
// ============================================================================
//
// Utility overview:
//   Displays concise ("short", `-s` default) or detailed ("long", `-l`) user
//   information. Short mode lists currently logged-in users (optionally
//   filtered to specified USER operands) with login name, GECOS full name,
//   tty & message writability, idle time, login time, and remote host.
//   Long mode displays each specified USER's login name, real name, home
//   directory, login shell, `~/.project` (first line), and `~/.plan`.
//
// Key Modern C++26 concepts demonstrated:
//   - `std::ranges::contains` for user-list filtering.
//   - `std::filesystem::path` for cross-platform `.project` / `.plan` lookup.
//   - `coreutils::io::open_input` + `coreutils::io::read_all` for safe,
//     64 KiB-buffered file reading without manual `FILE*` cleanup.
//   - `std::format` / `std::println` for exact GNU column alignment.
//
// Algorithm design:
//   1. Parse options (`-l`, `-b`, `-h`, `-p`, `-s`, `-f`, `-w`, `-i`, `-q`,
//      `--help`, `--version`), tracking `-l` vs `-s` in order of appearance.
//   2. In long format (`-l`): require at least one USER operand; for each
//      user, query `lookup_user_by_name`, expand GECOS `&` to capitalized
//      username, print home/shell (unless `-b`), `.project` (unless `-h`),
//      and `.plan` (unless `-p`).
//   3. In short format (`-s`, default): query `get_login_sessions()`, print
//      headings unless `-f`, and emit aligned rows honoring `-w`, `-i`, `-q`.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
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

struct PinkyOptions {
    bool long_format = false;
    bool include_home_and_shell = true;
    bool include_project = true;
    bool include_plan = true;
    bool include_heading = true;
    bool include_fullname = true;
    bool include_where = true;
    bool include_idle = true;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [USER]...", prog);
    std::println("A lightweight 'finger' program; print user information.");
    std::println("");
    std::println("  -l              produce long format output for the specified USERs");
    std::println("  -b              omit the user's home directory and shell in long format");
    std::println("  -h              omit the user's project file in long format");
    std::println("  -p              omit the user's plan file in long format");
    std::println("  -s              do short format output, this is the default");
    std::println("  -f              omit the line of column headings in short format");
    std::println("  -w              omit the user's full name in short format");
    std::println("  -i              omit the user's full name and remote host in short format");
    std::println("  -q              omit the user's full name, remote host and idle time");
    std::println("                  in short format");
    std::println("      --help      display this help and exit");
    std::println("      --version   output version information and exit");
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

/// Extract full name from POSIX GECOS field (up to first ','), expanding '&'
/// into the login name with its first letter capitalized (GNU pinky convention).
std::string expand_gecos_fullname(std::string_view gecos, std::string_view login_name) {
    const std::size_t comma = gecos.find(',');
    const std::string_view raw = (comma == std::string_view::npos) ? gecos : gecos.substr(0, comma);

    std::string result;
    result.reserve(raw.size() + login_name.size());
    for (char ch : raw) {
        if (ch == '&' && !login_name.empty()) {
            result.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(login_name.front()))));
            result.append(login_name.substr(1));
        } else {
            result.push_back(ch);
        }
    }
    return result;
}

std::string format_when(std::int64_t epoch_sec) {
    const auto tm_opt = to_local_tm(static_cast<std::time_t>(epoch_sec));
    if (!tm_opt) {
        return "";
    }
    return std::format("{:04d}-{:02d}-{:02d} {:02d}:{:02d}",
                       tm_opt->tm_year + 1900,
                       tm_opt->tm_mon + 1,
                       tm_opt->tm_mday,
                       tm_opt->tm_hour,
                       tm_opt->tm_min);
}

std::string format_idle_short(std::int64_t atime_sec, std::int64_t now_sec) {
    if (atime_sec <= 0 || atime_sec > now_sec) {
        return "?????";
    }
    const std::int64_t diff = now_sec - atime_sec;
    if (diff < 60) {
        return "";
    }
    if (diff < 24 * 3600) {
        const std::int64_t hrs = diff / 3600;
        const std::int64_t mins = (diff % 3600) / 60;
        return std::format("{:02d}:{:02d}", hrs, mins);
    }
    const std::int64_t days = diff / (24 * 3600);
    return std::format("{}d", days);
}

struct TtyProbe {
    char mesg = '?';
    std::string idle = "?????";
};

TtyProbe probe_tty(const std::string& line, std::int64_t now_sec) {
    TtyProbe out{};
#if defined(_WIN32)
    (void)line;
    (void)now_sec;
    out.mesg = ' ';
    out.idle = "";
#else
    if (line.empty()) {
        return out;
    }
    const std::string dev_path = line.starts_with('/') ? line : ("/dev/" + line);
    auto st = coreutils::platform::stat_file(dev_path, true);
    if (!st) {
        return out;
    }
    // GNU pinky marks writable terminals with ' ' and non-writable with '*'.
    out.mesg = (st->mode & 0020U) ? ' ' : '*';
    out.idle = format_idle_short(st->atime_sec, now_sec);
#endif
    return out;
}

void print_long_entry(std::string_view username, const PinkyOptions& opts) {
    std::print("Login name: {:<28}In real life: ", username);

    auto uinfo = coreutils::platform::lookup_user_by_name(username);
    if (!uinfo) {
        std::println(" ???");
        std::println("");
        return;
    }

    const std::string fullname = expand_gecos_fullname(uinfo->gecos, uinfo->name);
    std::println(" {}", fullname);

    if (opts.include_home_and_shell) {
        std::println("Directory: {:<29}Shell:  {}", uinfo->home, uinfo->shell);
    }

    if (opts.include_project && !uinfo->home.empty()) {
        const std::filesystem::path project_path = std::filesystem::path(uinfo->home) / ".project";
        if (auto fp = coreutils::io::open_input(project_path.string(), false)) {
            std::string first_line;
            auto got = coreutils::io::read_record(fp->get(), first_line, '\n');
            if (got && *got) {
                while (!first_line.empty() && (first_line.back() == '\n' || first_line.back() == '\r')) {
                    first_line.pop_back();
                }
                std::println("Project: {}", first_line);
            }
        }
    }

    if (opts.include_plan && !uinfo->home.empty()) {
        const std::filesystem::path plan_path = std::filesystem::path(uinfo->home) / ".plan";
        if (auto content = coreutils::io::read_all_file(plan_path.string(), false)) {
            std::println("Plan:");
            std::print("{}", *content);
            if (!content->empty() && content->back() != '\n') {
                std::println("");
            }
        }
    }

    std::println("");
}

void print_short_entries(const std::vector<std::string>& filter_users, const PinkyOptions& opts) {
    if (opts.include_heading) {
        std::string hdr;
        hdr += std::format("{:<8}", "Login");
        if (opts.include_fullname) {
            hdr += std::format(" {:<19}", "Name");
        }
        hdr += std::format("  {:<8}", "Tty");
        if (opts.include_idle) {
            hdr += std::format(" {:<6}", "Idle");
        }
        hdr += std::format(" {:<16}", "When");
        if (opts.include_where) {
            hdr += " Where";
        }
        while (!hdr.empty() && hdr.back() == ' ') {
            hdr.pop_back();
        }
        std::println("{}", hdr);
    }

    const auto sessions = coreutils::platform::get_login_sessions();
    const std::int64_t now_sec = static_cast<std::int64_t>(
        std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));

    for (const auto& s : sessions) {
        if (!s.is_user_process || s.user.empty()) {
            continue;
        }
        if (!filter_users.empty() && !std::ranges::contains(filter_users, s.user)) {
            continue;
        }

        std::string row;
        row += std::format("{:<8}", s.user);

        if (opts.include_fullname) {
            std::string name_col = "???";
            if (auto uinfo = coreutils::platform::lookup_user_by_name(s.user)) {
                name_col = expand_gecos_fullname(uinfo->gecos, uinfo->name);
                if (name_col.size() > 19) {
                    name_col.resize(19);
                }
            }
            row += std::format(" {:<19}", name_col);
        }

        const auto probe = probe_tty(s.line, now_sec);
        row += std::format(" {}{:<8}", probe.mesg, s.line);

        if (opts.include_idle) {
            row += std::format(" {:<6}", probe.idle);
        }

        row += std::format(" {:<16}", format_when(s.login_time));

        if (opts.include_where && !s.host.empty()) {
            row += " ";
            row += s.host;
        }

        while (!row.empty() && row.back() == ' ') {
            row.pop_back();
        }
        std::println("{}", row);
    }
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);

    const std::string prog = coreutils::args::program_name(argc, argv, "pinky");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;

    static constexpr std::array<OptionSpec, 11> kOptions{{
        {'l', "",        ArgRequirement::None, 0},
        {'b', "",        ArgRequirement::None, 0},
        {'h', "",        ArgRequirement::None, 0},
        {'p', "",        ArgRequirement::None, 0},
        {'s', "",        ArgRequirement::None, 0},
        {'f', "",        ArgRequirement::None, 0},
        {'w', "",        ArgRequirement::None, 0},
        {'i', "",        ArgRequirement::None, 0},
        {'q', "",        ArgRequirement::None, 0},
        {'\0', "help",   ArgRequirement::None, kOptHelp},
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
        coreutils::print_version("pinky");
        return coreutils::exit_code::kSuccess;
    }

    PinkyOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.short_name) {
            case 'l':
                opts.long_format = true;
                break;
            case 's':
                opts.long_format = false;
                break;
            case 'b':
                opts.include_home_and_shell = false;
                break;
            case 'h':
                opts.include_project = false;
                break;
            case 'p':
                opts.include_plan = false;
                break;
            case 'f':
                opts.include_heading = false;
                break;
            case 'w':
                opts.include_fullname = false;
                break;
            case 'i':
                opts.include_fullname = false;
                opts.include_where = false;
                break;
            case 'q':
                opts.include_fullname = false;
                opts.include_where = false;
                opts.include_idle = false;
                break;
            default:
                break;
        }
    }

    if (opts.long_format && parsed->operands.empty()) {
        coreutils::error_msg(prog, "no username specified; at least one must be specified when using -l");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (opts.long_format) {
        for (const std::string& user : parsed->operands) {
            print_long_entry(user, opts);
        }
    } else {
        print_short_entries(parsed->operands, opts);
    }

    return coreutils::exit_code::kSuccess;
}
