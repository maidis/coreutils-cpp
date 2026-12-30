/**
 * @file unexpand.cpp
 * @brief Modern C++26 implementation of GNU `unexpand` (convert spaces to tabs).
 *
 * Key C++26 & Systems Concepts Demonstrated:
 *  - Full GNU tab-stop parser (`-t N`, `-t LIST`, `/N`, `+N`, plus legacy `-LIST`) matching `expand`.
 *  - GNU flag interaction semantics: `-t` implicitly enables `-a/--all` unless `--first-only` is given.
 *  - Exact GNU single-space deferral rule: a single space landing on a tab stop is preserved as `' '`
 *    if followed by a non-blank, but converted to `'\t'` if followed by another blank (`' '` or `'\t'`).
 *  - High-throughput 64 KiB streaming I/O with column and backspace tracking.
 *
 * Algorithm Design:
 *  As spaces arrive in converting mode, we track `pending_spaces` and a boolean
 *  `deferred_tab_stop_space` for a lone space reaching a tab stop. Any subsequent blank immediately
 *  promotes that deferred space into a tab; any non-blank flushes it back as a literal space.
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "unexpand";

struct TabStops {
    std::uint64_t uniform_size = 8;
    std::vector<std::uint64_t> stops;
    std::uint64_t extend_size = 0;
    std::uint64_t increment_size = 0;

    /// Returns the next tab stop strictly greater than `col`, or `std::nullopt` if past all stops.
    [[nodiscard]] std::optional<std::uint64_t> next_stop(std::uint64_t col) const noexcept {
        if (stops.empty()) {
            const std::uint64_t step = uniform_size == 0 ? 8 : uniform_size;
            return col + (step - (col % step));
        }
        auto it = std::ranges::upper_bound(stops, col);
        if (it != stops.end()) {
            return *it;
        }
        if (extend_size > 0) {
            return col + (extend_size - (col % extend_size));
        }
        if (increment_size > 0) {
            const std::uint64_t base = stops.back();
            const std::uint64_t delta = col - base;
            return col + (increment_size - (delta % increment_size));
        }
        return std::nullopt;
    }

    /// Returns true if `col` (> 0) lands exactly on a tab stop.
    [[nodiscard]] bool is_tab_stop(std::uint64_t col) const noexcept {
        if (col == 0) return false;
        if (stops.empty()) {
            const std::uint64_t step = uniform_size == 0 ? 8 : uniform_size;
            return (col % step) == 0;
        }
        if (col <= stops.back()) {
            return std::ranges::binary_search(stops, col);
        }
        if (extend_size > 0) {
            return (col % extend_size) == 0;
        }
        if (increment_size > 0) {
            return ((col - stops.back()) % increment_size) == 0;
        }
        return false;
    }
};

struct Options {
    bool convert_all = false;
    bool first_only = false;
    bool tabs_specified = false;
    TabStops tabs;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Convert blanks in each FILE to tabs, writing to standard output.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -a, --all        convert all blanks, instead of just initial blanks");
    std::println("      --first-only convert only leading sequences of blanks (overrides -a)");
    std::println("  -t, --tabs=N     have tabs N characters apart instead of 8 (enables -a)");
    std::println("  -t, --tabs=LIST  use comma separated list of tab positions (enables -a)");
    std::println("                     The last specified position can be prefixed with '/'");
    std::println("                     to specify a tab size to use after the last");
    std::println("                     explicitly specified tab stop.  Also a prefix of '+'");
    std::println("                     can be used to align remaining tab stops relative to");
    std::println("                     the last specified tab stop instead of the first column");
    std::println("      --help       display this help and exit");
    std::println("      --version    output version information and exit");
}

[[nodiscard]] std::expected<TabStops, std::string> parse_tab_list(std::string_view spec) {
    TabStops ts;
    ts.uniform_size = 0;

    std::size_t pos = 0;
    std::vector<std::string_view> tokens;
    while (pos < spec.size()) {
        while (pos < spec.size() && (spec[pos] == ',' || spec[pos] == ' ' || spec[pos] == '\t')) {
            ++pos;
        }
        if (pos >= spec.size()) break;
        std::size_t end = pos;
        while (end < spec.size() && spec[end] != ',' && spec[end] != ' ' && spec[end] != '\t') {
            ++end;
        }
        tokens.push_back(spec.substr(pos, end - pos));
        pos = end;
    }

    if (tokens.empty()) {
        return std::unexpected("tab size cannot be 0");
    }

    for (std::size_t i = 0; i < tokens.size(); ++i) {
        std::string_view tok = tokens[i];
        char prefix = '\0';
        if (tok[0] == '/' || tok[0] == '+') {
            prefix = tok[0];
            tok.remove_prefix(1);
            if (i + 1 < tokens.size()) {
                return std::unexpected(std::format("'{}' specifier only allowed with the last value", prefix));
            }
        }

        auto val = coreutils::parse::parse_uint64(tok);
        if (!val) {
            return std::unexpected(std::format("tab size contains invalid character(s): '{}'", tokens[i]));
        }
        if (*val == 0) {
            return std::unexpected("tab size cannot be 0");
        }

        if (prefix == '/') {
            if (ts.stops.empty()) ts.uniform_size = *val;
            else ts.extend_size = *val;
        } else if (prefix == '+') {
            if (ts.stops.empty()) ts.uniform_size = *val;
            else ts.increment_size = *val;
        } else {
            if (!ts.stops.empty() && *val <= ts.stops.back()) {
                return std::unexpected("tab sizes must be ascending");
            }
            ts.stops.push_back(*val);
        }
    }

    if (ts.stops.size() == 1 && ts.extend_size == 0 && ts.increment_size == 0) {
        ts.uniform_size = ts.stops[0];
        ts.stops.clear();
    } else if (ts.stops.empty() && ts.uniform_size == 0) {
        ts.uniform_size = 8;
    }

    return ts;
}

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
        if (arg.size() >= 2 && arg[0] == '-' && arg[1] >= '0' && arg[1] <= '9') {
            out.push_back("-t" + std::string(arg.substr(1)));
            continue;
        }
        out.emplace_back(arg);
    }
    return out;
}

[[nodiscard]] std::expected<void, std::string> unexpand_file(std::string_view path, const Options& opts) {
    auto fp = coreutils::io::open_input(path, true);
    if (!fp) return std::unexpected(fp.error());

    std::array<char, coreutils::io::kBufferSize> in_buf{};
    std::string out_buf;
    out_buf.reserve(coreutils::io::kBufferSize + 256);

    std::uint64_t col = 0;
    std::size_t pending_spaces = 0;
    bool deferred_tab_stop_space = false;
    bool convert = true;

    auto flush_pending = [&]() {
        if (deferred_tab_stop_space) {
            out_buf.push_back(' ');
            deferred_tab_stop_space = false;
        }
        if (pending_spaces > 0) {
            out_buf.append(pending_spaces, ' ');
            pending_spaces = 0;
        }
    };

    while (true) {
        const std::size_t n = std::fread(in_buf.data(), 1, in_buf.size(), fp->get());
        for (std::size_t i = 0; i < n; ++i) {
            const char c = in_buf[i];

            if (c == '\n') {
                flush_pending();
                out_buf.push_back('\n');
                col = 0;
                convert = true;
            } else if (convert && (c == ' ' || c == '\t')) {
                auto next_opt = opts.tabs.next_stop(col);
                if (!next_opt) {
                    // Past the last explicit tab stop with no extension: stop converting this line
                    flush_pending();
                    convert = false;
                    out_buf.push_back(c);
                    ++col;
                } else if (c == ' ') {
                    if (deferred_tab_stop_space) {
                        out_buf.push_back('\t');
                        deferred_tab_stop_space = false;
                    }
                    ++col;
                    ++pending_spaces;
                    if (opts.tabs.is_tab_stop(col)) {
                        if (pending_spaces > 1) {
                            out_buf.push_back('\t');
                            pending_spaces = 0;
                        } else {
                            // Single space reaching a tab stop: defer until next char is known
                            pending_spaces = 0;
                            deferred_tab_stop_space = true;
                        }
                    }
                } else {
                    // c == '\t'
                    if (deferred_tab_stop_space) {
                        out_buf.push_back('\t');
                        deferred_tab_stop_space = false;
                    }
                    pending_spaces = 0; // Spaces immediately preceding a tab are absorbed
                    col = *next_opt;
                    out_buf.push_back('\t');
                }
            } else {
                flush_pending();
                out_buf.push_back(c);
                if (c == '\b') {
                    if (col > 0) --col;
                } else {
                    ++col;
                }
                if (!opts.convert_all) {
                    convert = false;
                }
            }

            if (out_buf.size() >= coreutils::io::kBufferSize) {
                if (auto w = coreutils::io::write_all(stdout, out_buf); !w) {
                    return std::unexpected(std::format("write error: {}", w.error()));
                }
                out_buf.clear();
            }
        }

        if (n < in_buf.size()) {
            if (std::ferror(fp->get())) {
                return std::unexpected(std::format("{}: {}", path, coreutils::io::errno_message(errno)));
            }
            break;
        }
    }

    flush_pending();
    if (!out_buf.empty()) {
        if (auto w = coreutils::io::write_all(stdout, out_buf); !w) {
            return std::unexpected(std::format("write error: {}", w.error()));
        }
    }
    return {};
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    enum OptId : int {
        kHelp = 256,
        kVersion,
        kFirstOnly,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 5> kSpecs = {{
        {'a', "all", coreutils::args::ArgRequirement::None, 'a'},
        {'\0', "first-only", coreutils::args::ArgRequirement::None, kFirstOnly},
        {'t', "tabs", coreutils::args::ArgRequirement::Required, 't'},
        {'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        {'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    }};

    auto raw_storage = preprocess_args(argc, argv);
    std::vector<std::string_view> raw_views;
    raw_views.reserve(raw_storage.size());
    for (const auto& s : raw_storage) raw_views.emplace_back(s);

    auto parsed = coreutils::args::parse(raw_views, kSpecs);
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
        coreutils::print_version("unexpand");
        return coreutils::exit_code::kSuccess;
    }

    Options opts;
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'a':
                opts.convert_all = true;
                break;
            case kFirstOnly:
                opts.first_only = true;
                break;
            case 't': {
                auto ts = parse_tab_list(*opt.value);
                if (!ts) {
                    coreutils::error_msg(prog, "{}", ts.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.tabs = std::move(*ts);
                opts.tabs_specified = true;
                break;
            }
            default:
                break;
        }
    }

    // GNU rule: -t enables -a unless --first-only is specified; --first-only overrides -a.
    if (opts.first_only) {
        opts.convert_all = false;
    } else if (opts.tabs_specified) {
        opts.convert_all = true;
    }

    std::vector<std::string> files = parsed->operands;
    if (files.empty()) {
        files.emplace_back("-");
    }

    int exit_status = coreutils::exit_code::kSuccess;
    for (const auto& path : files) {
        if (auto res = unexpand_file(path, opts); !res) {
            coreutils::error_msg(prog, "{}", res.error());
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
