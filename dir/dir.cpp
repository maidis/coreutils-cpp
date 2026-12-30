// dir — list directory contents (GNU equivalent of `ls -C -b`).
#include "coreutils/args.hpp"
#include "coreutils/human.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/unicode.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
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

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "dir");

    constexpr std::array<coreutils::args::OptionSpec, 10> kOpts = {{
        {'a', "all", coreutils::args::ArgRequirement::None, 'a'},
        {'A', "almost-all", coreutils::args::ArgRequirement::None, 'A'},
        {'1', {}, coreutils::args::ArgRequirement::None, '1'},
        {'C', {}, coreutils::args::ArgRequirement::None, 'C'},
        {'F', "classify", coreutils::args::ArgRequirement::None, 'F'},
        {'r', "reverse", coreutils::args::ArgRequirement::None, 'r'},
        {'S', {}, coreutils::args::ArgRequirement::None, 'S'},
        {'t', {}, coreutils::args::ArgRequirement::None, 't'},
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
        std::println("List information about the FILEs (the current directory by default).");
        std::println("Equivalent to `ls -C -b` (multi-column with C-style escapes).\n");
        std::println("  -a, --all            do not ignore entries starting with .");
        std::println("  -A, --almost-all     do not list implied . and ..");
        std::println("  -1                   list one file per line");
        std::println("  -C                   list entries by columns (default)");
        std::println("  -F, --classify       append indicator (one of */=>@|) to entries");
        std::println("  -r, --reverse        reverse order while sorting");
        std::println("  -S                   sort by file size, largest first");
        std::println("  -t                   sort by time, newest first");
        std::println("      --help           display this help and exit");
        std::println("      --version        output version information and exit");
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(1001)) {
        coreutils::print_version("dir");
        return coreutils::exit_code::kSuccess;
    }

    const bool show_all = parsed->has('a');
    const bool almost_all = parsed->has('A');
    const bool one_per_line = parsed->has('1');
    const bool classify = parsed->has('F');
    const bool reverse = parsed->has('r');
    const bool sort_size = parsed->has('S');
    const bool sort_time = parsed->has('t');

    std::vector<std::string> targets = parsed->operands;
    if (targets.empty()) targets.emplace_back(".");

    const int term_w = coreutils::platform::terminal_width(80);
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
        if (!st->is_dir()) {
            std::println("{}", escape_c_style(targets[ti]));
            continue;
        }

        struct Item { std::string name; std::string disp; coreutils::platform::FileStat st; };
        std::vector<Item> items;
        if (show_all) {
            if (auto s = coreutils::platform::stat_file(p, false)) items.push_back({".", classify ? "./" : ".", *s});
            if (auto s = coreutils::platform::stat_file(p / "..", false)) items.push_back({"..", classify ? "../" : "..", *s});
        }
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(p, ec)) {
            const std::string name = entry.path().filename().string();
            if (!show_all && !almost_all && !name.empty() && name[0] == '.') continue;
            auto est = coreutils::platform::stat_file(entry.path(), false);
            coreutils::platform::FileStat s = est.value_or(coreutils::platform::FileStat{});
            std::string d = escape_c_style(name);
            if (classify) {
                if (s.is_dir()) d.push_back('/');
                else if (s.is_lnk()) d.push_back('@');
                else if (s.is_fifo()) d.push_back('|');
                else if (s.is_sock()) d.push_back('=');
                else if ((s.mode & 0111U) != 0) d.push_back('*');
            }
            items.push_back({name, std::move(d), s});
        }

        std::ranges::sort(items, [&](const Item& a, const Item& b) {
            if (sort_size && a.st.size != b.st.size) return a.st.size > b.st.size;
            if (sort_time && a.st.mtime_sec != b.st.mtime_sec) return a.st.mtime_sec > b.st.mtime_sec;
            return a.name < b.name;
        });
        if (reverse) std::ranges::reverse(items);

        if (one_per_line || items.empty()) {
            for (const auto& it : items) std::println("{}", it.disp);
            continue;
        }

        // Column packing (vertical column-major layout matching GNU dir -C)
        const std::size_t n = items.size();
        std::size_t best_cols = 1;
        std::vector<std::size_t> best_widths;
        for (std::size_t cols = 1; cols <= n; ++cols) {
            const std::size_t rows = (n + cols - 1) / cols;
            std::vector<std::size_t> widths(cols, 0);
            for (std::size_t idx = 0; idx < n; ++idx) {
                const std::size_t c = idx / rows;
                widths[c] = std::max(widths[c], coreutils::unicode::utf8_display_width(items[idx].disp));
            }
            std::size_t total_w = 0;
            for (std::size_t c = 0; c < cols; ++c) {
                total_w += widths[c] + (c + 1 < cols ? 2 : 0);
            }
            if (static_cast<int>(total_w) <= term_w || cols == 1) {
                best_cols = cols;
                best_widths = std::move(widths);
            } else {
                break;
            }
        }
        const std::size_t rows = (n + best_cols - 1) / best_cols;
        for (std::size_t r = 0; r < rows; ++r) {
            std::string line;
            for (std::size_t c = 0; c < best_cols; ++c) {
                const std::size_t idx = c * rows + r;
                if (idx >= n) break;
                line += items[idx].disp;
                if (c + 1 < best_cols && (c + 1) * rows + r < n) {
                    const std::size_t w = coreutils::unicode::utf8_display_width(items[idx].disp);
                    line.append(best_widths[c] - w + 2, ' ');
                }
            }
            std::println("{}", line);
        }
    }
    return rc;
}
