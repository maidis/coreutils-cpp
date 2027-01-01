// pr — paginate or columnate text files for printing.
// C++26 showcase: <chrono> UTC header timestamp, std::format column alignment, std::from_chars, std::span.

#include <algorithm>
#include <charconv>
#include <chrono>
#include <fstream>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

std::string current_utc_stamp() {
    using namespace std::chrono;
    const auto now = floor<minutes>(system_clock::now());
    const auto d = floor<days>(now);
    const year_month_day ymd{d};
    const hh_mm_ss hms{now - d};
    return std::format("{:04d}-{:02d}-{:02d} {:02d}:{:02d}",
                       static_cast<int>(ymd.year()), static_cast<unsigned>(ymd.month()),
                       static_cast<unsigned>(ymd.day()), hms.hours().count(), hms.minutes().count());
}

struct Options {
    std::size_t page_len = 66;
    std::size_t page_width = 72;
    std::size_t columns = 1;
    bool omit_header = false;
    bool number_lines = false;
    bool double_space = false;
    std::string header;
    std::string sep = " ";
};

void format_file(std::istream& in, std::string_view name, const Options& opts) {
    std::vector<std::string> lines;
    std::string line;
    std::size_t lineno = 1;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (opts.number_lines) {
            lines.push_back(std::format("{:5}\t{}", lineno++, line));
        } else {
            lines.push_back(std::move(line));
        }
    }

    const std::string stamp = current_utc_stamp();
    const std::string title = opts.header.empty() ? std::string(name) : opts.header;
    const std::size_t overhead = opts.omit_header ? 0 : 10; // 5-line header + 5-line trailer
    const std::size_t body_lines = (opts.page_len > overhead) ? (opts.page_len - overhead) : 1;
    const std::size_t step_rows = opts.double_space ? std::max<std::size_t>(1, body_lines / 2) : body_lines;
    const std::size_t per_page = step_rows * opts.columns;
    const std::size_t sep_total = (opts.columns > 1) ? (opts.columns - 1) * opts.sep.size() : 0;
    const std::size_t col_width = (opts.columns > 1 && opts.page_width > sep_total)
        ? std::max<std::size_t>(1, (opts.page_width - sep_total) / opts.columns)
        : 1;

    std::size_t page = 1;
    for (std::size_t offset = 0; offset < lines.size(); offset += per_page, ++page) {
        if (!opts.omit_header) {
            std::println("\n\n{}  {}  Page {}\n\n", stamp, title, page);
        }

        const std::size_t count = std::min(per_page, lines.size() - offset);
        const std::size_t rows = (opts.columns == 1) ? count : std::min(step_rows, count);
        std::size_t printed = 0;

        for (std::size_t r = 0; r < rows; ++r) {
            if (opts.columns == 1) {
                std::println("{}", lines[offset + r]);
            } else {
                std::string row;
                for (std::size_t c = 0; c < opts.columns; ++c) {
                    const std::size_t idx = offset + c * rows + r;
                    if (c > 0) row += opts.sep;
                    if (idx < offset + count) {
                        std::string_view cell = lines[idx];
                        if (cell.size() > col_width) cell = cell.substr(0, col_width);
                        if (c + 1 < opts.columns) row += std::format("{:<{}}", cell, col_width);
                        else row += cell;
                    }
                }
                std::println("{}", row);
            }
            ++printed;
            if (opts.double_space && printed < body_lines) {
                std::println("");
                ++printed;
            }
        }

        if (!opts.omit_header) {
            while (printed < body_lines) { std::println(""); ++printed; }
            std::print("\n\n\n\n\n");
        }
    }
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    Options opts;
    std::vector<std::string_view> files;

    auto parse_pos = [](std::string_view v, std::size_t& dst) -> bool {
        auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), dst);
        return ec == std::errc{} && ptr == v.data() + v.size() && dst > 0;
    };

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: pr [-dnt] [-COLUMN] [-h HEADER] [-l LINES] [-w WIDTH] [FILE]...\n"
                         "Paginate or columnate FILE(s) for printing.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("pr (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-t" || arg == "--omit-header")) { opts.omit_header = true; continue; }
        if (!opts_done && (arg == "-n" || arg == "--number-lines")) { opts.number_lines = true; continue; }
        if (!opts_done && (arg == "-d" || arg == "--double-space")) { opts.double_space = true; continue; }
        if (!opts_done && (arg == "-h" || arg == "--header") && i + 1 < args.size()) { opts.header = args[++i]; continue; }
        if (!opts_done && (arg == "-s" || arg == "--separator") && i + 1 < args.size()) { opts.sep = args[++i]; continue; }
        if (!opts_done && (arg == "-l" || arg == "--length") && i + 1 < args.size()) {
            if (!parse_pos(args[++i], opts.page_len)) { std::println(stderr, "pr: invalid page length"); return 1; }
            continue;
        }
        if (!opts_done && (arg == "-w" || arg == "--width") && i + 1 < args.size()) {
            if (!parse_pos(args[++i], opts.page_width)) { std::println(stderr, "pr: invalid page width"); return 1; }
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] >= '1' && arg[1] <= '9') {
            if (!parse_pos(arg.substr(1), opts.columns)) { std::println(stderr, "pr: invalid column count"); return 1; }
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 't') opts.omit_header = true;
                else if (c == 'n') opts.number_lines = true;
                else if (c == 'd') opts.double_space = true;
                else { std::println(stderr, "pr: invalid option -- '{}'", c); return 1; }
            }
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-') { std::println(stderr, "pr: unrecognized option '{}'", arg); return 1; }
        files.push_back(arg);
    }

    if (files.empty()) files.push_back("-");

    int status = 0;
    for (std::string_view path : files) {
        if (path == "-") {
            format_file(std::cin, "", opts);
        } else {
            std::ifstream in{std::string(path)};
            if (!in) { std::println(stderr, "pr: {}: No such file", path); status = 1; continue; }
            format_file(in, path, opts);
        }
    }
    return status;
}
