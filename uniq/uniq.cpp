// uniq.cpp - Report or omit repeated lines
//
// Modern C++26 implementation of GNU `uniq`.
//
// Key C++26 & design concepts demonstrated:
// - Single-pass streaming adjacent-line deduplication in O(1) line memory.
// - Full support for GNU `-c`, `-d`, `-D[=METHOD]`, `--group[=METHOD]`, `-u`,
//   `-f N` (skip fields), `-s N` (skip chars), `-w N` (check chars), `-i` (ignore case),
//   and `-z` (NUL-terminated records).
// - High-throughput 64 KiB buffered output with `std::expected` error handling.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>

namespace {

constexpr std::string_view kProgramFallback = "uniq";

enum class DelimitMethod {
    None,
    Prepend,
    Separate,
};

enum class GroupMethod {
    None,
    Separate,
    Prepend,
    Append,
    Both,
};

struct UniqOptions {
    bool count = false;
    bool only_repeated = false;
    bool all_repeated = false;
    DelimitMethod delimit_method = DelimitMethod::None;
    GroupMethod group_method = GroupMethod::None;
    bool only_unique = false;
    bool ignore_case = false;
    std::uint64_t skip_fields = 0;
    std::uint64_t skip_chars = 0;
    std::optional<std::uint64_t> check_chars = std::nullopt;
    char delim = '\n';
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [INPUT [OUTPUT]]", prog);
    std::println("Filter adjacent matching lines from INPUT (or standard input),");
    std::println("writing to OUTPUT (or standard output).");
    std::println("");
    std::println("  -c, --count           prefix lines by the number of occurrences");
    std::println("  -d, --repeated        only print duplicate lines, one for each group");
    std::println("  -D                    print all duplicate lines");
    std::println("      --all-repeated[=METHOD]  like -D, but allow separating groups");
    std::println("                        with an empty line; METHOD={{none(default),prepend,separate}}");
    std::println("  -f, --skip-fields=N   avoid comparing the first N fields");
    std::println("      --group[=METHOD]  show all items, separating groups with an empty line;");
    std::println("                        METHOD={{separate(default),prepend,append,both}}");
    std::println("  -i, --ignore-case     ignore differences in case when comparing");
    std::println("  -s, --skip-chars=N    avoid comparing the first N characters");
    std::println("  -u, --unique          only print unique lines");
    std::println("  -z, --zero-terminated line delimiter is NUL, not newline");
    std::println("  -w, --check-chars=N   compare no more than N characters in lines");
    std::println("      --help            display this help and exit");
    std::println("      --version         output version information and exit");
}

[[nodiscard]] constexpr bool is_blank(unsigned char ch) noexcept {
    return ch == ' ' || ch == '\t';
}

[[nodiscard]] constexpr unsigned char to_lower_ascii(unsigned char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<unsigned char>(ch - 'A' + 'a') : ch;
}

[[nodiscard]] std::string_view extract_compare_slice(std::string_view line, const UniqOptions& opts) noexcept {
    std::size_t pos = 0;
    const std::size_t n = line.size();

    for (std::uint64_t f = 0; f < opts.skip_fields && pos < n; ++f) {
        while (pos < n && is_blank(static_cast<unsigned char>(line[pos]))) ++pos;
        while (pos < n && !is_blank(static_cast<unsigned char>(line[pos]))) ++pos;
    }

    if (opts.skip_chars > 0) {
        if (opts.skip_chars >= n - pos) {
            return {};
        }
        pos += static_cast<std::size_t>(opts.skip_chars);
    }

    std::string_view rem = line.substr(pos);
    if (opts.check_chars && rem.size() > *opts.check_chars) {
        rem = rem.substr(0, static_cast<std::size_t>(*opts.check_chars));
    }
    return rem;
}

[[nodiscard]] bool lines_equal(std::string_view a, std::string_view b, const UniqOptions& opts) noexcept {
    const std::string_view ka = extract_compare_slice(a, opts);
    const std::string_view kb = extract_compare_slice(b, opts);
    if (ka.size() != kb.size()) return false;
    if (!opts.ignore_case) return ka == kb;
    for (std::size_t i = 0; i < ka.size(); ++i) {
        if (to_lower_ascii(static_cast<unsigned char>(ka[i])) !=
            to_lower_ascii(static_cast<unsigned char>(kb[i]))) {
            return false;
        }
    }
    return true;
}

class BufferedWriter {
public:
    explicit BufferedWriter(std::FILE* fp) : fp_(fp) {
        buf_.reserve(coreutils::io::kBufferSize);
    }

    [[nodiscard]] std::expected<void, std::string> write_raw(std::string_view s) {
        if (buf_.size() + s.size() > coreutils::io::kBufferSize) {
            if (auto r = flush(); !r) return r;
        }
        if (s.size() > coreutils::io::kBufferSize) {
            return coreutils::io::write_all(fp_, s);
        }
        buf_.append(s);
        return {};
    }

    [[nodiscard]] std::expected<void, std::string> write_char(char ch) {
        if (buf_.size() + 1 > coreutils::io::kBufferSize) {
            if (auto r = flush(); !r) return r;
        }
        buf_.push_back(ch);
        return {};
    }

    [[nodiscard]] std::expected<void, std::string> write_line(std::string_view line, char delim,
                                                              bool with_count, std::uint64_t count) {
        if (with_count) {
            std::string prefix = std::format("{:7} ", count);
            if (auto r = write_raw(prefix); !r) return r;
        }
        if (auto r = write_raw(line); !r) return r;
        return write_char(delim);
    }

    [[nodiscard]] std::expected<void, std::string> flush() {
        if (buf_.empty()) return {};
        auto r = coreutils::io::write_all(fp_, buf_);
        buf_.clear();
        return r;
    }

private:
    std::FILE* fp_;
    std::string buf_;
};

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    enum OptId {
        kHelp = 1000,
        kVersion,
        kAllRepeatedLong,
        kGroup,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 14> kSpecs = {{
        {'c', "count",           coreutils::args::ArgRequirement::None, 'c'},
        {'d', "repeated",        coreutils::args::ArgRequirement::None, 'd'},
        {'D', "",                coreutils::args::ArgRequirement::None, 'D'},
        {'\0', "all-repeated",   coreutils::args::ArgRequirement::Optional, kAllRepeatedLong},
        {'f', "skip-fields",     coreutils::args::ArgRequirement::Required, 'f'},
        {'\0', "group",          coreutils::args::ArgRequirement::Optional, kGroup},
        {'i', "ignore-case",     coreutils::args::ArgRequirement::None, 'i'},
        {'s', "skip-chars",      coreutils::args::ArgRequirement::Required, 's'},
        {'u', "unique",          coreutils::args::ArgRequirement::None, 'u'},
        {'w', "check-chars",     coreutils::args::ArgRequirement::Required, 'w'},
        {'z', "zero-terminated", coreutils::args::ArgRequirement::None, 'z'},
        {'\0', "help",           coreutils::args::ArgRequirement::None, kHelp},
        {'\0', "version",        coreutils::args::ArgRequirement::None, kVersion},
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
        coreutils::print_version(kProgramFallback);
        return coreutils::exit_code::kSuccess;
    }

    UniqOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'c': opts.count = true; break;
            case 'd': opts.only_repeated = true; break;
            case 'D':
                opts.all_repeated = true;
                opts.delimit_method = DelimitMethod::None;
                break;
            case kAllRepeatedLong:
                opts.all_repeated = true;
                if (!opt.value || *opt.value == "none") {
                    opts.delimit_method = DelimitMethod::None;
                } else if (*opt.value == "prepend") {
                    opts.delimit_method = DelimitMethod::Prepend;
                } else if (*opt.value == "separate") {
                    opts.delimit_method = DelimitMethod::Separate;
                } else {
                    coreutils::error_msg(prog, "invalid argument '{}' for '--all-repeated'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                break;
            case kGroup:
                if (!opt.value || *opt.value == "separate") {
                    opts.group_method = GroupMethod::Separate;
                } else if (*opt.value == "prepend") {
                    opts.group_method = GroupMethod::Prepend;
                } else if (*opt.value == "append") {
                    opts.group_method = GroupMethod::Append;
                } else if (*opt.value == "both") {
                    opts.group_method = GroupMethod::Both;
                } else {
                    coreutils::error_msg(prog, "invalid argument '{}' for '--group'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                break;
            case 'f': {
                auto v = coreutils::parse::parse_uint64(*opt.value);
                if (!v) {
                    coreutils::error_msg(prog, "{}: invalid number of fields to skip", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.skip_fields = *v;
                break;
            }
            case 'i': opts.ignore_case = true; break;
            case 's': {
                auto v = coreutils::parse::parse_uint64(*opt.value);
                if (!v) {
                    coreutils::error_msg(prog, "{}: invalid number of bytes to skip", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.skip_chars = *v;
                break;
            }
            case 'u': opts.only_unique = true; break;
            case 'w': {
                auto v = coreutils::parse::parse_uint64(*opt.value);
                if (!v) {
                    coreutils::error_msg(prog, "{}: invalid number of bytes to compare", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.check_chars = *v;
                break;
            }
            case 'z': opts.delim = '\0'; break;
            default: break;
        }
    }

    if (opts.group_method != GroupMethod::None &&
        (opts.count || opts.only_repeated || opts.all_repeated || opts.only_unique)) {
        coreutils::error_msg(prog, "--group is mutually exclusive with -c/-d/-D/-u");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (opts.count && opts.all_repeated) {
        coreutils::error_msg(prog, "printing all duplicated lines and repeat counts is meaningless");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->operands.size() > 2) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[2]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const std::string_view in_path = parsed->operands.size() >= 1 ? std::string_view(parsed->operands[0]) : "-";
    const std::string_view out_path = parsed->operands.size() >= 2 ? std::string_view(parsed->operands[1]) : "-";

    auto in_fp = coreutils::io::open_input(in_path, true);
    if (!in_fp) {
        coreutils::error_msg(prog, "{}", in_fp.error());
        return coreutils::exit_code::kFailure;
    }

    auto out_fp = coreutils::io::open_output(out_path, true, false);
    if (!out_fp) {
        coreutils::error_msg(prog, "{}", out_fp.error());
        return coreutils::exit_code::kFailure;
    }

    BufferedWriter writer(out_fp->get());

    auto read_line_stripped = [&](std::string& s) -> std::expected<bool, std::string> {
        auto ok = coreutils::io::read_record(in_fp->get(), s, opts.delim);
        if (!ok) return std::unexpected(ok.error());
        if (*ok && !s.empty() && s.back() == opts.delim) {
            s.pop_back();
        }
        return *ok;
    };

    // Mode 1: --group
    if (opts.group_method != GroupMethod::None) {
        std::string prev;
        std::string curr;
        bool has_prev = false;
        while (true) {
            auto ok = read_line_stripped(curr);
            if (!ok) {
                coreutils::error_msg(prog, "{}: {}", in_path, ok.error());
                return coreutils::exit_code::kFailure;
            }
            if (!*ok) break;

            const bool new_group = !has_prev || !lines_equal(prev, curr, opts);
            if (new_group) {
                const bool need_sep =
                    (opts.group_method == GroupMethod::Prepend) ||
                    (opts.group_method == GroupMethod::Both) ||
                    (has_prev && (opts.group_method == GroupMethod::Separate ||
                                  opts.group_method == GroupMethod::Append));
                if (need_sep) {
                    if (auto r = writer.write_char(opts.delim); !r) {
                        coreutils::error_msg(prog, "write error: {}", r.error());
                        return coreutils::exit_code::kFailure;
                    }
                }
            }
            if (auto r = writer.write_line(curr, opts.delim, false, 0); !r) {
                coreutils::error_msg(prog, "write error: {}", r.error());
                return coreutils::exit_code::kFailure;
            }
            prev = curr;
            has_prev = true;
        }
        if (has_prev && (opts.group_method == GroupMethod::Append || opts.group_method == GroupMethod::Both)) {
            if (auto r = writer.write_char(opts.delim); !r) {
                coreutils::error_msg(prog, "write error: {}", r.error());
                return coreutils::exit_code::kFailure;
            }
        }
        if (auto r = writer.flush(); !r) {
            coreutils::error_msg(prog, "write error: {}", r.error());
            return coreutils::exit_code::kFailure;
        }
        return coreutils::exit_code::kSuccess;
    }

    // Mode 2: -D / --all-repeated
    if (opts.all_repeated) {
        std::string prev;
        std::string curr;
        bool has_prev = false;
        bool prev_emitted = false;
        bool any_group_emitted = false;

        while (true) {
            auto ok = read_line_stripped(curr);
            if (!ok) {
                coreutils::error_msg(prog, "{}: {}", in_path, ok.error());
                return coreutils::exit_code::kFailure;
            }
            if (!*ok) break;

            if (has_prev && lines_equal(prev, curr, opts)) {
                if (!prev_emitted) {
                    if (opts.delimit_method == DelimitMethod::Prepend ||
                        (opts.delimit_method == DelimitMethod::Separate && any_group_emitted)) {
                        if (auto r = writer.write_char(opts.delim); !r) {
                            coreutils::error_msg(prog, "write error: {}", r.error());
                            return coreutils::exit_code::kFailure;
                        }
                    }
                    if (auto r = writer.write_line(prev, opts.delim, false, 0); !r) {
                        coreutils::error_msg(prog, "write error: {}", r.error());
                        return coreutils::exit_code::kFailure;
                    }
                    prev_emitted = true;
                    any_group_emitted = true;
                }
                if (auto r = writer.write_line(curr, opts.delim, false, 0); !r) {
                    coreutils::error_msg(prog, "write error: {}", r.error());
                    return coreutils::exit_code::kFailure;
                }
            } else {
                prev = curr;
                has_prev = true;
                prev_emitted = false;
            }
        }
        if (auto r = writer.flush(); !r) {
            coreutils::error_msg(prog, "write error: {}", r.error());
            return coreutils::exit_code::kFailure;
        }
        return coreutils::exit_code::kSuccess;
    }

    // Mode 3: standard / -c / -d / -u
    const bool print_unique = !opts.only_repeated;
    const bool print_repeated = !opts.only_unique;

    std::string prev;
    std::string curr;
    bool has_prev = false;
    std::uint64_t run_count = 0;

    auto emit_group = [&]() -> std::expected<void, std::string> {
        if (!has_prev) return {};
        const bool should_emit = (run_count == 1) ? print_unique : print_repeated;
        if (should_emit) {
            return writer.write_line(prev, opts.delim, opts.count, run_count);
        }
        return {};
    };

    while (true) {
        auto ok = read_line_stripped(curr);
        if (!ok) {
            coreutils::error_msg(prog, "{}: {}", in_path, ok.error());
            return coreutils::exit_code::kFailure;
        }
        if (!*ok) break;

        if (!has_prev) {
            prev.swap(curr);
            has_prev = true;
            run_count = 1;
        } else if (lines_equal(prev, curr, opts)) {
            ++run_count;
        } else {
            if (auto r = emit_group(); !r) {
                coreutils::error_msg(prog, "write error: {}", r.error());
                return coreutils::exit_code::kFailure;
            }
            prev.swap(curr);
            run_count = 1;
        }
    }

    if (auto r = emit_group(); !r) {
        coreutils::error_msg(prog, "write error: {}", r.error());
        return coreutils::exit_code::kFailure;
    }
    if (auto r = writer.flush(); !r) {
        coreutils::error_msg(prog, "write error: {}", r.error());
        return coreutils::exit_code::kFailure;
    }
    return coreutils::exit_code::kSuccess;
}
