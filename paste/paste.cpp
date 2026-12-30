/**
 * @file paste.cpp
 * @brief Modern C++26 implementation of GNU `paste` (merge lines of files).
 *
 * Key C++26 & Systems Concepts Demonstrated:
 *  - Parallel multi-stream merging with proper shared `stdin` semantics when multiple `-` operands
 *    are supplied (each `-` pulls the next sequential record from `stdin`).
 *  - Serial mode (`-s`) joining all records of each file sequentially.
 *  - Full GNU delimiter escape decoding (`\n`, `\t`, `\\`, and `\0` meaning empty string, not NUL byte)
 *    with cyclic rotation across columns.
 *  - NUL-delimited record mode (`-z/--zero-terminated`) and 64 KiB output buffering.
 *
 * Algorithm Design:
 *  Delimiter specifications are decoded once into `std::vector<std::optional<char>>` where `std::nullopt`
 *  represents `\0` (emit zero bytes). In parallel mode, each operand maintains an open stream handle
 *  (sharing `stdin` without double-closing) and an EOF flag; each row reads one record per active slot
 *  and flushes only when at least one slot yields data.
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cstdio>
#include <expected>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "paste";

/// An element in the delimiter list: `std::nullopt` represents `\0` (empty delimiter).
using DelimAtom = std::optional<char>;

struct Options {
    std::vector<DelimAtom> delims = {'\t'};
    bool serial = false;
    bool zero_terminated = false;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Write lines consisting of the sequentially corresponding lines from");
    std::println("each FILE, separated by TABs, to standard output.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -d, --delimiters=LIST   reuse characters from LIST instead of TABs");
    std::println("  -s, --serial            paste one file at a time instead of in parallel");
    std::println("  -z, --zero-terminated   line delimiter is NUL, not newline");
    std::println("      --help              display this help and exit");
    std::println("      --version           output version information and exit");
}

[[nodiscard]] std::expected<std::vector<DelimAtom>, std::string>
parse_delimiters(std::string_view spec) {
    std::vector<DelimAtom> out;
    if (spec.empty()) {
        out.push_back(std::nullopt);
        return out;
    }

    for (std::size_t i = 0; i < spec.size(); ++i) {
        if (spec[i] != '\\') {
            out.push_back(spec[i]);
            continue;
        }
        if (i + 1 >= spec.size()) {
            return std::unexpected(std::format("delimiter list ends with an unescaped backslash: {}", spec));
        }
        const char next = spec[++i];
        switch (next) {
            case '0': out.push_back(std::nullopt); break; // Empty string (no delimiter)
            case 'n': out.push_back('\n'); break;
            case 't': out.push_back('\t'); break;
            case '\\': out.push_back('\\'); break;
            default: out.push_back(next); break;
        }
    }
    return out;
}

[[nodiscard]] int paste_parallel(const std::vector<std::string>& files, const Options& opts, std::string_view prog) {
    struct Slot {
        std::string name;
        coreutils::io::UniqueFile file;
        bool is_stdin = false;
        bool eof = false;
    };

    std::vector<Slot> slots;
    slots.reserve(files.size());
    for (const auto& path : files) {
        auto fp = coreutils::io::open_input(path, true);
        if (!fp) {
            coreutils::error_msg(prog, "{}", fp.error());
            return coreutils::exit_code::kFailure;
        }
        slots.push_back(Slot{
            .name = path,
            .file = std::move(*fp),
            .is_stdin = (path == "-"),
            .eof = false,
        });
    }

    const char line_delim = opts.zero_terminated ? '\0' : '\n';
    std::vector<std::string> row(slots.size());
    std::string out_buf;
    out_buf.reserve(coreutils::io::kBufferSize);
    bool stdin_eof = false;

    while (true) {
        bool any_data = false;
        for (std::size_t i = 0; i < slots.size(); ++i) {
            row[i].clear();
            if (slots[i].eof || (slots[i].is_stdin && stdin_eof)) {
                slots[i].eof = true;
                continue;
            }
            auto has = coreutils::io::read_record(slots[i].file.get(), row[i], line_delim);
            if (!has) {
                coreutils::error_msg(prog, "{}: {}", slots[i].name, has.error());
                return coreutils::exit_code::kFailure;
            }
            if (!*has) {
                slots[i].eof = true;
                if (slots[i].is_stdin) stdin_eof = true;
                continue;
            }
            if (!row[i].empty() && row[i].back() == line_delim) {
                row[i].pop_back();
            }
            any_data = true;
        }

        if (!any_data) break;

        for (std::size_t i = 0; i < slots.size(); ++i) {
            if (i > 0) {
                const DelimAtom d = opts.delims[(i - 1) % opts.delims.size()];
                if (d.has_value()) {
                    out_buf.push_back(*d);
                }
            }
            out_buf.append(row[i]);
        }
        out_buf.push_back(line_delim);

        if (out_buf.size() >= coreutils::io::kBufferSize) {
            if (auto w = coreutils::io::write_all(stdout, out_buf); !w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return coreutils::exit_code::kFailure;
            }
            out_buf.clear();
        }
    }

    if (!out_buf.empty()) {
        if (auto w = coreutils::io::write_all(stdout, out_buf); !w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return coreutils::exit_code::kFailure;
        }
    }

    return coreutils::exit_code::kSuccess;
}

[[nodiscard]] int paste_serial(const std::vector<std::string>& files, const Options& opts, std::string_view prog) {
    const char line_delim = opts.zero_terminated ? '\0' : '\n';
    std::string record;
    std::string out_buf;
    out_buf.reserve(coreutils::io::kBufferSize);
    int exit_status = coreutils::exit_code::kSuccess;

    for (const auto& path : files) {
        auto fp = coreutils::io::open_input(path, true);
        if (!fp) {
            coreutils::error_msg(prog, "{}", fp.error());
            exit_status = coreutils::exit_code::kFailure;
            continue;
        }

        std::size_t delim_idx = 0;
        bool first = true;
        bool read_err = false;
        while (true) {
            auto has = coreutils::io::read_record(fp->get(), record, line_delim);
            if (!has) {
                coreutils::error_msg(prog, "{}: {}", path, has.error());
                exit_status = coreutils::exit_code::kFailure;
                read_err = true;
                break;
            }
            if (!*has) break;

            if (!record.empty() && record.back() == line_delim) {
                record.pop_back();
            }

            if (!first) {
                const DelimAtom d = opts.delims[delim_idx % opts.delims.size()];
                ++delim_idx;
                if (d.has_value()) {
                    out_buf.push_back(*d);
                }
            }
            out_buf.append(record);
            first = false;

            if (out_buf.size() >= coreutils::io::kBufferSize) {
                if (auto w = coreutils::io::write_all(stdout, out_buf); !w) {
                    coreutils::error_msg(prog, "write error: {}", w.error());
                    return coreutils::exit_code::kFailure;
                }
                out_buf.clear();
            }
        }

        if (!read_err) {
            out_buf.push_back(line_delim);
        }
    }

    if (!out_buf.empty()) {
        if (auto w = coreutils::io::write_all(stdout, out_buf); !w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    enum OptId : int {
        kHelp = 256,
        kVersion,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 5> kSpecs = {{
        {'d', "delimiters", coreutils::args::ArgRequirement::Required, 'd'},
        {'s', "serial", coreutils::args::ArgRequirement::None, 's'},
        {'z', "zero-terminated", coreutils::args::ArgRequirement::None, 'z'},
        {'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        {'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    }};

    auto parsed = coreutils::args::parse(argc, argv, kSpecs);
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
        coreutils::print_version("paste");
        return coreutils::exit_code::kSuccess;
    }

    Options opts;
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'd': {
                auto d = parse_delimiters(*opt.value);
                if (!d) {
                    coreutils::error_msg(prog, "{}", d.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.delims = std::move(*d);
                break;
            }
            case 's':
                opts.serial = true;
                break;
            case 'z':
                opts.zero_terminated = true;
                break;
            default:
                break;
        }
    }

    std::vector<std::string> files = parsed->operands;
    if (files.empty()) {
        files.emplace_back("-");
    }

    return opts.serial ? paste_serial(files, opts, prog) : paste_parallel(files, opts, prog);
}
