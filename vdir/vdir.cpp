// vdir — list directory contents verbosely (GNU equivalent of `ls -l -b`).
#include "coreutils/args.hpp"
#include "coreutils/human.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <ctime>
#include <filesystem>
#include <format>
#include <print>
#include <string>
#include <vector>

namespace {

std::string escape_c_style(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    for (unsigned char c : name) {
        if (c == ' ') out += "\\ ";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c == '\r') out += "\\r";
        else if (c < 0x20 || c == 0x7F) out += std::format("\\{:03o}", c);
        else out.push_back(static_cast<char>(c));
    }
    return out;
}

std::string format_mtime(std::int64_t sec) {
    std::tm tm_val{};
    const auto t = static_cast<std::time_t>(sec);
#if defined(_WIN32)
    localtime_s(&tm_val, &t);
#else
    localtime_r(&t, &tm_val);
#endif
    char buf[32]{};
    const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
    const bool recent = (now - sec >= 0 && now - sec < 180LL * 86400LL);
    std::strftime(buf, sizeof(buf), recent ? "%b %e %H:%M" : "%b %e  %Y", &tm_val);
    return std::string(buf);
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "vdir");

    constexpr std::array<coreutils::args::OptionSpec, 9> kOpts = {{
        {'a', "all", coreutils::args::ArgRequirement::None, 'a'},
        {'A', "almost-all", coreutils::args::ArgRequirement::None, 'A'},
        {'h', "human-readable", coreutils::args::ArgRequirement::None, 'h'},
        {'r', "reverse", coreutils::args::ArgRequirement::None, 'r'},
        {'S', {}, coreutils::args::ArgRequirement::None, 'S'},
        {'t', {}, coreutils::args::ArgRequirement::None, 't'},
        {'n', "numeric-uid-gid", coreutils::args::ArgRequirement::None, 'n'},
        {'\0', "help", coreutils::args::ArgRequirement::None, 1000},
        {'\0', "version", coreutils::args::ArgRequirement::None, 1001},
    }};

    auto parsed = coreutils::args::parse(argc, argv, kOpts);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kMisuse;
    }
    if (parsed->has_id(1000)) {
        std::println("Usage: {} [OPTION]... [FILE]...", prog);
        std::println("List information about the FILEs in long format (equivalent to `ls -l -b`).\n");
        std::println("  -a, --all            do not ignore entries starting with .");
        std::println("  -A, --almost-all     do not list implied . and ..");
        std::println("  -h, --human-readable print sizes like 1K 234M 2G etc.");
        std::println("  -n, --numeric-uid-gid list numeric user and group IDs");
        std::println("  -r, --reverse        reverse order while sorting");
        std::println("  -S                   sort by file size, largest first");
        std::println("  -t                   sort by time, newest first");
        std::println("      --help           display this help and exit");
        std::println("      --version        output version information and exit");
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(1001)) {
        coreutils::print_version("vdir");
        return coreutils::exit_code::kSuccess;
    }

    const bool show_all = parsed->has('a');
    const bool almost_all = parsed->has('A');
    const bool human = parsed->has('h');
    const bool numeric = parsed->has('n');
    const bool reverse = parsed->has('r');
    const bool sort_size = parsed->has('S');
    const bool sort_time = parsed->has('t');

    std::vector<std::string> targets = parsed->operands;
    if (targets.empty()) targets.emplace_back(".");

    int rc = coreutils::exit_code::kSuccess;
    for (std::size_t ti = 0; ti < targets.size(); ++ti) {
        const std::filesystem::path p(targets[ti]);
        auto st = coreutils::platform::stat_file(p, true);
        if (!st) {
            coreutils::error_msg(prog, "cannot access '{}': No such file or directory", targets[ti]);
            rc = coreutils::exit_code::kMisuse;
            continue;
        }
        if (targets.size() > 1) {
            if (ti > 0) std::println("");
            std::println("{}:", targets[ti]);
        }

        struct Row {
            std::string name, mode, nlink, user, group, size, mtime, display;
            coreutils::platform::FileStat st;
        };
        std::vector<Row> rows;
        std::uint64_t total_blocks = 0;

        auto add_entry = [&](const std::filesystem::path& ep, const std::string& name) {
            auto est = coreutils::platform::stat_file(ep, false);
            if (!est) return;
            total_blocks += (est->blocks + 1) / 2;
            std::string uname = numeric ? std::to_string(est->uid)
                : (coreutils::platform::lookup_user_by_uid(est->uid).transform([](auto u){ return u.name; }).value_or(std::to_string(est->uid)));
            std::string gname = numeric ? std::to_string(est->gid)
                : (coreutils::platform::lookup_group_by_gid(est->gid).transform([](auto g){ return g.name; }).value_or(std::to_string(est->gid)));
            std::string sz = human ? coreutils::human::format_size(est->size) : std::to_string(est->size);
            std::string disp = escape_c_style(name);
            if (est->is_lnk()) {
                std::error_code lec;
                auto tgt = std::filesystem::read_symlink(ep, lec);
                if (!lec) disp += " -> " + escape_c_style(tgt.string());
            }
            rows.push_back({name, coreutils::platform::format_mode_string(est->mode),
                            std::to_string(est->nlink), uname, gname, sz, format_mtime(est->mtime_sec), disp, *est});
        };

        if (!st->is_dir()) {
            add_entry(p, targets[ti]);
        } else {
            if (show_all) {
                add_entry(p, ".");
                add_entry(p / "..", "..");
            }
            std::error_code ec;
            for (const auto& entry : std::filesystem::directory_iterator(p, ec)) {
                const std::string name = entry.path().filename().string();
                if (!show_all && !almost_all && !name.empty() && name[0] == '.') continue;
                add_entry(entry.path(), name);
            }
            std::println("total {}", total_blocks);
        }

        std::ranges::sort(rows, [&](const Row& a, const Row& b) {
            if (sort_size && a.st.size != b.st.size) return a.st.size > b.st.size;
            if (sort_time && a.st.mtime_sec != b.st.mtime_sec) return a.st.mtime_sec > b.st.mtime_sec;
            return a.name < b.name;
        });
        if (reverse) std::ranges::reverse(rows);

        std::size_t w_lnk = 0, w_usr = 0, w_grp = 0, w_sz = 0;
        for (const auto& r : rows) {
            w_lnk = std::max(w_lnk, r.nlink.size());
            w_usr = std::max(w_usr, r.user.size());
            w_grp = std::max(w_grp, r.group.size());
            w_sz  = std::max(w_sz,  r.size.size());
        }
        for (const auto& r : rows) {
            std::println("{} {:>{}} {:<{}} {:<{}} {:>{}} {} {}",
                         r.mode, r.nlink, w_lnk, r.user, w_usr, r.group, w_grp, r.size, w_sz, r.mtime, r.display);
        }
    }
    return rc;
}
