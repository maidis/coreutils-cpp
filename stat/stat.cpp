// stat — display file status using std::filesystem.
// C++26 showcase: std::filesystem::{status, symlink_status, file_size, hard_link_count, last_write_time},
//                 std::chrono calendar types, std::format, std::println.

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace {

std::string_view file_type_name(fs::file_type t) noexcept {
    switch (t) {
        case fs::file_type::regular:   return "regular file";
        case fs::file_type::directory: return "directory";
        case fs::file_type::symlink:   return "symbolic link";
        case fs::file_type::fifo:      return "fifo";
        case fs::file_type::socket:    return "socket";
        case fs::file_type::block:     return "block special file";
        case fs::file_type::character: return "character special file";
        default:                       return "unknown";
    }
}

std::string format_perms(fs::file_status st) {
    char type = '-';
    if (st.type() == fs::file_type::directory) type = 'd';
    else if (st.type() == fs::file_type::symlink) type = 'l';
    else if (st.type() == fs::file_type::fifo) type = 'p';
    else if (st.type() == fs::file_type::socket) type = 's';
    const auto p = st.permissions();
    auto bit = [&](fs::perms f, char c) { return (p & f) != fs::perms::none ? c : '-'; };
    return std::format("{}{}{}{}{}{}{}{}{}{}", type,
                       bit(fs::perms::owner_read, 'r'), bit(fs::perms::owner_write, 'w'), bit(fs::perms::owner_exec, 'x'),
                       bit(fs::perms::group_read, 'r'), bit(fs::perms::group_write, 'w'), bit(fs::perms::group_exec, 'x'),
                       bit(fs::perms::others_read, 'r'), bit(fs::perms::others_write, 'w'), bit(fs::perms::others_exec, 'x'));
}

template <typename FileTime>
std::chrono::sys_seconds to_sys_seconds(FileTime ft) {
    using namespace std::chrono;
    if constexpr (requires { clock_cast<system_clock>(ft); }) {
        return floor<seconds>(clock_cast<system_clock>(ft));
    } else {
        return floor<seconds>(system_clock::now() + duration_cast<system_clock::duration>(ft - FileTime::clock::now()));
    }
}

std::string format_mtime(fs::file_time_type ft) {
    using namespace std::chrono;
    const auto sys_tp = to_sys_seconds(ft);
    const auto d = floor<days>(sys_tp);
    const year_month_day ymd{d};
    const hh_mm_ss hms{sys_tp - d};
    return std::format("{:04d}-{:02d}-{:02d} {:02d}:{:02d}:{:02d} UTC",
                       static_cast<int>(ymd.year()), static_cast<unsigned>(ymd.month()),
                       static_cast<unsigned>(ymd.day()), hms.hours().count(),
                       hms.minutes().count(), hms.seconds().count());
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));

    bool dereference = false;
    std::optional<std::string_view> fmt;
    std::vector<fs::path> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: stat [-L] [-c FORMAT] FILE...\nDisplay file metadata via std::filesystem.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("stat (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-L" || arg == "--dereference")) { dereference = true; continue; }
        if (!opts_done && (arg == "-c" || arg == "--format") && i + 1 < args.size()) {
            fmt = args[++i];
            continue;
        }
        files.emplace_back(arg);
    }

    if (files.empty()) {
        std::println(stderr, "stat: missing operand");
        return 1;
    }

    int status = 0;
    for (const auto& p : files) {
        std::error_code ec;
        const auto st = dereference ? fs::status(p, ec) : fs::symlink_status(p, ec);
        if (ec || !fs::exists(st)) {
            std::println(stderr, "stat: cannot stat '{}': No such file or directory", p.string());
            status = 1;
            continue;
        }
        const std::uint64_t size = (st.type() == fs::file_type::regular) ? fs::file_size(p, ec) : 0;
        ec.clear();
        const std::uintmax_t links = fs::hard_link_count(p, ec);
        const std::uintmax_t nlink = ec ? 1 : links;
        ec.clear();
        const auto mtime = fs::last_write_time(p, ec);
        const unsigned oct = static_cast<unsigned>(st.permissions()) & 07777U;

        if (fmt) {
            std::string out;
            for (std::size_t i = 0; i < fmt->size(); ++i) {
                if ((*fmt)[i] == '%' && i + 1 < fmt->size()) {
                    switch ((*fmt)[++i]) {
                        case 'n': out += p.string(); break;
                        case 's': out += std::to_string(size); break;
                        case 'F': out += file_type_name(st.type()); break;
                        case 'a': out += std::format("{:o}", oct); break;
                        case 'A': out += format_perms(st); break;
                        case 'h': out += std::to_string(nlink); break;
                        case 'y': out += format_mtime(mtime); break;
                        case '%': out.push_back('%'); break;
                        default:  out.push_back('%'); out.push_back((*fmt)[i]); break;
                    }
                } else {
                    out.push_back((*fmt)[i]);
                }
            }
            std::println("{}", out);
        } else {
            std::println("  File: {}", p.string());
            std::println("  Size: {:<15} Type: {}", size, file_type_name(st.type()));
            std::println("Access: ({:04o}/{})  Links: {}", oct, format_perms(st), nlink);
            std::println("Modify: {}", format_mtime(mtime));
        }
    }
    return status;
}
