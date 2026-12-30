// ls - list directory contents
//
// Modern C++26 concepts used:
//   - std::ranges::sort with composable comparators (name, size, mtime, extension,
//     directory-first grouping, reverse)
//   - std::expected / std::optional / std::unordered_map uid/gid caches for fast -l
//   - ANSI-aware multi-column (-C), row-major (-x), comma (-m), and long (-l) layout
//   - Cross-platform coreutils::platform::{stat_file, format_mode_string, is_tty,
//     terminal_width} and coreutils::human::format_size
//
// Algorithm design:
//   Separates command-line operands into direct entries and directories, synthesizes
//   "." and ".." for -a (omitted by std::filesystem::directory_iterator), sorts via
//   configurable multi-key comparators, and renders using exact GNU column-width
//   packing for -C (ignoring ANSI escape widths), aligned columnar fields for -l/-n,
//   and recursive pre-order traversal for -R with GNU 0/1/2 exit status semantics.

#include "coreutils/args.hpp"
#include "coreutils/human.hpp"
#include "coreutils/io.hpp"
#include "coreutils/ls_engine.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/unicode.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#if !defined(_WIN32)
#  include <sys/types.h>
#  if defined(__linux__)
#    include <sys/sysmacros.h>
#  endif
#endif

namespace {

using coreutils::args::ArgRequirement;
using coreutils::args::OptionSpec;
using coreutils::platform::FileStat;

enum OptId : int {
    kOptHelp = 256,
    kOptVersion,
    kOptSi,
    kOptColor,
    kOptGroupDirsFirst,
    kOptTimeStyle,
};

constexpr std::array<OptionSpec, 32> kAllOptions{{
    {'a', "all", ArgRequirement::None, 'a'},
    {'A', "almost-all", ArgRequirement::None, 'A'},
    {'b', "escape", ArgRequirement::None, 'b'},
    {'C', {}, ArgRequirement::None, 'C'},
    {'\0', "color", ArgRequirement::Optional, kOptColor},
    {'d', "directory", ArgRequirement::None, 'd'},
    {'f', {}, ArgRequirement::None, 'f'},
    {'F', "classify", ArgRequirement::None, 'F'},
    {'g', {}, ArgRequirement::None, 'g'},
    {'\0', "group-directories-first", ArgRequirement::None, kOptGroupDirsFirst},
    {'h', "human-readable", ArgRequirement::None, 'h'},
    {'\0', "si", ArgRequirement::None, kOptSi},
    {'i', "inode", ArgRequirement::None, 'i'},
    {'l', {}, ArgRequirement::None, 'l'},
    {'L', "dereference", ArgRequirement::None, 'L'},
    {'m', {}, ArgRequirement::None, 'm'},
    {'n', "numeric-uid-gid", ArgRequirement::None, 'n'},
    {'o', {}, ArgRequirement::None, 'o'},
    {'p', {}, ArgRequirement::None, 'p'},
    {'r', "reverse", ArgRequirement::None, 'r'},
    {'R', "recursive", ArgRequirement::None, 'R'},
    {'s', "size", ArgRequirement::None, 's'},
    {'S', {}, ArgRequirement::None, 'S'},
    {'t', {}, ArgRequirement::None, 't'},
    {'\0', "time-style", ArgRequirement::Required, kOptTimeStyle},
    {'U', {}, ArgRequirement::None, 'U'},
    {'w', "width", ArgRequirement::Required, 'w'},
    {'x', {}, ArgRequirement::None, 'x'},
    {'X', {}, ArgRequirement::None, 'X'},
    {'1', {}, ArgRequirement::None, '1'},
    {'\0', "help", ArgRequirement::None, kOptHelp},
    {'\0', "version", ArgRequirement::None, kOptVersion},
}};

enum class FormatMode {
    OnePerLine, // -1
    Columns,    // -C
    Across,     // -x
    Comma,      // -m
    Long,       // -l / -n / -g / -o
};

enum class SortMode {
    Name,
    Size,      // -S
    Time,      // -t
    Extension, // -X
    None,      // -U / -f
};

enum class IndicatorMode {
    None,
    Slash,    // -p
    Classify, // -F
};

enum class ColorWhen {
    Never,
    Auto,
    Always,
};

enum class TimeStyleKind {
    Locale,
    Iso,
    LongIso,
    FullIso,
    Custom,
};

struct ColorPalette {
    std::string dir = "01;34";
    std::string lnk = "01;36";
    std::string orphan = "01;31";
    std::string exec = "01;32";
    std::string fifo = "33";
    std::string sock = "01;35";
    std::string blk = "01;33";
    std::string chr = "01;33";
    std::string suid = "37;41";
    std::string sgid = "30;43";
    std::string sticky_ow = "30;42";
    std::string ow = "34;42";
    std::string sticky = "37;44";
    std::unordered_map<std::string, std::string> extensions; // ".tar" -> "01;31"
};

struct Config {
    bool show_all = false;        // -a
    bool show_almost_all = false; // -A
    bool list_dirs_only = false;  // -d
    bool recursive = false;       // -R
    bool reverse = false;         // -r
    bool show_inode = false;      // -i
    bool show_blocks = false;     // -s
    bool numeric_ids = false;     // -n
    bool hide_owner = false;      // -g
    bool hide_group = false;      // -o
    bool dereference = false;     // -L
    bool human_readable = false;  // -h
    bool si_units = false;        // --si
    bool group_dirs_first = false;
    bool escape_names = false;    // -b
    bool use_color = false;
    FormatMode format = FormatMode::OnePerLine;
    SortMode sort = SortMode::Name;
    IndicatorMode indicator = IndicatorMode::None;
    ColorWhen color_when = ColorWhen::Never;
    TimeStyleKind time_style = TimeStyleKind::Locale;
    std::string custom_time_fmt;
    int term_width = 80;
    std::int64_t now_epoch = 0;
    ColorPalette palette;
};

struct IdentityCache {
    std::unordered_map<std::uint32_t, std::string> users;
    std::unordered_map<std::uint32_t, std::string> groups;

    const std::string& user_name(std::uint32_t uid, bool numeric) {
        if (numeric) {
            auto [it, inserted] = users.try_emplace(uid);
            if (inserted) it->second = std::to_string(uid);
            return it->second;
        }
        auto [it, inserted] = users.try_emplace(uid);
        if (inserted) {
            if (auto info = coreutils::platform::lookup_user_by_uid(uid); info && !info->name.empty()) {
                it->second = info->name;
            } else {
                it->second = std::to_string(uid);
            }
        }
        return it->second;
    }

    const std::string& group_name(std::uint32_t gid, bool numeric) {
        if (numeric) {
            auto [it, inserted] = groups.try_emplace(gid);
            if (inserted) it->second = std::to_string(gid);
            return it->second;
        }
        auto [it, inserted] = groups.try_emplace(gid);
        if (inserted) {
            if (auto info = coreutils::platform::lookup_group_by_gid(gid); info && !info->name.empty()) {
                it->second = info->name;
            } else {
                it->second = std::to_string(gid);
            }
        }
        return it->second;
    }
};

struct Entry {
    std::string name;
    std::filesystem::path full_path;
    FileStat st{};
    bool has_stat = false;
    bool is_broken_symlink = false;
    std::optional<FileStat> target_st;
    std::string link_target;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("List information about the FILEs (the current directory by default).");
    std::println("Sort entries alphabetically if none of -cftuvSUX nor --sort is specified.");
    std::println("");
    std::println("  -a, --all                  do not ignore entries starting with .");
    std::println("  -A, --almost-all           do not list implied . and ..");
    std::println("  -b, --escape               print C-style escapes for nongraphic characters");
    std::println("  -C                         list entries by columns");
    std::println("      --color[=WHEN]         color the output WHEN; more info below");
    std::println("  -d, --directory            list directories themselves, not their contents");
    std::println("  -f                         do not sort, enable -aU, disable -ls --color");
    std::println("  -F, --classify             append indicator (one of */=>@|) to entries");
    std::println("  -g                         like -l, but do not list owner");
    std::println("      --group-directories-first");
    std::println("                             group directories before files");
    std::println("  -h, --human-readable       with -l and -s, print sizes like 1K 234M 2G etc.");
    std::println("      --si                   likewise, but use powers of 1000 not 1024");
    std::println("  -i, --inode                print the index number of each file");
    std::println("  -l                         use a long listing format");
    std::println("  -L, --dereference          when showing file information for a symbolic");
    std::println("                               link, show information for the file the link");
    std::println("                               references rather than for the link itself");
    std::println("  -m                         fill width with a comma separated list of entries");
    std::println("  -n, --numeric-uid-gid      like -l, but list numeric user and group IDs");
    std::println("  -o                         like -l, but do not list group information");
    std::println("  -p                         append / indicator to directories");
    std::println("  -r, --reverse              reverse order while sorting");
    std::println("  -R, --recursive            list subdirectories recursively");
    std::println("  -s, --size                 print the allocated size of each file, in blocks");
    std::println("  -S                         sort by file size, largest first");
    std::println("  -t                         sort by time, newest first");
    std::println("      --time-style=TIME_STYLE  time/date format with -l; see below");
    std::println("  -U                         do not sort; list entries in directory order");
    std::println("  -w, --width=COLS           set output width to COLS.  0 means no limit");
    std::println("  -x                         list entries by lines instead of by columns");
    std::println("  -X                         sort alphabetically by entry extension");
    std::println("  -1                         list one file per line");
    std::println("      --help                 display this help and exit");
    std::println("      --version              output version information and exit");
    std::println("");
    std::println("The TIME_STYLE argument can be full-iso, long-iso, iso, locale, or +FORMAT.");
    std::println("The WHEN argument to --color can be always, auto, or never.");
}

void parse_ls_colors(ColorPalette& pal) {
    auto env = coreutils::platform::get_env_var("LS_COLORS");
    if (!env || env->empty()) return;

    std::string_view sv(*env);
    std::size_t pos = 0;
    while (pos < sv.size()) {
        std::size_t colon = sv.find(':', pos);
        if (colon == std::string_view::npos) colon = sv.size();
        const std::string_view item = sv.substr(pos, colon - pos);
        if (const std::size_t eq = item.find('='); eq != std::string_view::npos) {
            const std::string_view key = item.substr(0, eq);
            const std::string_view val = item.substr(eq + 1);
            if (key == "di") pal.dir = val;
            else if (key == "ln") pal.lnk = val;
            else if (key == "or") pal.orphan = val;
            else if (key == "ex") pal.exec = val;
            else if (key == "pi") pal.fifo = val;
            else if (key == "so") pal.sock = val;
            else if (key == "bd") pal.blk = val;
            else if (key == "cd") pal.chr = val;
            else if (key == "su") pal.suid = val;
            else if (key == "sg") pal.sgid = val;
            else if (key == "tw") pal.sticky_ow = val;
            else if (key == "ow") pal.ow = val;
            else if (key == "st") pal.sticky = val;
            else if (key.starts_with("*.")) {
                pal.extensions[std::string(key.substr(1))] = std::string(val);
            }
        }
        if (colon == sv.size()) break;
        pos = colon + 1;
    }
}

std::string_view color_for_stat(const FileStat& st,
                                std::string_view name,
                                bool is_broken_symlink,
                                const ColorPalette& pal) {
    if (st.is_lnk()) {
        return is_broken_symlink ? std::string_view(pal.orphan) : std::string_view(pal.lnk);
    }
    if (st.is_dir()) {
        const bool other_writable = (st.mode & 0002U) != 0;
        const bool sticky = (st.mode & coreutils::platform::kModeSticky) != 0;
        if (sticky && other_writable) return pal.sticky_ow;
        if (other_writable) return pal.ow;
        if (sticky) return pal.sticky;
        return pal.dir;
    }
    if (st.is_fifo()) return pal.fifo;
    if (st.is_sock()) return pal.sock;
    if (st.is_blk()) return pal.blk;
    if (st.is_chr()) return pal.chr;
    if (st.is_reg()) {
        if (st.mode & coreutils::platform::kModeSetUid) return pal.suid;
        if (st.mode & coreutils::platform::kModeSetGid) return pal.sgid;
        if (st.mode & 0111U) return pal.exec;
        if (const std::size_t dot = name.rfind('.'); dot != std::string_view::npos && dot > 0) {
            std::string ext(name.substr(dot));
            if (auto it = pal.extensions.find(ext); it != pal.extensions.end()) {
                return it->second;
            }
        }
    }
    return {};
}

std::string colorize(std::string_view text, std::string_view code, bool use_color) {
    if (!use_color || code.empty()) return std::string(text);
    return std::format("\033[{}m{}\033[0m", code, text);
}

char indicator_char(const FileStat& st, IndicatorMode mode) noexcept {
    if (mode == IndicatorMode::None) return '\0';
    if (st.is_dir()) return '/';
    if (mode == IndicatorMode::Slash) return '\0';
    if (st.is_lnk()) return '@';
    if (st.is_fifo()) return '|';
    if (st.is_sock()) return '=';
    if (st.is_reg() && (st.mode & 0111U) != 0) return '*';
    return '\0';
}

std::string format_size_field(const FileStat& st, const Config& cfg) {
#if !defined(_WIN32)
    if (st.is_chr() || st.is_blk()) {
        const auto maj = static_cast<unsigned long>(major(static_cast<dev_t>(st.rdev)));
        const auto min = static_cast<unsigned long>(minor(static_cast<dev_t>(st.rdev)));
        return std::format("{:>3}, {:>3}", maj, min);
    }
#endif
    if (cfg.human_readable || cfg.si_units) {
        coreutils::human::FormatOptions ho{};
        ho.si = cfg.si_units;
        ho.round_up = true;
        return coreutils::human::format_size(st.size, ho);
    }
    return std::to_string(st.size);
}

std::string format_blocks_field(std::uint64_t blocks_512, const Config& cfg) {
    if (cfg.human_readable || cfg.si_units) {
        coreutils::human::FormatOptions ho{};
        ho.si = cfg.si_units;
        ho.round_up = true;
        return coreutils::human::format_size(blocks_512 * 512ULL, ho);
    }
    return std::to_string((blocks_512 + 1ULL) / 2ULL);
}

std::tm to_local_tm(std::int64_t sec) noexcept {
    std::time_t t = static_cast<std::time_t>(sec);
    std::tm out{};
#if defined(_WIN32)
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}

std::string format_mtime(const FileStat& st, const Config& cfg) {
    const std::tm tm_val = to_local_tm(st.mtime_sec);
    // Recent threshold: within ~6 months (182.5 days = 15778476 seconds) and not in the future.
    constexpr std::int64_t kSixMonths = 15'778'476LL;
    const bool is_recent = (st.mtime_sec <= cfg.now_epoch) && ((cfg.now_epoch - st.mtime_sec) < kSixMonths);

    char buf[128]{};
    switch (cfg.time_style) {
        case TimeStyleKind::Locale: {
            static constexpr std::array<std::string_view, 12> kMonths{
                "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
            };
            const int mon_idx = std::clamp(tm_val.tm_mon, 0, 11);
            if (is_recent) {
                return std::format("{} {:>2} {:02}:{:02}",
                                   kMonths[static_cast<std::size_t>(mon_idx)],
                                   tm_val.tm_mday, tm_val.tm_hour, tm_val.tm_min);
            }
            return std::format("{} {:>2}  {:04}",
                               kMonths[static_cast<std::size_t>(mon_idx)],
                               tm_val.tm_mday, tm_val.tm_year + 1900);
        }
        case TimeStyleKind::Iso:
            if (is_recent) {
                std::strftime(buf, sizeof(buf), "%m-%d %H:%M", &tm_val);
            } else {
                std::strftime(buf, sizeof(buf), "%Y-%m-%d ", &tm_val);
            }
            return buf;
        case TimeStyleKind::LongIso:
            std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm_val);
            return buf;
        case TimeStyleKind::FullIso: {
            char date_part[64]{};
            char tz_part[32]{};
            std::strftime(date_part, sizeof(date_part), "%Y-%m-%d %H:%M:%S", &tm_val);
            std::strftime(tz_part, sizeof(tz_part), "%z", &tm_val);
            return std::format("{}.{:09} {}", date_part, st.mtime_nsec, tz_part);
        }
        case TimeStyleKind::Custom:
            if (std::strftime(buf, sizeof(buf), cfg.custom_time_fmt.c_str(), &tm_val) == 0) {
                return {};
            }
            return buf;
    }
    return {};
}

std::string_view extension_of(std::string_view name) noexcept {
    // Leading dots do not count as extensions (e.g., ".bashrc" has empty extension).
    const std::size_t first_non_dot = name.find_first_not_of('.');
    if (first_non_dot == std::string_view::npos) return {};
    const std::size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot < first_non_dot) return {};
    return name.substr(dot + 1);
}

bool entry_is_dir_for_grouping(const Entry& e) noexcept {
    if (!e.has_stat) return false;
    if (e.st.is_dir()) return true;
    if (e.st.is_lnk() && e.target_st && e.target_st->is_dir()) return true;
    return false;
}

void sort_entries(std::vector<Entry>& entries, const Config& cfg) {
    if (cfg.sort == SortMode::None) {
        return;
    }

    std::ranges::sort(entries, [&](const Entry& a, const Entry& b) {
        if (cfg.group_dirs_first) {
            const bool a_dir = entry_is_dir_for_grouping(a);
            const bool b_dir = entry_is_dir_for_grouping(b);
            if (a_dir != b_dir) return a_dir;
        }

        int cmp = 0;
        switch (cfg.sort) {
            case SortMode::Size:
                if (a.st.size != b.st.size) cmp = (a.st.size > b.st.size) ? -1 : 1;
                else cmp = a.name.compare(b.name);
                break;
            case SortMode::Time:
                if (a.st.mtime_sec != b.st.mtime_sec) cmp = (a.st.mtime_sec > b.st.mtime_sec) ? -1 : 1;
                else if (a.st.mtime_nsec != b.st.mtime_nsec) cmp = (a.st.mtime_nsec > b.st.mtime_nsec) ? -1 : 1;
                else cmp = a.name.compare(b.name);
                break;
            case SortMode::Extension: {
                const auto ea = extension_of(a.name);
                const auto eb = extension_of(b.name);
                cmp = ea.compare(eb);
                if (cmp == 0) cmp = a.name.compare(b.name);
                break;
            }
            case SortMode::Name:
            case SortMode::None:
                cmp = a.name.compare(b.name);
                break;
        }
        return cfg.reverse ? (cmp > 0) : (cmp < 0);
    });
}

Entry build_entry(std::string name, const std::filesystem::path& full_path, const Config& cfg) {
    Entry e{};
    e.name = std::move(name);
    e.full_path = full_path;

    auto st = coreutils::platform::stat_file(full_path, cfg.dereference);
    if (!st && cfg.dereference) {
        // Fall back to lstat if dereferencing a broken symlink fails.
        st = coreutils::platform::stat_file(full_path, false);
        if (st && st->is_lnk()) {
            e.is_broken_symlink = true;
        }
    }

    if (st) {
        e.st = *st;
        e.has_stat = true;
        if (st->is_lnk()) {
            std::error_code ec;
            auto target = std::filesystem::read_symlink(full_path, ec);
            if (!ec) e.link_target = target.string();
            auto tst = coreutils::platform::stat_file(full_path, true);
            if (tst) {
                e.target_st = *tst;
            } else {
                e.is_broken_symlink = true;
            }
        }
    }
    return e;
}

struct RenderedItem {
    std::string text;
    std::size_t visible_len = 0;
};

RenderedItem render_short_item(const Entry& e,
                               const Config& cfg,
                               std::size_t ino_width,
                               std::size_t blk_width) {
    std::string out;
    std::size_t vis = 0;

    if (cfg.show_inode) {
        const std::string s = e.has_stat ? std::to_string(e.st.ino) : "?";
        if (ino_width > s.size()) {
            out.append(ino_width - s.size(), ' ');
            vis += (ino_width - s.size());
        }
        out += s;
        out.push_back(' ');
        vis += s.size() + 1;
    }

    if (cfg.show_blocks) {
        const std::string s = e.has_stat ? format_blocks_field(e.st.blocks, cfg) : "?";
        if (blk_width > s.size()) {
            out.append(blk_width - s.size(), ' ');
            vis += (blk_width - s.size());
        }
        out += s;
        out.push_back(' ');
        vis += s.size() + 1;
    }

    const std::string_view code = e.has_stat
        ? color_for_stat(e.st, e.name, e.is_broken_symlink, cfg.palette)
        : std::string_view{};
    auto fmt_name = [&](std::string_view raw) -> std::string {
        if (!cfg.escape_names) return std::string(raw);
        std::string esc;
        esc.reserve(raw.size());
        for (unsigned char c : raw) {
            if (c == ' ') esc += "\\ ";
            else if (c == '\\') esc += "\\\\";
            else if (c == '\n') esc += "\\n";
            else if (c == '\t') esc += "\\t";
            else if (c == '\r') esc += "\\r";
            else if (c < 0x20 || c == 0x7F) esc += std::format("\\{:03o}", c);
            else esc.push_back(static_cast<char>(c));
        }
        return esc;
    };
    const std::string disp = fmt_name(e.name);
    out += colorize(disp, code, cfg.use_color);
    vis += coreutils::unicode::utf8_display_width(disp);

    if (e.has_stat) {
        if (const char ind = indicator_char(e.st, cfg.indicator); ind != '\0') {
            out.push_back(ind);
            ++vis;
        }
    }

    return {std::move(out), vis};
}

void print_total_line(const std::vector<Entry>& entries, const Config& cfg) {
    if (cfg.human_readable || cfg.si_units) {
        std::uint64_t total_512 = 0;
        for (const auto& e : entries) {
            if (e.has_stat) total_512 += e.st.blocks;
        }
        coreutils::human::FormatOptions ho{};
        ho.si = cfg.si_units;
        ho.round_up = true;
        std::println("total {}", coreutils::human::format_size(total_512 * 512ULL, ho));
    } else {
        std::uint64_t total_1k = 0;
        for (const auto& e : entries) {
            if (e.has_stat) total_1k += (e.st.blocks + 1ULL) / 2ULL;
        }
        std::println("total {}", total_1k);
    }
}

void print_long_format(const std::vector<Entry>& entries,
                       const Config& cfg,
                       IdentityCache& id_cache,
                       bool show_total) {
    if (show_total) {
        print_total_line(entries, cfg);
    }
    if (entries.empty()) return;

    struct Row {
        std::string ino;
        std::string blk;
        std::string mode;
        std::string nlink;
        std::string owner;
        std::string group;
        std::string size;
        std::string mtime;
        std::string display_name;
    };

    std::vector<Row> rows;
    rows.reserve(entries.size());

    std::size_t w_ino = 0, w_blk = 0, w_nlink = 0, w_owner = 0, w_group = 0, w_size = 0;

    for (const auto& e : entries) {
        Row r{};
        if (cfg.show_inode) {
            r.ino = e.has_stat ? std::to_string(e.st.ino) : "?";
            w_ino = std::max(w_ino, r.ino.size());
        }
        if (cfg.show_blocks) {
            r.blk = e.has_stat ? format_blocks_field(e.st.blocks, cfg) : "?";
            w_blk = std::max(w_blk, r.blk.size());
        }
        if (e.has_stat) {
            r.mode = coreutils::platform::format_mode_string(e.st.mode);
            r.nlink = std::to_string(e.st.nlink);
            if (!cfg.hide_owner) r.owner = id_cache.user_name(e.st.uid, cfg.numeric_ids);
            if (!cfg.hide_group) r.group = id_cache.group_name(e.st.gid, cfg.numeric_ids);
            r.size = format_size_field(e.st, cfg);
            r.mtime = format_mtime(e.st, cfg);
        } else {
            r.mode = "??????????";
            r.nlink = "?";
            if (!cfg.hide_owner) r.owner = "?";
            if (!cfg.hide_group) r.group = "?";
            r.size = "?";
            r.mtime = "?";
        }

        w_nlink = std::max(w_nlink, r.nlink.size());
        w_owner = std::max(w_owner, r.owner.size());
        w_group = std::max(w_group, r.group.size());
        w_size = std::max(w_size, r.size.size());

        const std::string_view code = e.has_stat
            ? color_for_stat(e.st, e.name, e.is_broken_symlink, cfg.palette)
            : std::string_view{};
        auto fmt_name = [&](std::string_view raw) -> std::string {
            if (!cfg.escape_names) return std::string(raw);
            std::string esc;
            esc.reserve(raw.size());
            for (unsigned char c : raw) {
                if (c == ' ') esc += "\\ ";
                else if (c == '\\') esc += "\\\\";
                else if (c == '\n') esc += "\\n";
                else if (c == '\t') esc += "\\t";
                else if (c == '\r') esc += "\\r";
                else if (c < 0x20 || c == 0x7F) esc += std::format("\\{:03o}", c);
                else esc.push_back(static_cast<char>(c));
            }
            return esc;
        };
        r.display_name = colorize(fmt_name(e.name), code, cfg.use_color);

        if (e.has_stat && e.st.is_lnk() && !e.link_target.empty()) {
            r.display_name += " -> ";
            if (e.target_st) {
                const auto tcode = color_for_stat(*e.target_st, e.link_target, false, cfg.palette);
                r.display_name += colorize(e.link_target, tcode, cfg.use_color);
                if (const char ind = indicator_char(*e.target_st, cfg.indicator); ind != '\0') {
                    r.display_name.push_back(ind);
                }
            } else {
                r.display_name += colorize(e.link_target, cfg.palette.orphan, cfg.use_color);
            }
        } else if (e.has_stat) {
            if (const char ind = indicator_char(e.st, cfg.indicator); ind != '\0') {
                r.display_name.push_back(ind);
            }
        }

        rows.push_back(std::move(r));
    }

    for (const auto& r : rows) {
        std::string line;
        line.reserve(128);
        if (cfg.show_inode) {
            line.append(w_ino - r.ino.size(), ' ');
            line += r.ino;
            line.push_back(' ');
        }
        if (cfg.show_blocks) {
            line.append(w_blk - r.blk.size(), ' ');
            line += r.blk;
            line.push_back(' ');
        }
        line += r.mode;
        line.push_back(' ');
        line.append(w_nlink - r.nlink.size(), ' ');
        line += r.nlink;
        line.push_back(' ');
        if (!cfg.hide_owner) {
            line += r.owner;
            line.append(w_owner - r.owner.size(), ' ');
            line.push_back(' ');
        }
        if (!cfg.hide_group) {
            line += r.group;
            line.append(w_group - r.group.size(), ' ');
            line.push_back(' ');
        }
        line.append(w_size - r.size.size(), ' ');
        line += r.size;
        line.push_back(' ');
        line += r.mtime;
        line.push_back(' ');
        line += r.display_name;
        std::println("{}", line);
    }
}

void print_columns_format(const std::vector<Entry>& entries,
                          const Config& cfg,
                          bool across,
                          bool show_total) {
    if (show_total && cfg.show_blocks) {
        print_total_line(entries, cfg);
    }
    if (entries.empty()) return;

    std::size_t w_ino = 0, w_blk = 0;
    for (const auto& e : entries) {
        if (cfg.show_inode && e.has_stat) {
            w_ino = std::max(w_ino, std::to_string(e.st.ino).size());
        }
        if (cfg.show_blocks && e.has_stat) {
            w_blk = std::max(w_blk, format_blocks_field(e.st.blocks, cfg).size());
        }
    }

    std::vector<RenderedItem> items;
    items.reserve(entries.size());
    for (const auto& e : entries) {
        items.push_back(render_short_item(e, cfg, w_ino, w_blk));
    }

    const std::size_t n = items.size();
    const std::size_t max_width = (cfg.term_width <= 0)
        ? static_cast<std::size_t>(-1)
        : static_cast<std::size_t>(cfg.term_width);

    // Determine optimal number of columns that fit within terminal width (2-space gap).
    std::size_t best_cols = 1;
    std::vector<std::size_t> best_widths{0};

    const std::size_t upper_cols = std::min(n, max_width / 3 + 1);
    for (std::size_t cols = upper_cols; cols >= 1; --cols) {
        const std::size_t rows = (n + cols - 1) / cols;
        // Skip column counts where last column would be completely empty (column-major).
        if (!across && (cols - 1) * rows >= n) {
            continue;
        }

        std::vector<std::size_t> col_widths(cols, 0);
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t c = across ? (i % cols) : (i / rows);
            col_widths[c] = std::max(col_widths[c], items[i].visible_len);
        }

        std::size_t total_w = 0;
        for (std::size_t c = 0; c < cols; ++c) {
            total_w += col_widths[c];
            if (c + 1 < cols) total_w += 2;
        }

        if (total_w <= max_width || cols == 1) {
            best_cols = cols;
            best_widths = std::move(col_widths);
            break;
        }
    }

    const std::size_t rows = (n + best_cols - 1) / best_cols;
    for (std::size_t r = 0; r < rows; ++r) {
        std::string line;
        for (std::size_t c = 0; c < best_cols; ++c) {
            const std::size_t idx = across ? (r * best_cols + c) : (c * rows + r);
            if (idx >= n) break;
            line += items[idx].text;

            const bool has_next = across
                ? (c + 1 < best_cols && (r * best_cols + c + 1) < n)
                : (c + 1 < best_cols && ((c + 1) * rows + r) < n);
            if (has_next) {
                const std::size_t pad = (best_widths[c] - items[idx].visible_len) + 2;
                line.append(pad, ' ');
            }
        }
        std::println("{}", line);
    }
}

void print_comma_format(const std::vector<Entry>& entries, const Config& cfg) {
    if (entries.empty()) return;

    const std::size_t max_width = (cfg.term_width <= 0)
        ? static_cast<std::size_t>(-1)
        : static_cast<std::size_t>(cfg.term_width);

    std::string line;
    std::size_t line_vis = 0;

    for (std::size_t i = 0; i < entries.size(); ++i) {
        auto item = render_short_item(entries[i], cfg, 0, 0);
        const bool is_last = (i + 1 == entries.size());
        const std::size_t suffix_len = is_last ? 0 : 2; // ", "

        if (line_vis > 0 && (line_vis + 2 + item.visible_len + (is_last ? 0 : 1)) > max_width) {
            line += ",";
            std::println("{}", line);
            line.clear();
            line_vis = 0;
        } else if (line_vis > 0) {
            line += ", ";
            line_vis += 2;
        }

        line += item.text;
        line_vis += item.visible_len;
        (void)suffix_len;
    }

    if (!line.empty()) {
        std::println("{}", line);
    }
}

void print_one_per_line(const std::vector<Entry>& entries, const Config& cfg, bool show_total) {
    if (show_total && cfg.show_blocks) {
        print_total_line(entries, cfg);
    }
    std::size_t w_ino = 0, w_blk = 0;
    for (const auto& e : entries) {
        if (cfg.show_inode && e.has_stat) {
            w_ino = std::max(w_ino, std::to_string(e.st.ino).size());
        }
        if (cfg.show_blocks && e.has_stat) {
            w_blk = std::max(w_blk, format_blocks_field(e.st.blocks, cfg).size());
        }
    }
    for (const auto& e : entries) {
        auto item = render_short_item(e, cfg, w_ino, w_blk);
        std::println("{}", item.text);
    }
}

void print_entries(const std::vector<Entry>& entries,
                   const Config& cfg,
                   IdentityCache& id_cache,
                   bool show_total) {
    switch (cfg.format) {
        case FormatMode::Long:
            print_long_format(entries, cfg, id_cache, show_total);
            break;
        case FormatMode::Columns:
            print_columns_format(entries, cfg, false, show_total);
            break;
        case FormatMode::Across:
            print_columns_format(entries, cfg, true, show_total);
            break;
        case FormatMode::Comma:
            print_comma_format(entries, cfg);
            break;
        case FormatMode::OnePerLine:
            print_one_per_line(entries, cfg, show_total);
            break;
    }
}

void list_directory(std::string_view prog,
                    const std::filesystem::path& dir_path,
                    const std::string& display_dir,
                    const Config& cfg,
                    IdentityCache& id_cache,
                    bool print_header,
                    bool& printed_anything,
                    int& exit_status,
                    bool is_cmdline_arg) {
    std::error_code ec;
    auto it = std::filesystem::directory_iterator(dir_path, ec);
    if (ec) {
        coreutils::error_msg(prog, "cannot open directory '{}': {}", display_dir, ec.message());
        exit_status = std::max(exit_status, is_cmdline_arg ? coreutils::exit_code::kMisuse : coreutils::exit_code::kFailure);
        return;
    }

    std::vector<Entry> entries;
    if (cfg.show_all) {
        entries.push_back(build_entry(".", dir_path / ".", cfg));
        entries.push_back(build_entry("..", dir_path / "..", cfg));
    }

    for (; !ec && it != std::filesystem::directory_iterator{}; it.increment(ec)) {
        const auto child_path = it->path();
        const std::string name = child_path.filename().string();
        if (!cfg.show_all && !cfg.show_almost_all && !name.empty() && name[0] == '.') {
            continue;
        }
        entries.push_back(build_entry(name, child_path, cfg));
    }
    if (ec) {
        coreutils::error_msg(prog, "reading directory '{}': {}", display_dir, ec.message());
        exit_status = std::max(exit_status, coreutils::exit_code::kFailure);
    }

    sort_entries(entries, cfg);

    if (printed_anything) {
        std::println("");
    }
    if (print_header) {
        std::println("{}:", display_dir);
    }
    printed_anything = true;

    print_entries(entries, cfg, id_cache, true);

    if (cfg.recursive) {
        for (const auto& e : entries) {
            if (e.name == "." || e.name == "..") continue;
            if (!e.has_stat) continue;
            // Recurse into real directories (or symlinked directories only when -L).
            const bool should_recurse = e.st.is_dir() && (!e.st.is_lnk() || cfg.dereference);
            if (!should_recurse) continue;

            std::string sub_display = display_dir;
            if (!sub_display.empty() && sub_display.back() != '/' && sub_display.back() != '\\') {
                sub_display.push_back('/');
            }
            sub_display += e.name;

            list_directory(prog, e.full_path, sub_display, cfg, id_cache, true, printed_anything, exit_status, false);
        }
    }
}

bool parse_time_style(std::string_view val, Config& cfg) {
    if (val.starts_with("posix-")) {
        val.remove_prefix(6);
    }
    if (val == "locale") {
        cfg.time_style = TimeStyleKind::Locale;
        return true;
    }
    if (val == "iso") {
        cfg.time_style = TimeStyleKind::Iso;
        return true;
    }
    if (val == "long-iso") {
        cfg.time_style = TimeStyleKind::LongIso;
        return true;
    }
    if (val == "full-iso") {
        cfg.time_style = TimeStyleKind::FullIso;
        return true;
    }
    if (val.starts_with('+')) {
        cfg.time_style = TimeStyleKind::Custom;
        cfg.custom_time_fmt = std::string(val.substr(1));
        return true;
    }
    return false;
}

} // namespace

namespace coreutils::ls_engine {

int run(int argc, char* argv[], Mode mode) {
    coreutils::io::init_stdio();
    const std::string_view fallback =
        (mode == Mode::Dir) ? "dir" : (mode == Mode::Vdir ? "vdir" : "ls");
    const std::string prog = coreutils::args::program_name(argc, argv, fallback);

    auto parsed = coreutils::args::parse(argc, argv, kAllOptions);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kMisuse;
    }

    if (parsed->has_id(kOptHelp)) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kOptVersion)) {
        coreutils::print_version(fallback);
        return coreutils::exit_code::kSuccess;
    }

    Config cfg{};
    const bool stdout_tty = coreutils::platform::is_tty(1);
    if (mode == Mode::Dir) {
        cfg.format = FormatMode::Columns;
        cfg.escape_names = true;
    } else if (mode == Mode::Vdir) {
        cfg.format = FormatMode::Long;
        cfg.escape_names = true;
    } else {
        cfg.format = stdout_tty ? FormatMode::Columns : FormatMode::OnePerLine;
    }
    cfg.term_width = stdout_tty ? coreutils::platform::terminal_width(80) : 80;
    cfg.now_epoch = static_cast<std::int64_t>(std::time(nullptr));

    if (auto ts_env = coreutils::platform::get_env_var("TIME_STYLE"); ts_env && !ts_env->empty()) {
        (void)parse_time_style(*ts_env, cfg);
    }

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'a': cfg.show_all = true; break;
            case 'A': cfg.show_almost_all = true; break;
            case 'b': cfg.escape_names = true; break;
            case 'C': cfg.format = FormatMode::Columns; break;
            case '1': cfg.format = FormatMode::OnePerLine; break;
            case 'm': cfg.format = FormatMode::Comma; break;
            case 'x': cfg.format = FormatMode::Across; break;
            case 'l':
                cfg.format = FormatMode::Long;
                break;
            case 'n':
                cfg.format = FormatMode::Long;
                cfg.numeric_ids = true;
                break;
            case 'g':
                cfg.format = FormatMode::Long;
                cfg.hide_owner = true;
                break;
            case 'o':
                cfg.format = FormatMode::Long;
                cfg.hide_group = true;
                break;
            case 'd': cfg.list_dirs_only = true; break;
            case 'f':
                cfg.show_all = true;
                cfg.sort = SortMode::None;
                cfg.show_blocks = false;
                cfg.color_when = ColorWhen::Never;
                if (cfg.format == FormatMode::Long) {
                    cfg.format = stdout_tty ? FormatMode::Columns : FormatMode::OnePerLine;
                }
                break;
            case 'F': cfg.indicator = IndicatorMode::Classify; break;
            case 'p': cfg.indicator = IndicatorMode::Slash; break;
            case 'h': cfg.human_readable = true; cfg.si_units = false; break;
            case kOptSi: cfg.si_units = true; cfg.human_readable = false; break;
            case 'i': cfg.show_inode = true; break;
            case 'L': cfg.dereference = true; break;
            case 'r': cfg.reverse = true; break;
            case 'R': cfg.recursive = true; break;
            case 's': cfg.show_blocks = true; break;
            case 'S': cfg.sort = SortMode::Size; break;
            case 't': cfg.sort = SortMode::Time; break;
            case 'X': cfg.sort = SortMode::Extension; break;
            case 'U': cfg.sort = SortMode::None; break;
            case kOptGroupDirsFirst: cfg.group_dirs_first = true; break;
            case 'w': {
                auto w = coreutils::parse::parse_int64(opt.value.value_or(""));
                if (!w || *w < 0) {
                    coreutils::error_msg(prog, "invalid line width: '{}'", opt.value.value_or(""));
                    return coreutils::exit_code::kMisuse;
                }
                cfg.term_width = static_cast<int>(*w);
                break;
            }
            case kOptColor: {
                const std::string_view w = opt.value ? std::string_view(*opt.value) : "always";
                if (w == "always" || w == "yes" || w == "force") {
                    cfg.color_when = ColorWhen::Always;
                } else if (w == "auto" || w == "tty" || w == "if-tty") {
                    cfg.color_when = ColorWhen::Auto;
                } else if (w == "never" || w == "no" || w == "none") {
                    cfg.color_when = ColorWhen::Never;
                } else {
                    coreutils::error_msg(prog, "invalid argument '{}' for '--color'", w);
                    coreutils::print_try_help(prog);
                    return coreutils::exit_code::kMisuse;
                }
                break;
            }
            case kOptTimeStyle:
                if (!parse_time_style(opt.value.value_or(""), cfg)) {
                    coreutils::error_msg(prog, "invalid argument '{}' for 'time style'", opt.value.value_or(""));
                    coreutils::print_try_help(prog);
                    return coreutils::exit_code::kMisuse;
                }
                break;
            default:
                break;
        }
    }

    cfg.use_color = (cfg.color_when == ColorWhen::Always) ||
                    (cfg.color_when == ColorWhen::Auto && stdout_tty);
    if (cfg.use_color) {
        parse_ls_colors(cfg.palette);
    }

    std::vector<std::string> targets = parsed->operands;
    if (targets.empty()) {
        targets.emplace_back(".");
    }

    IdentityCache id_cache;
    int exit_status = coreutils::exit_code::kSuccess;

    std::vector<Entry> file_entries;
    std::vector<Entry> dir_entries;

    for (const auto& arg : targets) {
        const std::filesystem::path p(arg);
        const bool trailing_slash = !arg.empty() && (arg.back() == '/' || arg.back() == '\\');
        // GNU ls rule: follow command-line symlink unless -l (or -F/-d) without -L and without trailing '/'.
        const bool follow_for_dir_check = !cfg.list_dirs_only &&
            (cfg.dereference || trailing_slash || (cfg.format != FormatMode::Long && cfg.indicator != IndicatorMode::Classify));

        auto st_check = coreutils::platform::stat_file(p, follow_for_dir_check);
        if (!st_check) {
            // Try lstat in case it is a dangling symlink.
            auto lst = coreutils::platform::stat_file(p, false);
            if (!lst) {
                coreutils::error_msg(prog, "cannot access '{}': No such file or directory", arg);
                exit_status = coreutils::exit_code::kMisuse;
                continue;
            }
            file_entries.push_back(build_entry(arg, p, cfg));
            continue;
        }

        if (!cfg.list_dirs_only && st_check->is_dir()) {
            Entry d = build_entry(arg, p, cfg);
            dir_entries.push_back(std::move(d));
        } else {
            file_entries.push_back(build_entry(arg, p, cfg));
        }
    }

    bool printed_anything = false;

    if (!file_entries.empty()) {
        sort_entries(file_entries, cfg);
        print_entries(file_entries, cfg, id_cache, false);
        printed_anything = true;
    }

    if (!dir_entries.empty()) {
        sort_entries(dir_entries, cfg);
        const bool print_headers = cfg.recursive || (targets.size() > 1);
        for (const auto& d : dir_entries) {
            list_directory(prog, d.full_path, d.name, cfg, id_cache, print_headers, printed_anything, exit_status, true);
        }
    }

    return exit_status;
}

} // namespace coreutils::ls_engine
