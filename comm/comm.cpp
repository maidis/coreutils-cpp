// comm.cpp - Compare two sorted files line by line
//
// Modern C++26 implementation of GNU `comm`.
//
// Key C++26 & design concepts demonstrated:
// - Two-pointer merge scan over two sorted input streams in O(N + M) time and O(1) memory.
// - Full GNU compliance: `-1`, `-2`, `-3`, `--check-order`, `--nocheck-order`,
//   `--output-delimiter=STR`, `--total`, and `-z`/`--zero-terminated`.
// - Strict and default sort-order diagnostics matching GNU `comm` exit behavior.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <format>
#include <print>
#include <string>
#include <string_view>

namespace {

constexpr std::string_view kProgramFallback = "comm";

enum class OrderCheck {
    Default,
    Strict,
    None,
};

struct CommOptions {
    bool suppress_col1 = false;
    bool suppress_col2 = false;
    bool suppress_col3 = false;
    bool show_total = false;
    OrderCheck order_check = OrderCheck::Default;
    std::string output_delim = "\t";
    char line_delim = '\n';
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... FILE1 FILE2", prog);
    std::println("Compare sorted files FILE1 and FILE2 line by line.");
    std::println("");
    std::println("When FILE1 or FILE2 (not both) is -, read standard input.");
    std::println("");
    std::println("  -1                      suppress column 1 (lines unique to FILE1)");
    std::println("  -2                      suppress column 2 (lines unique to FILE2)");
    std::println("  -3                      suppress column 3 (lines that appear in both files)");
    std::println("      --check-order       check that the input is correctly sorted, even");
    std::println("                            if all input lines are pairable");
    std::println("      --nocheck-order     do not check that the input is correctly sorted");
    std::println("      --output-delimiter=STR  separate columns with STR");
    std::println("      --total             output a summary");
    std::println("  -z, --zero-terminated   line delimiter is NUL, not newline");
    std::println("      --help              display this help and exit");
    std::println("      --version           output version information and exit");
}

class BufferedWriter {
public:
    explicit BufferedWriter(std::FILE* fp) : fp_(fp) {
        buf_.reserve(coreutils::io::kBufferSize);
    }

    [[nodiscard]] std::expected<void, std::string> write_line(std::string_view prefix,
                                                              std::string_view line,
                                                              char delim) {
        const std::size_t need = prefix.size() + line.size() + 1;
        if (buf_.size() + need > coreutils::io::kBufferSize) {
            if (auto r = flush(); !r) return r;
        }
        if (need > coreutils::io::kBufferSize) {
            if (!prefix.empty()) {
                if (auto r = coreutils::io::write_all(fp_, prefix); !r) return r;
            }
            if (auto r = coreutils::io::write_all(fp_, line); !r) return r;
            return coreutils::io::write_all(fp_, std::string_view(&delim, 1));
        }
        buf_.append(prefix);
        buf_.append(line);
        buf_.push_back(delim);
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

struct InputStream {
    coreutils::io::UniqueFile fp;
    std::string_view path;
    int file_num = 1;
    std::string current;
    std::string previous;
    bool has_current = false;
    bool has_previous = false;
    bool issued_disorder_warning = false;
};

[[nodiscard]] std::expected<bool, std::string>
advance_stream(InputStream& st, char line_delim, OrderCheck check, std::string_view prog,
               bool& saw_disorder, bool& abort_now) {
    if (st.has_current) {
        st.previous = st.current;
        st.has_previous = true;
    }
    auto ok = coreutils::io::read_record(st.fp.get(), st.current, line_delim);
    if (!ok) {
        return std::unexpected(std::format("{}: {}", st.path, ok.error()));
    }
    if (!*ok) {
        st.has_current = false;
        return false;
    }
    if (!st.current.empty() && st.current.back() == line_delim) {
        st.current.pop_back();
    }
    st.has_current = true;

    if (check != OrderCheck::None && st.has_previous && st.current < st.previous) {
        saw_disorder = true;
        if (!st.issued_disorder_warning) {
            coreutils::error_msg(prog, "file {} is not in sorted order", st.file_num);
            st.issued_disorder_warning = true;
        }
        if (check == OrderCheck::Strict) {
            abort_now = true;
        }
    }
    return true;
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
        kOutputDelim,
        kTotal,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 10> kSpecs = {{
        {'1', "",                  coreutils::args::ArgRequirement::None, '1'},
        {'2', "",                  coreutils::args::ArgRequirement::None, '2'},
        {'3', "",                  coreutils::args::ArgRequirement::None, '3'},
        {'\0', "check-order",      coreutils::args::ArgRequirement::None, kCheckOrder},
        {'\0', "nocheck-order",    coreutils::args::ArgRequirement::None, kNoCheckOrder},
        {'\0', "output-delimiter", coreutils::args::ArgRequirement::Required, kOutputDelim},
        {'\0', "total",            coreutils::args::ArgRequirement::None, kTotal},
        {'z', "zero-terminated",   coreutils::args::ArgRequirement::None, 'z'},
        {'\0', "help",             coreutils::args::ArgRequirement::None, kHelp},
        {'\0', "version",          coreutils::args::ArgRequirement::None, kVersion},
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

    CommOptions opts{};
    bool saw_output_delim = false;
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case '1': opts.suppress_col1 = true; break;
            case '2': opts.suppress_col2 = true; break;
            case '3': opts.suppress_col3 = true; break;
            case kCheckOrder: opts.order_check = OrderCheck::Strict; break;
            case kNoCheckOrder: opts.order_check = OrderCheck::None; break;
            case kOutputDelim:
                if (saw_output_delim && opts.output_delim != *opt.value) {
                    coreutils::error_msg(prog, "multiple output delimiters specified");
                    return coreutils::exit_code::kFailure;
                }
                opts.output_delim = *opt.value;
                saw_output_delim = true;
                break;
            case kTotal: opts.show_total = true; break;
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

    InputStream s1{std::move(*fp1), parsed->operands[0], 1, {}, {}, false, false, false};
    InputStream s2{std::move(*fp2), parsed->operands[1], 2, {}, {}, false, false, false};

    const std::string col1_prefix;
    const std::string col2_prefix = opts.suppress_col1 ? "" : opts.output_delim;
    const std::string col3_prefix = (opts.suppress_col1 ? "" : opts.output_delim) +
                                    (opts.suppress_col2 ? "" : opts.output_delim);

    BufferedWriter writer(stdout);
    std::uint64_t total1 = 0, total2 = 0, total3 = 0;
    bool saw_disorder = false;
    bool abort_now = false;

    if (auto r = advance_stream(s1, opts.line_delim, opts.order_check, prog, saw_disorder, abort_now); !r) {
        coreutils::error_msg(prog, "{}", r.error());
        return coreutils::exit_code::kFailure;
    }
    if (auto r = advance_stream(s2, opts.line_delim, opts.order_check, prog, saw_disorder, abort_now); !r) {
        coreutils::error_msg(prog, "{}", r.error());
        return coreutils::exit_code::kFailure;
    }

    while (!abort_now && (s1.has_current || s2.has_current)) {
        int cmp = 0;
        if (!s1.has_current) {
            cmp = 1;
        } else if (!s2.has_current) {
            cmp = -1;
        } else {
            const int c = s1.current.compare(s2.current);
            cmp = (c < 0) ? -1 : (c > 0 ? 1 : 0);
        }

        if (cmp < 0) {
            ++total1;
            if (!opts.suppress_col1) {
                if (auto r = writer.write_line(col1_prefix, s1.current, opts.line_delim); !r) {
                    coreutils::error_msg(prog, "write error: {}", r.error());
                    return coreutils::exit_code::kFailure;
                }
            }
            if (auto r = advance_stream(s1, opts.line_delim, opts.order_check, prog, saw_disorder, abort_now); !r) {
                coreutils::error_msg(prog, "{}", r.error());
                return coreutils::exit_code::kFailure;
            }
        } else if (cmp > 0) {
            ++total2;
            if (!opts.suppress_col2) {
                if (auto r = writer.write_line(col2_prefix, s2.current, opts.line_delim); !r) {
                    coreutils::error_msg(prog, "write error: {}", r.error());
                    return coreutils::exit_code::kFailure;
                }
            }
            if (auto r = advance_stream(s2, opts.line_delim, opts.order_check, prog, saw_disorder, abort_now); !r) {
                coreutils::error_msg(prog, "{}", r.error());
                return coreutils::exit_code::kFailure;
            }
        } else {
            ++total3;
            if (!opts.suppress_col3) {
                if (auto r = writer.write_line(col3_prefix, s1.current, opts.line_delim); !r) {
                    coreutils::error_msg(prog, "write error: {}", r.error());
                    return coreutils::exit_code::kFailure;
                }
            }
            if (auto r = advance_stream(s1, opts.line_delim, opts.order_check, prog, saw_disorder, abort_now); !r) {
                coreutils::error_msg(prog, "{}", r.error());
                return coreutils::exit_code::kFailure;
            }
            if (!abort_now) {
                if (auto r = advance_stream(s2, opts.line_delim, opts.order_check, prog, saw_disorder, abort_now); !r) {
                    coreutils::error_msg(prog, "{}", r.error());
                    return coreutils::exit_code::kFailure;
                }
            }
        }
    }

    if (!abort_now && opts.show_total) {
        const std::string summary = std::format("{}{}{}{}{}{}total",
            total1, opts.output_delim,
            total2, opts.output_delim,
            total3, opts.output_delim);
        if (auto r = writer.write_line("", summary, opts.line_delim); !r) {
            coreutils::error_msg(prog, "write error: {}", r.error());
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
