/**
 * @file pr.cpp
 * @brief Modern C++26 implementation of GNU `pr` (convert text files for printing).
 *
 * Key C++26 & Systems Concepts Demonstrated:
 *  - Full GNU pagination engine with 5-line headers (`date  header  Page N`), 5-line trailers or
 *    form-feed (`-f`/`-F`) page breaks, page ranges (`+FIRST[:LAST]`), and double spacing (`-d`).
 *  - Multi-column layout (`-COLUMN`/`--columns=N`) in both column-down (default) and row-across
 *    (`-a/--across`) order, plus parallel file merging (`-m/--merge`).
 *  - Line numbering (`-n[SEP[DIGITS]]`, `-N`), page offset indentation (`-o`), custom column
 *    separators (`-s`, `-S`), tab expansion (`-e`), control/nonprinting escapes (`-c`, `-v`),
 *    and width/truncation control (`-w`, `-W`, `-J`).
 *  - Cross-platform timestamp formatting (`localtime_r` / `localtime_s`) using `coreutils::platform::stat_file`.
 *
 * Algorithm Design:
 *  Legacy `+FIRST[:LAST]` and `-COLUMN` tokens are normalized before calling `coreutils::args::parse`.
 *  Input streams are read page-by-page (respecting embedded `\f` form feeds unless `-T` is set),
 *  arranged into either single-column, multi-column, or merged-file grids, and formatted with exact
 *  header centering and trailer padding.
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <expected>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "pr";
constexpr int kHeaderLines = 5;
constexpr int kTrailerLines = 5;

struct Options {
    std::uint64_t first_page = 1;
    std::optional<std::uint64_t> last_page;
    int columns = 1;
    bool across = false;
    bool double_space = false;
    bool form_feed = false;
    bool omit_header = false;
    bool omit_pagination = false;
    bool merge_files = false;
    bool join_lines = false;
    bool no_file_warnings = false;
    bool show_control = false;
    bool show_nonprinting = false;

    int page_length = 66;
    int page_width = 72;
    bool explicit_w = false;
    bool explicit_W = false;
    int indent_margin = 0;

    std::optional<std::string> custom_header;
    std::string date_format = "%Y-%m-%d %H:%M";

    bool number_lines = false;
    char number_sep = '\t';
    int number_digits = 5;
    std::int64_t first_line_number = 1;

    bool custom_sep = false;
    std::string separator = " ";

    bool expand_tabs = false;
    char input_tab_char = '\t';
    int input_tab_width = 8;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Paginate or columnate FILE(s) for printing.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  +FIRST_PAGE[:LAST_PAGE], --pages=FIRST_PAGE[:LAST_PAGE]");
    std::println("                    begin [stop] printing with page FIRST_[LAST_]PAGE");
    std::println("  -COLUMN, --columns=COLUMN");
    std::println("                    output COLUMN columns and print columns down");
    std::println("  -a, --across      print columns across rather than down, used together");
    std::println("                    with -COLUMN");
    std::println("  -c, --show-control-chars");
    std::println("                    use hat notation (^G) and octal backslash notation");
    std::println("  -d, --double-space  double space the output");
    std::println("  -D, --date-format=FORMAT  use FORMAT for the header date");
    std::println("  -e[CHAR[WIDTH]], --expand-tabs[=CHAR[WIDTH]]");
    std::println("                    expand input CHARs (TABs) to tab WIDTH (8)");
    std::println("  -f, -F, --form-feed  use form feeds instead of newlines to separate pages");
    std::println("  -h, --header=HEADER  use a centered HEADER instead of filename in page header");
    std::println("  -J, --join-lines  merge full lines, turns off -W line truncation");
    std::println("  -l, --length=PAGE_LENGTH  set the page length to PAGE_LENGTH (66) lines");
    std::println("  -m, --merge       print all files in parallel, one in each column");
    std::println("  -n[SEP[DIGITS]], --number-lines[=SEP[DIGITS]]");
    std::println("                    number lines, use DIGITS (5) digits, then SEP (TAB)");
    std::println("  -N, --first-line-number=NUMBER");
    std::println("                    start counting with NUMBER at 1st line of first page printed");
    std::println("  -o, --indent=MARGIN  offset each line with MARGIN (zero) spaces");
    std::println("  -r, --no-file-warnings  omit warning when a file cannot be opened");
    std::println("  -s[CHAR], --separator[=CHAR]  separate columns by a single character (TAB)");
    std::println("  -S[STRING], --sep-string[=STRING]  separate columns by STRING");
    std::println("  -t, --omit-header omit page headers and trailers");
    std::println("  -T, --omit-pagination  omit page headers and trailers, eliminate form feeds");
    std::println("  -v, --show-nonprinting  use octal backslash notation");
    std::println("  -w, --width=PAGE_WIDTH  set page width to PAGE_WIDTH (72) for multi-column");
    std::println("  -W, --page-width=PAGE_WIDTH  set page width to PAGE_WIDTH (72) always");
    std::println("      --help        display this help and exit");
    std::println("      --version     output version information and exit");
}

[[nodiscard]] std::string format_timestamp(std::time_t t, const std::string& fmt) {
    std::tm tm_val{};
#if defined(_WIN32)
    localtime_s(&tm_val, &t);
#else
    localtime_r(&t, &tm_val);
#endif
    char buf[128]{};
    const std::size_t n = std::strftime(buf, sizeof(buf), fmt.c_str(), &tm_val);
    return std::string(buf, n);
}

[[nodiscard]] std::string file_date_string(std::string_view path, const std::string& fmt) {
    std::time_t t = std::time(nullptr);
    if (!path.empty() && path != "-") {
        if (auto st = coreutils::platform::stat_file(path, true); st) {
            t = static_cast<std::time_t>(st->mtime_sec);
        }
    }
    return format_timestamp(t, fmt);
}

/// Preprocess `+FIRST[:LAST]` and `-COLUMN` before `--` so `coreutils::args::parse` handles all options.
[[nodiscard]] std::vector<std::string> preprocess_args(int argc, char* argv[]) {
    std::vector<std::string> out;
    bool after_dd = false;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (after_dd) {
            out.emplace_back(arg);
            continue;
        }
        if (arg == "--") {
            after_dd = true;
            out.emplace_back(arg);
            continue;
        }
        if (arg.size() >= 2 && arg[0] == '+' && arg[1] >= '0' && arg[1] <= '9') {
            out.push_back("--pages=" + std::string(arg.substr(1)));
            continue;
        }
        if (arg.size() >= 2 && arg[0] == '-' && arg[1] >= '0' && arg[1] <= '9') {
            out.push_back("--columns=" + std::string(arg.substr(1)));
            continue;
        }
        out.emplace_back(arg);
    }
    return out;
}

/// Expand tabs and/or apply `-c` / `-v` character escaping to a line.
[[nodiscard]] std::string transform_line(std::string_view raw, const Options& opts) {
    std::string out;
    out.reserve(raw.size() + 16);
    int col = 0;

    for (unsigned char uc : raw) {
        if (opts.expand_tabs && static_cast<char>(uc) == opts.input_tab_char) {
            const int step = std::max(1, opts.input_tab_width);
            const int spaces = step - (col % step);
            out.append(static_cast<std::size_t>(spaces), ' ');
            col += spaces;
            continue;
        }
        if (opts.show_control) {
            if (uc < 0x20 && uc != '\t') {
                out.push_back('^');
                out.push_back(static_cast<char>(uc + 0x40));
                col += 2;
                continue;
            }
            if (uc == 0x7F) {
                out += "^?";
                col += 2;
                continue;
            }
            if (uc >= 0x80) {
                out += std::format("\\{:03o}", static_cast<unsigned int>(uc));
                col += 4;
                continue;
            }
        } else if (opts.show_nonprinting) {
            if ((uc < 0x20 && uc != '\t') || uc >= 0x7F) {
                out += std::format("\\{:03o}", static_cast<unsigned int>(uc));
                col += 4;
                continue;
            }
        }
        out.push_back(static_cast<char>(uc));
        if (uc == '\t') {
            col += 8 - (col % 8);
        } else {
            ++col;
        }
    }
    return out;
}

/// Truncate or pad a string to exact column width (treating tabs as 8-space aligned).
[[nodiscard]] std::string fit_column(std::string_view s, int width, bool pad, bool truncate) {
    std::string out;
    out.reserve(static_cast<std::size_t>(std::max(0, width)));
    int col = 0;

    for (char c : s) {
        const int adv = (c == '\t') ? (8 - (col % 8)) : 1;
        if (truncate && col + adv > width) {
            break;
        }
        out.push_back(c);
        col += adv;
    }

    if (pad && col < width) {
        out.append(static_cast<std::size_t>(width - col), ' ');
    }
    return out;
}

/// Build the GNU `pr` 5-line page header.
void emit_header(std::string& out,
                 const Options& opts,
                 std::string_view date_str,
                 std::string_view header_title,
                 std::uint64_t page_num) {
    const std::string page_str = std::format("Page {}", page_num);
    const int w = std::max(opts.page_width, static_cast<int>(date_str.size() + page_str.size() + 4));

    std::string hdr_line;
    if (opts.indent_margin > 0) {
        hdr_line.append(static_cast<std::size_t>(opts.indent_margin), ' ');
    }

    const int left_len = static_cast<int>(date_str.size());
    const int right_len = static_cast<int>(page_str.size());
    const int title_len = static_cast<int>(header_title.size());
    const int avail = w - left_len - right_len;

    hdr_line.append(date_str);
    if (avail > title_len) {
        const int pad_total = avail - title_len;
        const int pad_left = pad_total / 2;
        const int pad_right = pad_total - pad_left;
        hdr_line.append(static_cast<std::size_t>(pad_left), ' ');
        hdr_line.append(header_title);
        hdr_line.append(static_cast<std::size_t>(pad_right), ' ');
    } else {
        hdr_line.append("  ");
        hdr_line.append(header_title);
        hdr_line.append("  ");
    }
    hdr_line.append(page_str);

    out.append("\n\n");
    out.append(hdr_line);
    out.append("\n\n\n");
}

void emit_trailer(std::string& out, const Options& opts, int body_lines_emitted, int body_capacity) {
    if (opts.omit_header || opts.omit_pagination) return;
    if (opts.form_feed) {
        out.push_back('\f');
    } else {
        const int pad = std::max(0, body_capacity - body_lines_emitted) + kTrailerLines;
        out.append(static_cast<std::size_t>(pad), '\n');
    }
}

/// Read lines from an open file, splitting embedded form feeds when pagination is enabled.
struct InputStream {
    std::string name;
    coreutils::io::UniqueFile fp;
    bool eof = false;
    bool pending_ff = false;

    /// Read next line; sets `saw_ff` if the line ended with a form feed (`\f`).
    [[nodiscard]] std::expected<bool, std::string> next_line(std::string& line, bool ignore_ff, bool& saw_ff) {
        line.clear();
        saw_ff = false;
        if (eof) return false;

        while (true) {
            const int ch = std::fgetc(fp.get());
            if (ch == EOF) {
                if (std::ferror(fp.get())) {
                    return std::unexpected(coreutils::io::errno_message(errno));
                }
                eof = true;
                return !line.empty();
            }
            if (ch == '\n') {
                return true;
            }
            if (ch == '\f' && !ignore_ff) {
                saw_ff = true;
                return true;
            }
            if (ch == '\f' && ignore_ff) {
                continue;
            }
            line.push_back(static_cast<char>(ch));
        }
    }
};

[[nodiscard]] std::expected<void, std::string>
paginate_single_file(std::string_view path, const Options& opts, bool explicit_name) {
    auto fp = coreutils::io::open_input(path, true);
    if (!fp) return std::unexpected(fp.error());

    InputStream in{std::string(path), std::move(*fp), false, false};

    const std::string date_str = file_date_string(path, opts.date_format);
    const std::string title = opts.custom_header
                                  ? *opts.custom_header
                                  : (explicit_name && path != "-" ? std::string(path) : std::string{});

    const bool no_hdr = opts.omit_header || opts.omit_pagination;
    const int body_capacity = no_hdr ? opts.page_length : std::max(1, opts.page_length - kHeaderLines - kTrailerLines);
    const int logical_rows_per_page = opts.double_space ? std::max(1, body_capacity / 2) : body_capacity;
    const int cols = std::max(1, opts.columns);

    const bool truncate_lines = !opts.join_lines && (opts.explicit_W || (cols > 1 && !opts.custom_sep));
    const int sep_len = static_cast<int>(opts.separator.size());
    const int col_width = (cols > 1)
                              ? std::max(1, (opts.page_width - (cols - 1) * sep_len) / cols)
                              : opts.page_width;

    std::uint64_t page_num = 1;
    std::int64_t line_num = opts.first_line_number;
    std::string out_buf;
    out_buf.reserve(coreutils::io::kBufferSize);

    while (!in.eof) {
        if (opts.last_page && page_num > *opts.last_page) break;

        // Read up to `logical_rows_per_page * cols` lines for this page
        const std::size_t max_lines = static_cast<std::size_t>(logical_rows_per_page) * static_cast<std::size_t>(cols);
        std::vector<std::string> page_lines;
        page_lines.reserve(max_lines);

        std::string raw_line;
        while (page_lines.size() < max_lines) {
            bool saw_ff = false;
            auto got = in.next_line(raw_line, opts.omit_pagination, saw_ff);
            if (!got) return std::unexpected(std::format("{}: {}", path, got.error()));
            if (!*got) break;
            page_lines.push_back(transform_line(raw_line, opts));
            if (saw_ff && cols == 1) break;
        }

        if (page_lines.empty()) break;

        const bool should_print = (page_num >= opts.first_page);

        if (should_print) {
            if (!no_hdr) {
                emit_header(out_buf, opts, date_str, title, page_num);
            }

            const std::size_t total_lines = page_lines.size();
            const std::size_t num_rows = (cols == 1)
                                             ? total_lines
                                             : (opts.across
                                                    ? (total_lines + static_cast<std::size_t>(cols) - 1) / static_cast<std::size_t>(cols)
                                                    : std::min<std::size_t>(static_cast<std::size_t>(logical_rows_per_page), total_lines));

            int emitted_body_lines = 0;
            for (std::size_t r = 0; r < num_rows; ++r) {
                if (opts.indent_margin > 0) {
                    out_buf.append(static_cast<std::size_t>(opts.indent_margin), ' ');
                }

                if (cols == 1) {
                    std::string cell;
                    if (opts.number_lines) {
                        cell = std::format("{:>{}}{}", line_num++, opts.number_digits, opts.number_sep);
                    }
                    cell += page_lines[r];
                    if (truncate_lines) {
                        cell = fit_column(cell, opts.page_width, false, true);
                    }
                    out_buf.append(cell);
                } else {
                    const std::size_t rows_per_col = (total_lines + static_cast<std::size_t>(cols) - 1) / static_cast<std::size_t>(cols);
                    std::string row_str;
                    for (int c = 0; c < cols; ++c) {
                        const std::size_t idx = opts.across
                                                    ? (r * static_cast<std::size_t>(cols) + static_cast<std::size_t>(c))
                                                    : (static_cast<std::size_t>(c) * rows_per_col + r);
                        if (c > 0 && idx < total_lines) {
                            row_str.append(opts.separator);
                        } else if (c > 0 && !opts.custom_sep) {
                            // Keep alignment only if a later column has content
                        }
                        if (idx >= total_lines) continue;

                        std::string cell;
                        if (opts.number_lines) {
                            const std::int64_t ln = line_num + static_cast<std::int64_t>(idx);
                            cell = std::format("{:>{}}{}", ln, opts.number_digits, opts.number_sep);
                        }
                        cell += page_lines[idx];

                        const bool is_last_nonempty = (c + 1 == cols) ||
                                                      (opts.across ? (idx + 1 >= total_lines)
                                                                   : (static_cast<std::size_t>(c + 1) * rows_per_col + r >= total_lines));
                        if (!opts.custom_sep) {
                            cell = fit_column(cell, col_width, !is_last_nonempty, truncate_lines);
                        } else if (truncate_lines) {
                            cell = fit_column(cell, col_width, false, true);
                        }
                        row_str.append(cell);
                    }
                    out_buf.append(row_str);
                }

                out_buf.push_back('\n');
                ++emitted_body_lines;
                if (opts.double_space && emitted_body_lines < body_capacity) {
                    out_buf.push_back('\n');
                    ++emitted_body_lines;
                }
            }

            if (cols > 1 && opts.number_lines) {
                line_num += static_cast<std::int64_t>(total_lines);
            }

            emit_trailer(out_buf, opts, emitted_body_lines, body_capacity);

            if (out_buf.size() >= coreutils::io::kBufferSize) {
                if (auto w = coreutils::io::write_all(stdout, out_buf); !w) {
                    return std::unexpected(std::format("write error: {}", w.error()));
                }
                out_buf.clear();
            }
        } else if (opts.number_lines) {
            line_num += static_cast<std::int64_t>(page_lines.size());
        }

        ++page_num;
    }

    if (!out_buf.empty()) {
        if (auto w = coreutils::io::write_all(stdout, out_buf); !w) {
            return std::unexpected(std::format("write error: {}", w.error()));
        }
    }
    return {};
}

[[nodiscard]] int paginate_merged(const std::vector<std::string>& files, const Options& opts, std::string_view prog) {
    std::vector<InputStream> streams;
    streams.reserve(files.size());
    for (const auto& path : files) {
        auto fp = coreutils::io::open_input(path, true);
        if (!fp) {
            if (!opts.no_file_warnings) {
                coreutils::error_msg(prog, "{}", fp.error());
            }
            return coreutils::exit_code::kFailure;
        }
        streams.push_back(InputStream{path, std::move(*fp), false, false});
    }

    const int cols = static_cast<int>(streams.size());
    const std::string date_str = format_timestamp(std::time(nullptr), opts.date_format);
    const std::string title = opts.custom_header ? *opts.custom_header : std::string{};

    const bool no_hdr = opts.omit_header || opts.omit_pagination;
    const int body_capacity = no_hdr ? opts.page_length : std::max(1, opts.page_length - kHeaderLines - kTrailerLines);
    const int logical_rows_per_page = opts.double_space ? std::max(1, body_capacity / 2) : body_capacity;
    const bool truncate_lines = !opts.join_lines && (opts.explicit_W || !opts.custom_sep);
    const int sep_len = static_cast<int>(opts.separator.size());
    const int num_prefix_w = opts.number_lines ? (opts.number_digits + 1) : 0;
    const int col_width = std::max(1, (opts.page_width - num_prefix_w - (cols - 1) * sep_len) / std::max(1, cols));

    std::uint64_t page_num = 1;
    std::int64_t line_num = opts.first_line_number;
    std::string out_buf;
    out_buf.reserve(coreutils::io::kBufferSize);

    while (true) {
        if (opts.last_page && page_num > *opts.last_page) break;

        std::vector<std::vector<std::string>> rows;
        rows.reserve(static_cast<std::size_t>(logical_rows_per_page));

        for (int r = 0; r < logical_rows_per_page; ++r) {
            std::vector<std::string> cells(static_cast<std::size_t>(cols));
            bool any_data = false;
            for (int c = 0; c < cols; ++c) {
                if (streams[static_cast<std::size_t>(c)].eof) continue;
                std::string raw;
                bool saw_ff = false;
                auto got = streams[static_cast<std::size_t>(c)].next_line(raw, opts.omit_pagination, saw_ff);
                if (!got) {
                    coreutils::error_msg(prog, "{}: {}", streams[static_cast<std::size_t>(c)].name, got.error());
                    return coreutils::exit_code::kFailure;
                }
                if (*got) {
                    cells[static_cast<std::size_t>(c)] = transform_line(raw, opts);
                    any_data = true;
                }
            }
            if (!any_data) break;
            rows.push_back(std::move(cells));
        }

        if (rows.empty()) break;

        const bool should_print = (page_num >= opts.first_page);
        if (should_print) {
            if (!no_hdr) {
                emit_header(out_buf, opts, date_str, title, page_num);
            }
            int emitted_body_lines = 0;
            for (const auto& cells : rows) {
                if (opts.indent_margin > 0) {
                    out_buf.append(static_cast<std::size_t>(opts.indent_margin), ' ');
                }
                if (opts.number_lines) {
                    out_buf += std::format("{:>{}}{}", line_num++, opts.number_digits, opts.number_sep);
                }
                for (int c = 0; c < cols; ++c) {
                    if (c > 0) out_buf.append(opts.separator);
                    const bool is_last = (c + 1 == cols);
                    std::string cell = cells[static_cast<std::size_t>(c)];
                    if (!opts.custom_sep) {
                        cell = fit_column(cell, col_width, !is_last, truncate_lines);
                    } else if (truncate_lines) {
                        cell = fit_column(cell, col_width, false, true);
                    }
                    out_buf.append(cell);
                }
                out_buf.push_back('\n');
                ++emitted_body_lines;
                if (opts.double_space && emitted_body_lines < body_capacity) {
                    out_buf.push_back('\n');
                    ++emitted_body_lines;
                }
            }
            emit_trailer(out_buf, opts, emitted_body_lines, body_capacity);

            if (out_buf.size() >= coreutils::io::kBufferSize) {
                if (auto w = coreutils::io::write_all(stdout, out_buf); !w) {
                    coreutils::error_msg(prog, "write error: {}", w.error());
                    return coreutils::exit_code::kFailure;
                }
                out_buf.clear();
            }
        } else if (opts.number_lines) {
            line_num += static_cast<std::int64_t>(rows.size());
        }

        ++page_num;
    }

    if (!out_buf.empty()) {
        if (auto w = coreutils::io::write_all(stdout, out_buf); !w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return coreutils::exit_code::kFailure;
        }
    }
    return coreutils::exit_code::kSuccess;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    enum OptId : int {
        kHelp = 256,
        kVersion,
        kPages,
        kColumns,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 25> kSpecs = {{
        {'\0', "pages", coreutils::args::ArgRequirement::Required, kPages},
        {'\0', "columns", coreutils::args::ArgRequirement::Required, kColumns},
        {'a', "across", coreutils::args::ArgRequirement::None, 'a'},
        {'c', "show-control-chars", coreutils::args::ArgRequirement::None, 'c'},
        {'d', "double-space", coreutils::args::ArgRequirement::None, 'd'},
        {'D', "date-format", coreutils::args::ArgRequirement::Required, 'D'},
        {'e', "expand-tabs", coreutils::args::ArgRequirement::Optional, 'e'},
        {'f', "form-feed", coreutils::args::ArgRequirement::None, 'f'},
        {'F', "", coreutils::args::ArgRequirement::None, 'f'},
        {'h', "header", coreutils::args::ArgRequirement::Required, 'h'},
        {'i', "output-tabs", coreutils::args::ArgRequirement::Optional, 'i'},
        {'J', "join-lines", coreutils::args::ArgRequirement::None, 'J'},
        {'l', "length", coreutils::args::ArgRequirement::Required, 'l'},
        {'m', "merge", coreutils::args::ArgRequirement::None, 'm'},
        {'n', "number-lines", coreutils::args::ArgRequirement::Optional, 'n'},
        {'N', "first-line-number", coreutils::args::ArgRequirement::Required, 'N'},
        {'o', "indent", coreutils::args::ArgRequirement::Required, 'o'},
        {'r', "no-file-warnings", coreutils::args::ArgRequirement::None, 'r'},
        {'s', "separator", coreutils::args::ArgRequirement::Optional, 's'},
        {'S', "sep-string", coreutils::args::ArgRequirement::Optional, 'S'},
        {'t', "omit-header", coreutils::args::ArgRequirement::None, 't'},
        {'T', "omit-pagination", coreutils::args::ArgRequirement::None, 'T'},
        {'v', "show-nonprinting", coreutils::args::ArgRequirement::None, 'v'},
        {'w', "width", coreutils::args::ArgRequirement::Required, 'w'},
        {'W', "page-width", coreutils::args::ArgRequirement::Required, 'W'},
    }};

    // Include --help and --version as well
    std::vector<coreutils::args::OptionSpec> specs(kSpecs.begin(), kSpecs.end());
    specs.push_back({'\0', "help", coreutils::args::ArgRequirement::None, kHelp});
    specs.push_back({'\0', "version", coreutils::args::ArgRequirement::None, kVersion});

    auto raw_storage = preprocess_args(argc, argv);
    std::vector<std::string_view> raw_views;
    raw_views.reserve(raw_storage.size());
    for (const auto& s : raw_storage) raw_views.emplace_back(s);

    auto parsed = coreutils::args::parse(raw_views, specs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->has_id(kHelp)) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kVersion)) {
        coreutils::print_version("pr");
        return coreutils::exit_code::kSuccess;
    }

    Options opts;
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kPages: {
                const std::string_view v(*opt.value);
                const std::size_t colon = v.find(':');
                const std::string_view p1 = (colon == std::string_view::npos) ? v : v.substr(0, colon);
                auto first = coreutils::parse::parse_uint64(p1);
                if (!first || *first == 0) {
                    coreutils::error_msg(prog, "invalid --pages argument '{}'", v);
                    return coreutils::exit_code::kFailure;
                }
                opts.first_page = *first;
                if (colon != std::string_view::npos) {
                    const std::string_view p2 = v.substr(colon + 1);
                    auto last = coreutils::parse::parse_uint64(p2);
                    if (!last || *last < opts.first_page) {
                        coreutils::error_msg(prog, "invalid --pages argument '{}'", v);
                        return coreutils::exit_code::kFailure;
                    }
                    opts.last_page = *last;
                }
                break;
            }
            case kColumns: {
                auto c = coreutils::parse::parse_uint64(*opt.value);
                if (!c || *c == 0 || *c > 10000) {
                    coreutils::error_msg(prog, "invalid --columns argument '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.columns = static_cast<int>(*c);
                break;
            }
            case 'a': opts.across = true; break;
            case 'c': opts.show_control = true; break;
            case 'd': opts.double_space = true; break;
            case 'D': opts.date_format = *opt.value; break;
            case 'e': {
                opts.expand_tabs = true;
                if (opt.value && !opt.value->empty()) {
                    std::string_view v(*opt.value);
                    if (v[0] < '0' || v[0] > '9') {
                        opts.input_tab_char = v[0];
                        v.remove_prefix(1);
                    }
                    if (!v.empty()) {
                        auto w = coreutils::parse::parse_uint64(v);
                        if (!w || *w == 0) {
                            coreutils::error_msg(prog, "invalid -e argument '{}'", *opt.value);
                            return coreutils::exit_code::kFailure;
                        }
                        opts.input_tab_width = static_cast<int>(*w);
                    }
                }
                break;
            }
            case 'f': opts.form_feed = true; break;
            case 'h': opts.custom_header = *opt.value; break;
            case 'i': break; // Accepted for GNU compatibility
            case 'J': opts.join_lines = true; break;
            case 'l': {
                auto l = coreutils::parse::parse_uint64(*opt.value);
                if (!l || *l == 0 || *l > 1000000) {
                    coreutils::error_msg(prog, "invalid -l argument '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.page_length = static_cast<int>(*l);
                if (opts.page_length <= kHeaderLines + kTrailerLines) {
                    opts.omit_header = true;
                }
                break;
            }
            case 'm': opts.merge_files = true; break;
            case 'n': {
                opts.number_lines = true;
                if (opt.value && !opt.value->empty()) {
                    std::string_view v(*opt.value);
                    if (v[0] < '0' || v[0] > '9') {
                        opts.number_sep = v[0];
                        v.remove_prefix(1);
                    }
                    if (!v.empty()) {
                        auto d = coreutils::parse::parse_uint64(v);
                        if (!d || *d == 0 || *d > 100) {
                            coreutils::error_msg(prog, "invalid -n argument '{}'", *opt.value);
                            return coreutils::exit_code::kFailure;
                        }
                        opts.number_digits = static_cast<int>(*d);
                    }
                }
                break;
            }
            case 'N': {
                auto n = coreutils::parse::parse_int64(*opt.value);
                if (!n) {
                    coreutils::error_msg(prog, "invalid -N argument '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.first_line_number = *n;
                break;
            }
            case 'o': {
                auto m = coreutils::parse::parse_uint64(*opt.value);
                if (!m || *m > 10000) {
                    coreutils::error_msg(prog, "invalid -o argument '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.indent_margin = static_cast<int>(*m);
                break;
            }
            case 'r': opts.no_file_warnings = true; break;
            case 's': {
                opts.custom_sep = true;
                opts.separator = (opt.value && !opt.value->empty()) ? opt.value->substr(0, 1) : "\t";
                break;
            }
            case 'S': {
                opts.custom_sep = true;
                opts.separator = opt.value ? *opt.value : std::string{};
                break;
            }
            case 't': opts.omit_header = true; break;
            case 'T':
                opts.omit_header = true;
                opts.omit_pagination = true;
                break;
            case 'v': opts.show_nonprinting = true; break;
            case 'w': {
                auto w = coreutils::parse::parse_uint64(*opt.value);
                if (!w || *w == 0 || *w > 100000) {
                    coreutils::error_msg(prog, "invalid -w argument '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.page_width = static_cast<int>(*w);
                opts.explicit_w = true;
                break;
            }
            case 'W': {
                auto w = coreutils::parse::parse_uint64(*opt.value);
                if (!w || *w == 0 || *w > 100000) {
                    coreutils::error_msg(prog, "invalid -W argument '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.page_width = static_cast<int>(*w);
                opts.explicit_W = true;
                break;
            }
            default: break;
        }
    }

    if (opts.merge_files && opts.columns > 1) {
        coreutils::error_msg(prog, "cannot specify number of columns when printing in parallel");
        return coreutils::exit_code::kFailure;
    }

    std::vector<std::string> files = parsed->operands;
    const bool explicit_names = !files.empty();
    if (files.empty()) {
        files.emplace_back("-");
    }

    if (opts.merge_files) {
        return paginate_merged(files, opts, prog);
    }

    int exit_status = coreutils::exit_code::kSuccess;
    for (const auto& path : files) {
        if (auto res = paginate_single_file(path, opts, explicit_names); !res) {
            if (!opts.no_file_warnings) {
                coreutils::error_msg(prog, "{}", res.error());
            }
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
