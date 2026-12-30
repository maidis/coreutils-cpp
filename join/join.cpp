// join.cpp - Join lines of two files on a common field
//
// Modern C++26 implementation of GNU `join`.
//
// Key C++26 & design concepts demonstrated:
// - Sort-merge relational equijoin supporting M-to-N duplicate key Cartesian products.
// - Full GNU option set: `-a FILENUM`, `-v FILENUM`, `-e EMPTY`, `-i/--ignore-case`,
//   `-1 FIELD`, `-2 FIELD`, `-j FIELD`, `-o FORMAT` (including `auto`, `0`, `1.N`, `2.N`),
//   `-t CHAR`, `--header`, `--check-order`, `--nocheck-order`, `-z/--zero-terminated`.
// - Zero-copy field slicing over parsed lines and 64 KiB buffered output.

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
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "join";

enum class OrderCheck {
    Default,
    Strict,
    None,
};

struct OutputField {
    int file_num = 0;         // 0 = join field, 1 = file 1, 2 = file 2
    std::size_t field_idx = 0; // 0-based index when file_num is 1 or 2
};

struct JoinOptions {
    std::size_t join_field_1 = 0; // 0-based
    std::size_t join_field_2 = 0; // 0-based
    bool print_unpairable_1 = false;
    bool print_unpairable_2 = false;
    bool print_pairable = true;
    bool ignore_case = false;
    bool header = false;
    bool auto_format = false;
    OrderCheck order_check = OrderCheck::Default;
    std::optional<std::string> empty_filler = std::nullopt;
    std::optional<char> separator = std::nullopt;
    std::vector<OutputField> out_fields;
    char line_delim = '\n';
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... FILE1 FILE2", prog);
    std::println("For each pair of input lines with identical join fields, write a line to");
    std::println("standard output.  The default join field is the first, delimited by blanks.");
    std::println("");
    std::println("  -a FILENUM        also print unpairable lines from file FILENUM, where");
    std::println("                      FILENUM is 1 or 2, corresponding to FILE1 or FILE2");
    std::println("  -e EMPTY          replace missing input fields with EMPTY");
    std::println("  -i, --ignore-case ignore differences in case when comparing fields");
    std::println("  -j FIELD          equivalent to '-1 FIELD -2 FIELD'");
    std::println("  -o FORMAT         obey FORMAT while constructing output line");
    std::println("  -t CHAR           use CHAR as input and output field separator");
    std::println("  -v FILENUM        like -a FILENUM, but suppress joined output lines");
    std::println("  -1 FIELD          join on this FIELD of file 1");
    std::println("  -2 FIELD          join on this FIELD of file 2");
    std::println("      --check-order     check that the input is correctly sorted, even");
    std::println("                          if all input lines are pairable");
    std::println("      --nocheck-order   do not check that the input is correctly sorted");
    std::println("      --header          treat the first line in each file as field headers,");
    std::println("                          print them without trying to pair them");
    std::println("  -z, --zero-terminated line delimiter is NUL, not newline");
    std::println("      --help            display this help and exit");
    std::println("      --version         output version information and exit");
}

[[nodiscard]] constexpr bool is_blank(unsigned char ch) noexcept {
    return ch == ' ' || ch == '\t';
}

[[nodiscard]] constexpr unsigned char to_lower_ascii(unsigned char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<unsigned char>(ch - 'A' + 'a') : ch;
}

[[nodiscard]] int compare_keys(std::string_view a, std::string_view b, bool ignore_case) noexcept {
    if (!ignore_case) {
        const int c = a.compare(b);
        return (c < 0) ? -1 : (c > 0 ? 1 : 0);
    }
    const std::size_t n = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i) {
        const unsigned char ca = to_lower_ascii(static_cast<unsigned char>(a[i]));
        const unsigned char cb = to_lower_ascii(static_cast<unsigned char>(b[i]));
        if (ca != cb) return (ca < cb) ? -1 : 1;
    }
    if (a.size() != b.size()) return (a.size() < b.size()) ? -1 : 1;
    return 0;
}

struct ParsedLine {
    std::string raw;
    std::vector<std::pair<std::size_t, std::size_t>> field_spans; // (offset, length)

    void parse_fields(std::optional<char> sep) {
        field_spans.clear();
        const std::size_t n = raw.size();
        if (sep.has_value()) {
            const char delim = *sep;
            std::size_t start = 0;
            for (std::size_t i = 0; i <= n; ++i) {
                if (i == n || raw[i] == delim) {
                    field_spans.emplace_back(start, i - start);
                    start = i + 1;
                }
            }
        } else {
            std::size_t i = 0;
            while (i < n) {
                while (i < n && is_blank(static_cast<unsigned char>(raw[i]))) ++i;
                if (i >= n) break;
                const std::size_t start = i;
                while (i < n && !is_blank(static_cast<unsigned char>(raw[i]))) ++i;
                field_spans.emplace_back(start, i - start);
            }
        }
    }

    [[nodiscard]] std::size_t num_fields() const noexcept { return field_spans.size(); }

    [[nodiscard]] std::optional<std::string_view> field(std::size_t idx) const noexcept {
        if (idx >= field_spans.size()) return std::nullopt;
        const auto [off, len] = field_spans[idx];
        return std::string_view(raw).substr(off, len);
    }

    [[nodiscard]] std::string_view key(std::size_t join_idx) const noexcept {
        auto f = field(join_idx);
        return f ? *f : std::string_view{};
    }
};

struct FileReader {
    coreutils::io::UniqueFile fp;
    std::string_view path;
    int file_num = 1;
    std::size_t join_field = 0;
    std::optional<char> sep;
    char line_delim = '\n';

    ParsedLine lookahead;
    bool has_lookahead = false;
    std::string prev_key;
    bool has_prev_key = false;
    bool warned_disorder = false;
    std::size_t line_no = 0;

    [[nodiscard]] std::expected<bool, std::string>
    read_one(ParsedLine& dst, bool check_this_line, OrderCheck check, bool ignore_case,
             std::string_view prog, bool& saw_disorder, bool& abort_now) {
        auto ok = coreutils::io::read_record(fp.get(), dst.raw, line_delim);
        if (!ok) return std::unexpected(std::format("{}: {}", path, ok.error()));
        if (!*ok) return false;
        if (!dst.raw.empty() && dst.raw.back() == line_delim) {
            dst.raw.pop_back();
        }
        ++line_no;
        dst.parse_fields(sep);

        if (check_this_line && check != OrderCheck::None) {
            std::string_view cur_key = dst.key(join_field);
            if (has_prev_key && compare_keys(cur_key, prev_key, ignore_case) < 0) {
                saw_disorder = true;
                if (!warned_disorder) {
                    coreutils::error_msg(prog, "{}:{}: is not sorted: {}", path, line_no, dst.raw);
                    warned_disorder = true;
                }
                if (check == OrderCheck::Strict) {
                    abort_now = true;
                }
            }
            prev_key.assign(cur_key);
            has_prev_key = true;
        }
        return true;
    }

    [[nodiscard]] std::expected<bool, std::string>
    prime(bool check_this_line, OrderCheck check, bool ignore_case,
          std::string_view prog, bool& saw_disorder, bool& abort_now) {
        auto r = read_one(lookahead, check_this_line, check, ignore_case, prog, saw_disorder, abort_now);
        if (!r) return std::unexpected(r.error());
        has_lookahead = *r;
        return has_lookahead;
    }

    // Consume all consecutive lines sharing the same key as `lookahead` into `group`.
    [[nodiscard]] std::expected<void, std::string>
    read_key_group(std::vector<ParsedLine>& group, OrderCheck check, bool ignore_case,
                   std::string_view prog, bool& saw_disorder, bool& abort_now) {
        group.clear();
        if (!has_lookahead) return {};
        const std::string group_key(lookahead.key(join_field));
        group.push_back(std::move(lookahead));
        has_lookahead = false;

        while (!abort_now) {
            ParsedLine next;
            auto r = read_one(next, true, check, ignore_case, prog, saw_disorder, abort_now);
            if (!r) return std::unexpected(r.error());
            if (!*r) break;
            if (compare_keys(next.key(join_field), group_key, ignore_case) == 0) {
                group.push_back(std::move(next));
            } else {
                lookahead = std::move(next);
                has_lookahead = true;
                break;
            }
        }
        return {};
    }
};

class BufferedWriter {
public:
    explicit BufferedWriter(std::FILE* fp) : fp_(fp) {
        buf_.reserve(coreutils::io::kBufferSize);
    }

    [[nodiscard]] std::expected<void, std::string> append(std::string_view s) {
        if (buf_.size() + s.size() > coreutils::io::kBufferSize) {
            if (auto r = flush(); !r) return r;
        }
        if (s.size() > coreutils::io::kBufferSize) {
            return coreutils::io::write_all(fp_, s);
        }
        buf_.append(s);
        return {};
    }

    [[nodiscard]] std::expected<void, std::string> append_char(char ch) {
        if (buf_.size() + 1 > coreutils::io::kBufferSize) {
            if (auto r = flush(); !r) return r;
        }
        buf_.push_back(ch);
        return {};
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

[[nodiscard]] std::expected<void, std::string>
parse_format_spec(std::string_view spec, JoinOptions& opts) {
    if (spec == "auto") {
        opts.auto_format = true;
        return {};
    }
    std::size_t i = 0;
    while (i < spec.size()) {
        while (i < spec.size() && (spec[i] == ',' || is_blank(static_cast<unsigned char>(spec[i])))) {
            ++i;
        }
        if (i >= spec.size()) break;
        std::size_t start = i;
        while (i < spec.size() && spec[i] != ',' && !is_blank(static_cast<unsigned char>(spec[i]))) {
            ++i;
        }
        std::string_view tok = spec.substr(start, i - start);
        if (tok == "0") {
            opts.out_fields.push_back(OutputField{0, 0});
        } else if (tok.size() >= 3 && (tok[0] == '1' || tok[0] == '2') && tok[1] == '.') {
            auto fnum = coreutils::parse::parse_uint64(tok.substr(2));
            if (!fnum || *fnum == 0) {
                return std::unexpected(std::format("invalid field specifier: '{}'", tok));
            }
            opts.out_fields.push_back(OutputField{tok[0] - '0', static_cast<std::size_t>(*fnum - 1)});
        } else {
            return std::unexpected(std::format("invalid field specifier: '{}'", tok));
        }
    }
    return {};
}

[[nodiscard]] std::expected<void, std::string>
emit_joined_line(BufferedWriter& writer,
                 const JoinOptions& opts,
                 const ParsedLine* l1,
                 const ParsedLine* l2,
                 std::size_t auto_count1,
                 std::size_t auto_count2) {
    const char out_sep = opts.separator.value_or(' ');
    const std::string_view empty_str = opts.empty_filler ? std::string_view(*opts.empty_filler) : std::string_view{};

    auto get_field = [&](const ParsedLine* line, std::size_t idx) -> std::string_view {
        if (!line) return empty_str;
        auto f = line->field(idx);
        if (!f) return empty_str;
        return *f;
    };

    auto get_join_key = [&]() -> std::string_view {
        if (l1) return get_field(l1, opts.join_field_1);
        if (l2) return get_field(l2, opts.join_field_2);
        return empty_str;
    };

    bool first = true;
    auto write_field = [&](std::string_view val) -> std::expected<void, std::string> {
        if (!first) {
            if (auto r = writer.append_char(out_sep); !r) return r;
        }
        first = false;
        return writer.append(val);
    };

    if (!opts.out_fields.empty()) {
        for (const auto& of : opts.out_fields) {
            if (of.file_num == 0) {
                if (auto r = write_field(get_join_key()); !r) return r;
            } else if (of.file_num == 1) {
                if (auto r = write_field(get_field(l1, of.field_idx)); !r) return r;
            } else {
                if (auto r = write_field(get_field(l2, of.field_idx)); !r) return r;
            }
        }
    } else if (opts.auto_format) {
        if (auto r = write_field(get_join_key()); !r) return r;
        for (std::size_t i = 0; i < auto_count1; ++i) {
            if (i == opts.join_field_1) continue;
            if (auto r = write_field(get_field(l1, i)); !r) return r;
        }
        for (std::size_t i = 0; i < auto_count2; ++i) {
            if (i == opts.join_field_2) continue;
            if (auto r = write_field(get_field(l2, i)); !r) return r;
        }
    } else {
        // Default output: join field, then remaining fields of l1, then remaining fields of l2
        if (auto r = write_field(get_join_key()); !r) return r;
        if (l1) {
            for (std::size_t i = 0; i < l1->num_fields(); ++i) {
                if (i == opts.join_field_1) continue;
                if (auto r = write_field(get_field(l1, i)); !r) return r;
            }
        }
        if (l2) {
            for (std::size_t i = 0; i < l2->num_fields(); ++i) {
                if (i == opts.join_field_2) continue;
                if (auto r = write_field(get_field(l2, i)); !r) return r;
            }
        }
    }

    return writer.append_char(opts.line_delim);
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    enum OptId {
        kHelp = 1000,
        kVersion,
        kCheckOrder,
        kNoCheckOrder,
        kHeader,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 15> kSpecs = {{
        {'a', "",                coreutils::args::ArgRequirement::Required, 'a'},
        {'e', "",                coreutils::args::ArgRequirement::Required, 'e'},
        {'i', "ignore-case",     coreutils::args::ArgRequirement::None, 'i'},
        {'j', "",                coreutils::args::ArgRequirement::Required, 'j'},
        {'o', "",                coreutils::args::ArgRequirement::Required, 'o'},
        {'t', "",                coreutils::args::ArgRequirement::Required, 't'},
        {'v', "",                coreutils::args::ArgRequirement::Required, 'v'},
        {'1', "",                coreutils::args::ArgRequirement::Required, '1'},
        {'2', "",                coreutils::args::ArgRequirement::Required, '2'},
        {'\0', "check-order",    coreutils::args::ArgRequirement::None, kCheckOrder},
        {'\0', "nocheck-order",  coreutils::args::ArgRequirement::None, kNoCheckOrder},
        {'\0', "header",         coreutils::args::ArgRequirement::None, kHeader},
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

    JoinOptions opts{};
    auto parse_field_num = [&](std::string_view s) -> std::expected<std::size_t, std::string> {
        auto v = coreutils::parse::parse_uint64(s);
        if (!v || *v == 0) {
            return std::unexpected(std::format("invalid field number: '{}'", s));
        }
        return static_cast<std::size_t>(*v - 1);
    };

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'a':
                if (*opt.value == "1") opts.print_unpairable_1 = true;
                else if (*opt.value == "2") opts.print_unpairable_2 = true;
                else {
                    coreutils::error_msg(prog, "invalid file number: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                break;
            case 'v':
                opts.print_pairable = false;
                if (*opt.value == "1") opts.print_unpairable_1 = true;
                else if (*opt.value == "2") opts.print_unpairable_2 = true;
                else {
                    coreutils::error_msg(prog, "invalid file number: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                break;
            case 'e':
                opts.empty_filler = *opt.value;
                break;
            case 'i':
                opts.ignore_case = true;
                break;
            case '1': {
                auto f = parse_field_num(*opt.value);
                if (!f) {
                    coreutils::error_msg(prog, "{}", f.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.join_field_1 = *f;
                break;
            }
            case '2': {
                auto f = parse_field_num(*opt.value);
                if (!f) {
                    coreutils::error_msg(prog, "{}", f.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.join_field_2 = *f;
                break;
            }
            case 'j': {
                auto f = parse_field_num(*opt.value);
                if (!f) {
                    coreutils::error_msg(prog, "{}", f.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.join_field_1 = *f;
                opts.join_field_2 = *f;
                break;
            }
            case 'o': {
                if (auto r = parse_format_spec(*opt.value, opts); !r) {
                    coreutils::error_msg(prog, "{}", r.error());
                    return coreutils::exit_code::kFailure;
                }
                break;
            }
            case 't': {
                const std::string& sep = *opt.value;
                if (sep == "\\0") {
                    opts.separator = '\0';
                } else if (sep.size() == 1) {
                    opts.separator = sep[0];
                } else {
                    coreutils::error_msg(prog, "multi-character tab '{}'", sep);
                    return coreutils::exit_code::kFailure;
                }
                break;
            }
            case kCheckOrder: opts.order_check = OrderCheck::Strict; break;
            case kNoCheckOrder: opts.order_check = OrderCheck::None; break;
            case kHeader: opts.header = true; break;
            case 'z': opts.line_delim = '\0'; break;
            default: break;
        }
    }

    if (parsed->operands.size() < 2) {
        if (parsed->operands.empty()) {
            coreutils::error_msg(prog, "missing operand");
        } else {
            coreutils::error_msg(prog, "missing operand after '{}'", parsed->operands[0]);
        }
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (parsed->operands.size() > 2) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[2]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    auto fp1 = coreutils::io::open_input(parsed->operands[0], true);
    if (!fp1) {
        coreutils::error_msg(prog, "{}", fp1.error());
        return coreutils::exit_code::kFailure;
    }
    auto fp2 = coreutils::io::open_input(parsed->operands[1], true);
    if (!fp2) {
        coreutils::error_msg(prog, "{}", fp2.error());
        return coreutils::exit_code::kFailure;
    }

    FileReader r1{std::move(*fp1), parsed->operands[0], 1, opts.join_field_1, opts.separator, opts.line_delim, {}, false, {}, false, false, 0};
    FileReader r2{std::move(*fp2), parsed->operands[1], 2, opts.join_field_2, opts.separator, opts.line_delim, {}, false, {}, false, false, 0};

    BufferedWriter writer(stdout);
    bool saw_disorder = false;
    bool abort_now = false;
    std::size_t auto_count1 = 0;
    std::size_t auto_count2 = 0;

    // Prime first line of each file (if --header, don't include header in order check)
    if (auto ok = r1.prime(!opts.header, opts.order_check, opts.ignore_case, prog, saw_disorder, abort_now); !ok) {
        coreutils::error_msg(prog, "{}", ok.error());
        return coreutils::exit_code::kFailure;
    }
    if (auto ok = r2.prime(!opts.header, opts.order_check, opts.ignore_case, prog, saw_disorder, abort_now); !ok) {
        coreutils::error_msg(prog, "{}", ok.error());
        return coreutils::exit_code::kFailure;
    }

    if (opts.auto_format) {
        if (r1.has_lookahead) auto_count1 = r1.lookahead.num_fields();
        if (r2.has_lookahead) auto_count2 = r2.lookahead.num_fields();
    }

    if (opts.header && (r1.has_lookahead || r2.has_lookahead)) {
        const ParsedLine* h1 = r1.has_lookahead ? &r1.lookahead : nullptr;
        const ParsedLine* h2 = r2.has_lookahead ? &r2.lookahead : nullptr;
        if (auto w = emit_joined_line(writer, opts, h1, h2, auto_count1, auto_count2); !w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return coreutils::exit_code::kFailure;
        }
        if (r1.has_lookahead) {
            if (auto ok = r1.prime(true, opts.order_check, opts.ignore_case, prog, saw_disorder, abort_now); !ok) {
                coreutils::error_msg(prog, "{}", ok.error());
                return coreutils::exit_code::kFailure;
            }
        }
        if (r2.has_lookahead) {
            if (auto ok = r2.prime(true, opts.order_check, opts.ignore_case, prog, saw_disorder, abort_now); !ok) {
                coreutils::error_msg(prog, "{}", ok.error());
                return coreutils::exit_code::kFailure;
            }
        }
    }

    std::vector<ParsedLine> g1;
    std::vector<ParsedLine> g2;

    while (!abort_now && r1.has_lookahead && r2.has_lookahead) {
        const int cmp = compare_keys(r1.lookahead.key(opts.join_field_1),
                                     r2.lookahead.key(opts.join_field_2),
                                     opts.ignore_case);
        if (cmp < 0) {
            if (opts.print_unpairable_1) {
                if (auto w = emit_joined_line(writer, opts, &r1.lookahead, nullptr, auto_count1, auto_count2); !w) {
                    coreutils::error_msg(prog, "write error: {}", w.error());
                    return coreutils::exit_code::kFailure;
                }
            }
            if (auto ok = r1.prime(true, opts.order_check, opts.ignore_case, prog, saw_disorder, abort_now); !ok) {
                coreutils::error_msg(prog, "{}", ok.error());
                return coreutils::exit_code::kFailure;
            }
        } else if (cmp > 0) {
            if (opts.print_unpairable_2) {
                if (auto w = emit_joined_line(writer, opts, nullptr, &r2.lookahead, auto_count1, auto_count2); !w) {
                    coreutils::error_msg(prog, "write error: {}", w.error());
                    return coreutils::exit_code::kFailure;
                }
            }
            if (auto ok = r2.prime(true, opts.order_check, opts.ignore_case, prog, saw_disorder, abort_now); !ok) {
                coreutils::error_msg(prog, "{}", ok.error());
                return coreutils::exit_code::kFailure;
            }
        } else {
            if (auto ok = r1.read_key_group(g1, opts.order_check, opts.ignore_case, prog, saw_disorder, abort_now); !ok) {
                coreutils::error_msg(prog, "{}", ok.error());
                return coreutils::exit_code::kFailure;
            }
            if (abort_now) break;
            if (auto ok = r2.read_key_group(g2, opts.order_check, opts.ignore_case, prog, saw_disorder, abort_now); !ok) {
                coreutils::error_msg(prog, "{}", ok.error());
                return coreutils::exit_code::kFailure;
            }
            if (abort_now) break;

            if (opts.print_pairable) {
                for (const auto& l1 : g1) {
                    for (const auto& l2 : g2) {
                        if (auto w = emit_joined_line(writer, opts, &l1, &l2, auto_count1, auto_count2); !w) {
                            coreutils::error_msg(prog, "write error: {}", w.error());
                            return coreutils::exit_code::kFailure;
                        }
                    }
                }
            }
        }
    }

    // Drain remaining lines (needed for -a/-v and for --check-order)
    while (!abort_now && r1.has_lookahead) {
        if (opts.print_unpairable_1) {
            if (auto w = emit_joined_line(writer, opts, &r1.lookahead, nullptr, auto_count1, auto_count2); !w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return coreutils::exit_code::kFailure;
            }
        }
        if (auto ok = r1.prime(true, opts.order_check, opts.ignore_case, prog, saw_disorder, abort_now); !ok) {
            coreutils::error_msg(prog, "{}", ok.error());
            return coreutils::exit_code::kFailure;
        }
    }
    while (!abort_now && r2.has_lookahead) {
        if (opts.print_unpairable_2) {
            if (auto w = emit_joined_line(writer, opts, nullptr, &r2.lookahead, auto_count1, auto_count2); !w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return coreutils::exit_code::kFailure;
            }
        }
        if (auto ok = r2.prime(true, opts.order_check, opts.ignore_case, prog, saw_disorder, abort_now); !ok) {
            coreutils::error_msg(prog, "{}", ok.error());
            return coreutils::exit_code::kFailure;
        }
    }

    if (auto r = writer.flush(); !r) {
        coreutils::error_msg(prog, "write error: {}", r.error());
        return coreutils::exit_code::kFailure;
    }

    if (saw_disorder) {
        if (opts.order_check == OrderCheck::Default) {
            coreutils::error_msg(prog, "input is not in sorted order");
        }
        return coreutils::exit_code::kFailure;
    }
    return coreutils::exit_code::kSuccess;
}
