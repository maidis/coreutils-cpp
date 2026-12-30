// tac — concatenate and print files in reverse.
//
// Key C++26 & design highlights:
// - Uses `coreutils::args::parse` and `coreutils::io` for cross-platform binary I/O.
// - Zero-copy backward record slicing for literal separators (`-s`, default `\n`,
//   and NUL when `-s ""`), supporting both default (separator-after) and `-b`
//   (separator-before) modes matching GNU tac semantics.
// - Supports `-r/--regex` via `std::regex` with graceful error diagnostics.
// - Batches writes in a 64 KiB output buffer to minimize syscalls.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <print>
#include <regex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view kUtilName = "tac";

enum OptId : int {
    kHelp = 1000,
    kVersion,
};

struct TacOptions {
    bool before = false;
    bool use_regex = false;
    std::string separator = "\n";
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Write each FILE to standard output, last line first.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -b, --before             attach the separator before instead of after");
    std::println("  -r, --regex              interpret the separator as a regular expression");
    std::println("  -s, --separator=STRING   use STRING as the separator instead of newline");
    std::println("      --help               display this help and exit");
    std::println("      --version            output version information and exit");
}

class BufferedWriter {
public:
    explicit BufferedWriter(std::string_view prog) : prog_(prog) {
        buf_.reserve(coreutils::io::kBufferSize + 4096);
    }

    bool write(std::string_view data) {
        if (data.empty()) return true;
        if (data.size() >= coreutils::io::kBufferSize) {
            if (!flush()) return false;
            auto w = coreutils::io::write_all(stdout, data);
            if (!w) {
                coreutils::error_msg(prog_, "write error: {}", w.error());
                return false;
            }
            return true;
        }
        buf_.append(data);
        if (buf_.size() >= coreutils::io::kBufferSize) {
            return flush();
        }
        return true;
    }

    bool flush() {
        if (buf_.empty()) return true;
        auto w = coreutils::io::write_all(stdout, buf_);
        buf_.clear();
        if (!w) {
            coreutils::error_msg(prog_, "write error: {}", w.error());
            return false;
        }
        return true;
    }

private:
    std::string_view prog_;
    std::string buf_;
};

bool tac_literal(std::string_view data, std::string_view sep, bool before, BufferedWriter& writer) {
    if (data.empty()) return true;

    const std::string nul_sep(1, '\0');
    const std::string_view needle = sep.empty() ? std::string_view(nul_sep) : sep;
    const std::size_t sep_len = needle.size();

    auto find_last_before = [&](std::size_t limit) -> std::size_t {
        if (limit < sep_len) return std::string_view::npos;
        return data.substr(0, limit).rfind(needle);
    };

    if (!before) {
        std::size_t past_end = data.size();
        std::size_t search_limit = data.size();

        // Trailing separator belongs to the last record.
        if (search_limit >= sep_len && data.substr(search_limit - sep_len, sep_len) == needle) {
            search_limit -= sep_len;
        }

        while (true) {
            const std::size_t pos = find_last_before(search_limit);
            if (pos == std::string_view::npos) {
                return writer.write(data.substr(0, past_end));
            }
            const std::size_t rec_start = pos + sep_len;
            if (!writer.write(data.substr(rec_start, past_end - rec_start))) {
                return false;
            }
            past_end = rec_start;
            search_limit = pos;
        }
    } else {
        std::size_t past_end = data.size();
        std::size_t search_limit = data.size();

        while (past_end > 0) {
            const std::size_t pos = find_last_before(search_limit);
            if (pos == std::string_view::npos) {
                return writer.write(data.substr(0, past_end));
            }
            if (!writer.write(data.substr(pos, past_end - pos))) {
                return false;
            }
            past_end = pos;
            search_limit = pos;
        }
        return true;
    }
}

bool tac_regex(const std::string& data, const std::regex& re, bool before, BufferedWriter& writer) {
    if (data.empty()) return true;

    std::vector<std::pair<std::size_t, std::size_t>> matches;
    std::size_t offset = 0;
    while (offset <= data.size()) {
        std::smatch m;
        auto begin = data.cbegin() + static_cast<std::ptrdiff_t>(offset);
        if (!std::regex_search(begin, data.cend(), m, re)) {
            break;
        }
        const std::size_t start = offset + static_cast<std::size_t>(m.position(0));
        const std::size_t len = static_cast<std::size_t>(m.length(0));
        matches.emplace_back(start, start + len);
        offset = (len > 0) ? (start + len) : (start + 1);
    }

    const std::string_view sv(data);
    std::vector<std::pair<std::size_t, std::size_t>> records;

    if (!before) {
        std::size_t rec_start = 0;
        for (const auto& [m_start, m_end] : matches) {
            if (m_end > rec_start) {
                records.emplace_back(rec_start, m_end);
                rec_start = m_end;
            }
        }
        if (rec_start < sv.size()) {
            records.emplace_back(rec_start, sv.size());
        }
    } else {
        std::size_t rec_start = 0;
        for (const auto& [m_start, m_end] : matches) {
            if (m_start > rec_start) {
                records.emplace_back(rec_start, m_start);
            }
            rec_start = m_start;
        }
        if (rec_start < sv.size()) {
            records.emplace_back(rec_start, sv.size());
        }
    }

    for (auto it = records.rbegin(); it != records.rend(); ++it) {
        if (!writer.write(sv.substr(it->first, it->second - it->first))) {
            return false;
        }
    }
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kUtilName);

    constexpr std::array specs = {
        coreutils::args::OptionSpec{'b', "before", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'r', "regex", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'s', "separator", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        coreutils::args::OptionSpec{'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, specs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    TacOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kVersion:
                coreutils::print_version(kUtilName);
                return coreutils::exit_code::kSuccess;
            case 'b':
                opts.before = true;
                break;
            case 'r':
                opts.use_regex = true;
                break;
            case 's':
                opts.separator = opt.value.value_or("");
                break;
            default:
                break;
        }
    }

    std::optional<std::regex> compiled_re;
    if (opts.use_regex) {
        try {
            compiled_re.emplace(opts.separator, std::regex::ECMAScript);
        } catch (const std::regex_error& e) {
            coreutils::error_msg(prog, "invalid regular expression '{}': {}", opts.separator, e.what());
            return coreutils::exit_code::kFailure;
        }
    }

    std::vector<std::string> files = std::move(parsed->operands);
    if (files.empty()) {
        files.emplace_back("-");
    }

    BufferedWriter writer(prog);
    int status = coreutils::exit_code::kSuccess;

    for (const auto& file : files) {
        if (file != "-" && coreutils::io::is_directory_path(file)) {
            coreutils::error_msg(prog, "{}: read error: Is a directory", file);
            status = coreutils::exit_code::kFailure;
            continue;
        }

        auto content = coreutils::io::read_all_file(file, true);
        if (!content) {
            coreutils::error_msg(prog, "{}", content.error());
            status = coreutils::exit_code::kFailure;
            continue;
        }

        const bool ok = opts.use_regex
                            ? tac_regex(*content, *compiled_re, opts.before, writer)
                            : tac_literal(*content, opts.separator, opts.before, writer);
        if (!ok) {
            status = coreutils::exit_code::kFailure;
            break;
        }
    }

    if (!writer.flush() || std::fflush(stdout) != 0) {
        if (status == coreutils::exit_code::kSuccess) {
            coreutils::error_msg(prog, "write error: {}", coreutils::io::errno_message(errno));
        }
        return coreutils::exit_code::kFailure;
    }

    return status;
}
