// ls — list directory contents.
// C++26 showcase: std::filesystem::{directory_iterator, perms, file_type, last_write_time},
//                 std::chrono calendar formatting, std::ranges::sort, std::println.

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <print>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace {

struct Options {
    bool show_all = false;        // -a
    bool show_almost_all = false; // -A
    bool long_format = false;     // -l
    bool human = false;           // -h
    bool classify = false;        // -F
    bool reverse = false;         // -r
    bool recursive = false;       // -R
    bool sort_size = false;       // -S
    bool sort_time = false;       // -t
};

struct Entry {
    std::string name;
    fs::path full_path;
    fs::file_status st;
    std::uint64_t size = 0;
    fs::file_time_type mtime{};
};

std::string format_perms(fs::file_status st) {
    char type = '-';
    switch (st.type()) {
        case fs::file_type::directory: type = 'd'; break;
        case fs::file_type::symlink:   type = 'l'; break;
        case fs::file_type::fifo:      type = 'p'; break;
        case fs::file_type::socket:    type = 's'; break;
        case fs::file_type::block:     type = 'b'; break;
        case fs::file_type::character: type = 'c'; break;
        default: break;
    }
    const auto p = st.permissions();
    auto bit = [&](fs::perms flag, char ch) { return (p & flag) != fs::perms::none ? ch : '-'; };
    return std::format("{}{}{}{}{}{}{}{}{}{}", type,
                       bit(fs::perms::owner_read, 'r'), bit(fs::perms::owner_write, 'w'), bit(fs::perms::owner_exec, 'x'),
                       bit(fs::perms::group_read, 'r'), bit(fs::perms::group_write, 'w'), bit(fs::perms::group_exec, 'x'),
                       bit(fs::perms::others_read, 'r'), bit(fs::perms::others_write, 'w'), bit(fs::perms::others_exec, 'x'));
}

std::string format_human(std::uint64_t bytes) {
    constexpr std::array units{"B", "K", "M", "G", "T", "P"};
    double val = static_cast<double>(bytes);
    std::size_t idx = 0;
    while (val >= 1024.0 && idx + 1 < units.size()) {
        val /= 1024.0;
        ++idx;
    }
    if (idx == 0) return std::format("{}", bytes);
    return (val < 10.0) ? std::format("{:.1f}{}", val, units[idx])
                        : std::format("{:.0f}{}", val, units[idx]);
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

std::string format_time(fs::file_time_type ft) {
    using namespace std::chrono;
    const auto sys_tp = to_sys_seconds(ft);
    const auto days_tp = floor<days>(sys_tp);
    const year_month_day ymd{days_tp};
    const hh_mm_ss hms{sys_tp - days_tp};
    return std::format("{:04d}-{:02d}-{:02d} {:02d}:{:02d}",
                       static_cast<int>(ymd.year()), static_cast<unsigned>(ymd.month()),
                       static_cast<unsigned>(ymd.day()), hms.hours().count(), hms.minutes().count());
}

char indicator_for(const Entry& e) {
    if (e.st.type() == fs::file_type::directory) return '/';
    if (e.st.type() == fs::file_type::symlink) return '@';
    if (e.st.type() == fs::file_type::fifo) return '|';
    if (e.st.type() == fs::file_type::socket) return '=';
    if ((e.st.permissions() & fs::perms::owner_exec) != fs::perms::none) return '*';
    return '\0';
}

Entry make_entry(std::string name, const fs::path& full) {
    std::error_code ec;
    const auto st = fs::symlink_status(full, ec);
    const std::uint64_t sz = (st.type() == fs::file_type::regular) ? fs::file_size(full, ec) : 0;
    const auto mt = fs::last_write_time(full, ec);
    return Entry{std::move(name), full, st, ec ? 0 : sz, mt};
}

void list_entries(std::vector<Entry>& entries, const Options& opts) {
    std::ranges::sort(entries, [&](const Entry& a, const Entry& b) {
        if (opts.sort_size && a.size != b.size) return a.size > b.size;
        if (opts.sort_time && a.mtime != b.mtime) return a.mtime > b.mtime;
        return a.name < b.name;
    });
    if (opts.reverse) std::ranges::reverse(entries);

    std::size_t size_w = 0;
    if (opts.long_format) {
        for (const auto& e : entries) {
            const auto s = opts.human ? format_human(e.size) : std::to_string(e.size);
            size_w = std::max(size_w, s.size());
        }
    }

    for (const auto& e : entries) {
        std::string disp = e.name;
        if (opts.classify) {
            if (const char ind = indicator_for(e); ind != '\0') disp.push_back(ind);
        }
        if (opts.long_format) {
            std::error_code ec;
            if (e.st.type() == fs::file_type::symlink) {
                if (const auto target = fs::read_symlink(e.full_path, ec); !ec) {
                    disp += " -> " + target.string();
                }
            }
            const auto sz = opts.human ? format_human(e.size) : std::to_string(e.size);
            std::println("{} {:>{}} {} {}", format_perms(e.st), sz, size_w, format_time(e.mtime), disp);
        } else {
            std::println("{}", disp);
        }
    }
}

int list_dir(const fs::path& dir, const Options& opts, bool header, bool& printed) {
    std::error_code ec;
    std::vector<Entry> entries;
    if (opts.show_all) {
        entries.push_back(make_entry(".", dir));
        entries.push_back(make_entry("..", dir / ".."));
    }
    for (const auto& de : fs::directory_iterator(dir, ec)) {
        const std::string name = de.path().filename().string();
        if (!opts.show_all && !opts.show_almost_all && name.starts_with('.')) continue;
        entries.push_back(make_entry(name, de.path()));
    }
    if (ec) {
        std::println(stderr, "ls: cannot open directory '{}': {}", dir.string(), ec.message());
        return 1;
    }

    if (printed) std::println("");
    if (header) std::println("{}:", dir.string());
    printed = true;
    list_entries(entries, opts);

    int status = 0;
    if (opts.recursive) {
        for (const auto& e : entries) {
            if (e.name == "." || e.name == "..") continue;
            if (e.st.type() == fs::file_type::directory) {
                status |= list_dir(e.full_path, opts, true, printed);
            }
        }
    }
    return status;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    Options opts{};
    std::vector<fs::path> targets;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: ls [-aA1lhFrRSt] [FILE]...\nList directory contents.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("ls (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                switch (c) {
                    case 'a': opts.show_all = true; break;
                    case 'A': opts.show_almost_all = true; break;
                    case '1': opts.long_format = false; break;
                    case 'l': opts.long_format = true; break;
                    case 'h': opts.human = true; break;
                    case 'F': opts.classify = true; break;
                    case 'r': opts.reverse = true; break;
                    case 'R': opts.recursive = true; break;
                    case 'S': opts.sort_size = true; break;
                    case 't': opts.sort_time = true; break;
                    default:
                        std::println(stderr, "ls: invalid option -- '{}'", c);
                        return 2;
                }
            }
            continue;
        }
        targets.emplace_back(arg);
    }

    if (targets.empty()) targets.emplace_back(".");

    int status = 0;
    bool printed = false;
    const bool show_headers = opts.recursive || targets.size() > 1;
    for (const auto& t : targets) {
        std::error_code ec;
        const auto st = fs::status(t, ec);
        if (ec || !fs::exists(st)) {
            std::println(stderr, "ls: cannot access '{}': No such file or directory", t.string());
            status = 2;
            continue;
        }
        if (fs::is_directory(st)) {
            status |= list_dir(t, opts, show_headers, printed);
        } else {
            std::vector<Entry> single{make_entry(t.string(), t)};
            list_entries(single, opts);
            printed = true;
        }
    }
    return status;
}
