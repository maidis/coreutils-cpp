// nl — number lines of files.
//
// Key C++26 & design highlights:
// - Full POSIX/GNU logical-page section state machine (header `\:\:\:`,
//   body `\:\:`, footer `\:`) with configurable `-d/--section-delimiter`.
// - Supports all numbering styles (`a`, `t`, `n`, `pBRE`) independently for
//   header (`-h`), body (`-b`), and footer (`-f`), plus `-i`, `-l`, `-n`
//   (`ln`/`rn`/`rz`), `-p`, `-s`, `-v`, and `-w`.
// - Uses `std::format`, `std::expected`, `std::regex` (POSIX BRE mode for `pBRE`),
//   and 64 KiB output buffering for high throughput.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <format>
#include <optional>
#include <print>
#include <regex>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kUtilName = "nl";

enum OptId : int {
    kHelp = 1000,
    kVersion,
};

enum class StyleKind {
    All,       // a
    NonEmpty,  // t
    None,      // n
    Regex,     // pBRE
};

struct NumberStyle {
    StyleKind kind = StyleKind::NonEmpty;
    std::optional<std::regex> pattern;
};

enum class NumberFormat {
    LeftNoZeros,   // ln
    RightNoZeros,  // rn
    RightZeros,    // rz
};

enum class Section {
    Header,
    Body,
    Footer,
};

struct NlOptions {
    NumberStyle body_style{.kind = StyleKind::NonEmpty, .pattern = std::nullopt};
    NumberStyle header_style{.kind = StyleKind::None, .pattern = std::nullopt};
    NumberStyle footer_style{.kind = StyleKind::None, .pattern = std::nullopt};
    std::string section_delim = "\\:";
    std::int64_t line_increment = 1;
    std::int64_t join_blank_lines = 1;
    NumberFormat format = NumberFormat::RightNoZeros;
    bool no_renumber = false;
    std::string separator = "\t";
    std::int64_t starting_line = 1;
    int width = 6;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Write each FILE to standard output, with line numbers added.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -b, --body-numbering=STYLE      use STYLE for numbering body lines");
    std::println("  -d, --section-delimiter=CC      use CC for logical page delimiters");
    std::println("  -f, --footer-numbering=STYLE    use STYLE for numbering footer lines");
    std::println("  -h, --header-numbering=STYLE    use STYLE for numbering header lines");
    std::println("  -i, --line-increment=NUMBER     line number increment at each line");
    std::println("  -l, --join-blank-lines=NUMBER   group of NUMBER empty lines counted as one");
    std::println("  -n, --number-format=FORMAT      insert line numbers according to FORMAT");
    std::println("  -p, --no-renumber               do not reset line numbers for each section");
    std::println("  -s, --number-separator=STRING   add STRING after (possible) line number");
    std::println("  -v, --starting-line-number=NUMBER  first line number for each section");
    std::println("  -w, --number-width=NUMBER       use NUMBER columns for line numbers");
    std::println("      --help                      display this help and exit");
    std::println("      --version                   output version information and exit");
    std::println("");
    std::println("STYLE is one of: a (all), t (nonempty), n (none), pBRE (matching regex BRE).");
    std::println("FORMAT is one of: ln (left justified), rn (right justified), rz (leading zeros).");
}

std::expected<NumberStyle, std::string> parse_style(std::string_view s) {
    if (s == "a") return NumberStyle{.kind = StyleKind::All, .pattern = std::nullopt};
    if (s == "t") return NumberStyle{.kind = StyleKind::NonEmpty, .pattern = std::nullopt};
    if (s == "n") return NumberStyle{.kind = StyleKind::None, .pattern = std::nullopt};
    if (s.size() >= 1 && s[0] == 'p') {
        const std::string pat(s.substr(1));
        try {
            return NumberStyle{
                .kind = StyleKind::Regex,
                .pattern = std::regex(pat, std::regex::basic),
            };
        } catch (const std::regex_error& e) {
            return std::unexpected(std::format("invalid regular expression '{}': {}", pat, e.what()));
        }
    }
    return std::unexpected(std::format("invalid line numbering style: '{}'", s));
}

std::expected<NumberFormat, std::string> parse_format(std::string_view s) {
    if (s == "ln") return NumberFormat::LeftNoZeros;
    if (s == "rn") return NumberFormat::RightNoZeros;
    if (s == "rz") return NumberFormat::RightZeros;
    return std::unexpected(std::format("invalid line numbering format: '{}'", s));
}

struct NlState {
    Section section = Section::Body;
    std::int64_t line_no = 1;
    std::int64_t blank_lines = 0;
};

void append_formatted_number(std::string& out, std::int64_t num, const NlOptions& opts) {
    switch (opts.format) {
        case NumberFormat::LeftNoZeros:
            std::format_to(std::back_inserter(out), "{:<{}}", num, opts.width);
            break;
        case NumberFormat::RightNoZeros:
            std::format_to(std::back_inserter(out), "{:>{}}", num, opts.width);
            break;
        case NumberFormat::RightZeros:
            std::format_to(std::back_inserter(out), "{:0{}}", num, opts.width);
            break;
    }
    out.append(opts.separator);
}

bool process_file(std::FILE* fp,
                  std::string_view prog,
                  std::string_view path,
                  const NlOptions& opts,
                  NlState& state) {
    const std::string header_marker = opts.section_delim + opts.section_delim + opts.section_delim;
    const std::string body_marker = opts.section_delim + opts.section_delim;
    const std::string footer_marker = opts.section_delim;
    const std::string blank_prefix(static_cast<std::size_t>(opts.width) + opts.separator.size(), ' ');

    std::string line;
    std::string out_buf;
    out_buf.reserve(coreutils::io::kBufferSize + 1024);

    auto flush_out = [&]() -> bool {
        if (out_buf.empty()) return true;
        auto w = coreutils::io::write_all(stdout, out_buf);
        out_buf.clear();
        if (!w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return false;
        }
        return true;
    };

    while (true) {
        auto rec = coreutils::io::read_record(fp, line, '\n');
        if (!rec) {
            (void)flush_out();
            coreutils::error_msg(prog, "{}: {}", path, rec.error());
            return false;
        }
        if (!*rec) break;

        const bool has_nl = !line.empty() && line.back() == '\n';
        const std::string_view body = has_nl ? std::string_view(line.data(), line.size() - 1) : std::string_view(line);

        // Check for logical page section delimiters
        if (!opts.section_delim.empty()) {
            if (body == header_marker) {
                state.section = Section::Header;
                if (!opts.no_renumber) state.line_no = opts.starting_line;
                state.blank_lines = 0;
                out_buf.push_back('\n');
                continue;
            }
            if (body == body_marker) {
                state.section = Section::Body;
                if (!opts.no_renumber) state.line_no = opts.starting_line;
                state.blank_lines = 0;
                out_buf.push_back('\n');
                continue;
            }
            if (body == footer_marker) {
                state.section = Section::Footer;
                if (!opts.no_renumber) state.line_no = opts.starting_line;
                state.blank_lines = 0;
                out_buf.push_back('\n');
                continue;
            }
        }

        const NumberStyle& style = (state.section == Section::Header)
                                       ? opts.header_style
                                       : (state.section == Section::Footer ? opts.footer_style : opts.body_style);

        bool should_number = false;
        switch (style.kind) {
            case StyleKind::All:
                if (body.empty()) {
                    ++state.blank_lines;
                    if (state.blank_lines == opts.join_blank_lines) {
                        state.blank_lines = 0;
                        should_number = true;
                    }
                } else {
                    state.blank_lines = 0;
                    should_number = true;
                }
                break;
            case StyleKind::NonEmpty:
                should_number = !body.empty();
                break;
            case StyleKind::None:
                should_number = false;
                break;
            case StyleKind::Regex:
                should_number = style.pattern && std::regex_search(body.begin(), body.end(), *style.pattern);
                break;
        }

        if (should_number) {
            append_formatted_number(out_buf, state.line_no, opts);
            state.line_no += opts.line_increment;
        } else {
            out_buf.append(blank_prefix);
        }

        out_buf.append(line);
        if (out_buf.size() >= coreutils::io::kBufferSize) {
            if (!flush_out()) return false;
        }
    }

    return flush_out();
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, kUtilName);

    constexpr std::array specs = {
        coreutils::args::OptionSpec{'b', "body-numbering", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'d', "section-delimiter", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'f', "footer-numbering", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'h', "header-numbering", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'i', "line-increment", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'l', "join-blank-lines", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'n', "number-format", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'p', "no-renumber", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'s', "number-separator", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'v', "starting-line-number", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'w', "number-width", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        coreutils::args::OptionSpec{'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, specs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    NlOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kVersion:
                coreutils::print_version(kUtilName);
                return coreutils::exit_code::kSuccess;
            case 'b': {
                auto st = parse_style(*opt.value);
                if (!st) {
                    coreutils::error_msg(prog, "{}", st.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.body_style = std::move(*st);
                break;
            }
            case 'h': {
                auto st = parse_style(*opt.value);
                if (!st) {
                    coreutils::error_msg(prog, "{}", st.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.header_style = std::move(*st);
                break;
            }
            case 'f': {
                auto st = parse_style(*opt.value);
                if (!st) {
                    coreutils::error_msg(prog, "{}", st.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.footer_style = std::move(*st);
                break;
            }
            case 'd': {
                const std::string_view d = *opt.value;
                if (d.size() == 1) {
                    opts.section_delim = std::string(1, d[0]) + ":";
                } else {
                    opts.section_delim = std::string(d);
                }
                break;
            }
            case 'i': {
                auto val = coreutils::parse::parse_int64(*opt.value);
                if (!val) {
                    coreutils::error_msg(prog, "invalid line number increment: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.line_increment = *val;
                break;
            }
            case 'l': {
                auto val = coreutils::parse::parse_int64(*opt.value);
                if (!val || *val < 1) {
                    coreutils::error_msg(prog, "invalid line number of blank lines: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.join_blank_lines = *val;
                break;
            }
            case 'n': {
                auto fmt = parse_format(*opt.value);
                if (!fmt) {
                    coreutils::error_msg(prog, "{}", fmt.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.format = *fmt;
                break;
            }
            case 'p':
                opts.no_renumber = true;
                break;
            case 's':
                opts.separator = *opt.value;
                break;
            case 'v': {
                auto val = coreutils::parse::parse_int64(*opt.value);
                if (!val) {
                    coreutils::error_msg(prog, "invalid starting line number: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.starting_line = *val;
                break;
            }
            case 'w': {
                auto val = coreutils::parse::parse_int64(*opt.value);
                if (!val || *val < 1 || *val > 1000000) {
                    coreutils::error_msg(prog, "invalid line number field width: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.width = static_cast<int>(*val);
                break;
            }
            default:
                break;
        }
    }

    std::vector<std::string> files = std::move(parsed->operands);
    if (files.empty()) {
        files.emplace_back("-");
    }

    NlState state{};
    state.line_no = opts.starting_line;
    int status = coreutils::exit_code::kSuccess;

    for (const auto& file : files) {
        if (file != "-" && coreutils::io::is_directory_path(file)) {
            coreutils::error_msg(prog, "{}: Is a directory", file);
            status = coreutils::exit_code::kFailure;
            continue;
        }

        auto fp = coreutils::io::open_input(file, false);
        if (!fp) {
            coreutils::error_msg(prog, "{}", fp.error());
            status = coreutils::exit_code::kFailure;
            continue;
        }

        if (!process_file(fp->get(), prog, file, opts, state)) {
            status = coreutils::exit_code::kFailure;
        }
    }

    if (std::fflush(stdout) != 0) {
        coreutils::error_msg(prog, "write error: {}", coreutils::io::errno_message(errno));
        return coreutils::exit_code::kFailure;
    }

    return status;
}
