// seq.cpp - Print a sequence of numbers
//
// Modern C++26 implementation of GNU `seq`.
//
// Key C++26 & design concepts demonstrated:
// - Exact fixed-point decimal sequence engine (using `std::int64_t` fast path with
//   `coreutils::math::BigInt` arbitrary-precision fallback) to completely eliminate
//   floating-point drift on integer and decimal sequences (e.g. `seq 0 0.1 1.0`).
// - High-precision `long double` fallback for `-f/--format` printf-style formatting
//   and scientific notation inputs.
// - Accurate GNU `-w/--equal-width` padding, `-s/--separator`, negative number
//   operand parsing, and 64 KiB buffered output.

#include "coreutils/args.hpp"
#include "coreutils/bigint.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "seq";

struct SeqOptions {
    std::optional<std::string> format_str = std::nullopt;
    std::string separator = "\n";
    bool equal_width = false;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... LAST", prog);
    std::println("  or:  {} [OPTION]... FIRST LAST", prog);
    std::println("  or:  {} [OPTION]... FIRST INCREMENT LAST", prog);
    std::println("Print numbers from FIRST to LAST, in steps of INCREMENT.");
    std::println("");
    std::println("  -f, --format=FORMAT      use printf style floating-point FORMAT");
    std::println("  -s, --separator=STRING   use STRING to separate numbers (default: \\n)");
    std::println("  -w, --equal-width        equalize width by padding with leading zeroes");
    std::println("      --help               display this help and exit");
    std::println("      --version            output version information and exit");
    std::println("");
    std::println("If FIRST or INCREMENT is omitted, it defaults to 1.");
}

[[nodiscard]] constexpr bool is_digit_ascii(unsigned char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

[[nodiscard]] bool looks_like_negative_number(std::string_view arg) noexcept {
    if (arg.size() < 2 || arg[0] != '-') return false;
    const unsigned char c1 = static_cast<unsigned char>(arg[1]);
    return is_digit_ascii(c1) || c1 == '.';
}

// Validate a GNU seq printf format string: must contain exactly one floating-point conversion
// specifier (%[flags][width][.prec][eEfFgGaA]) and any number of %%.
// Returns a sanitized format string with 'L' length modifier inserted for `long double`.
[[nodiscard]] std::expected<std::string, std::string>
validate_and_adapt_format(std::string_view fmt) {
    std::string out;
    out.reserve(fmt.size() + 2);
    int spec_count = 0;

    for (std::size_t i = 0; i < fmt.size(); ) {
        if (fmt[i] != '%') {
            out.push_back(fmt[i++]);
            continue;
        }
        if (i + 1 < fmt.size() && fmt[i + 1] == '%') {
            out.append("%%");
            i += 2;
            continue;
        }

        const std::size_t start = i;
        ++i; // skip '%'
        // Flags: '-', '+', ' ', '#', '0', '\''
        while (i < fmt.size() &&
               (fmt[i] == '-' || fmt[i] == '+' || fmt[i] == ' ' ||
                fmt[i] == '#' || fmt[i] == '0' || fmt[i] == '\'')) {
            ++i;
        }
        // Width
        while (i < fmt.size() && is_digit_ascii(static_cast<unsigned char>(fmt[i]))) {
            ++i;
        }
        // Precision
        if (i < fmt.size() && fmt[i] == '.') {
            ++i;
            while (i < fmt.size() && is_digit_ascii(static_cast<unsigned char>(fmt[i]))) {
                ++i;
            }
        }
        // Optional existing 'L'
        bool has_L = false;
        if (i < fmt.size() && fmt[i] == 'L') {
            has_L = true;
            ++i;
        }
        if (i >= fmt.size()) {
            return std::unexpected(std::format("format '{}' ends in %", fmt));
        }
        const char conv = fmt[i++];
        switch (conv) {
            case 'e': case 'E': case 'f': case 'F':
            case 'g': case 'G': case 'a': case 'A':
                break;
            default:
                return std::unexpected(std::format("format '{}' has unknown %{} directive", fmt, conv));
        }
        ++spec_count;
        if (spec_count > 1) {
            return std::unexpected(std::format("format '{}' has too many % directives", fmt));
        }
        out.append(fmt.substr(start, (i - 1) - start));
        if (!has_L) out.push_back('L');
        out.push_back(conv);
    }

    if (spec_count == 0) {
        return std::unexpected(std::format("format '{}' has no % directive", fmt));
    }
    return out;
}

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

// Parsed fixed-point decimal representation (exact, no scientific notation)
struct ExactDecimal {
    bool negative = false;
    std::string int_digits;  // canonical (at least "0" if frac empty, leading zeros stripped)
    std::string frac_digits; // raw fractional digits preserved for precision
    std::size_t raw_width = 0;

    [[nodiscard]] std::size_t scale() const noexcept { return frac_digits.size(); }
};

[[nodiscard]] std::optional<ExactDecimal> try_parse_exact_decimal(std::string_view raw) {
    // Trim leading whitespace
    std::size_t i = 0;
    while (i < raw.size() && std::isspace(static_cast<unsigned char>(raw[i]))) ++i;
    std::string_view s = raw.substr(i);
    if (s.empty()) return std::nullopt;

    ExactDecimal d{};
    d.raw_width = s.size();
    std::size_t pos = 0;
    if (s[pos] == '-') {
        d.negative = true;
        ++pos;
    } else if (s[pos] == '+') {
        ++pos;
    }

    std::size_t int_start = pos;
    while (pos < s.size() && is_digit_ascii(static_cast<unsigned char>(s[pos]))) ++pos;
    std::string_view int_part = s.substr(int_start, pos - int_start);

    std::string_view frac_part;
    if (pos < s.size() && s[pos] == '.') {
        ++pos;
        std::size_t frac_start = pos;
        while (pos < s.size() && is_digit_ascii(static_cast<unsigned char>(s[pos]))) ++pos;
        frac_part = s.substr(frac_start, pos - frac_start);
    }

    if (pos != s.size()) return std::nullopt; // has exponent or invalid chars
    if (int_part.empty() && frac_part.empty()) return std::nullopt;

    // Strip leading zeros from int_part
    std::size_t nz = 0;
    while (nz < int_part.size() && int_part[nz] == '0') ++nz;
    d.int_digits = std::string(int_part.substr(nz));
    if (d.int_digits.empty()) d.int_digits = "0";
    d.frac_digits = std::string(frac_part);

    // Canonicalize -0 to +0
    bool all_zero = (d.int_digits == "0") &&
        std::ranges::all_of(d.frac_digits, [](char c) { return c == '0'; });
    if (all_zero) d.negative = false;

    return d;
}

[[nodiscard]] coreutils::math::BigInt to_scaled_bigint(const ExactDecimal& d, std::size_t target_scale) {
    std::string digits;
    digits.reserve(d.int_digits.size() + target_scale);
    digits += d.int_digits;
    digits += d.frac_digits;
    if (target_scale > d.frac_digits.size()) {
        digits.append(target_scale - d.frac_digits.size(), '0');
    }
    // Strip leading zeros so Boost cpp_int never treats the string as octal
    std::size_t nz = 0;
    while (nz + 1 < digits.size() && digits[nz] == '0') ++nz;
    std::string canonical;
    if (d.negative && !(nz + 1 == digits.size() && digits[nz] == '0')) {
        canonical.push_back('-');
    }
    canonical.append(digits.data() + nz, digits.size() - nz);
    auto parsed = coreutils::math::parse_bigint(canonical);
    return parsed ? *parsed : coreutils::math::BigInt(std::int64_t{0});
}

[[nodiscard]] std::string format_scaled_bigint(const coreutils::math::BigInt& val,
                                               std::size_t scale,
                                               std::size_t min_width) {
    std::string raw = coreutils::math::to_string(val);
    bool neg = false;
    std::string_view digits = raw;
    if (!digits.empty() && digits[0] == '-') {
        neg = true;
        digits.remove_prefix(1);
    }

    std::string body;
    if (scale == 0) {
        body.assign(digits);
    } else {
        if (digits.size() <= scale) {
            body = "0.";
            body.append(scale - digits.size(), '0');
            body.append(digits);
        } else {
            const std::size_t split = digits.size() - scale;
            body.append(digits.substr(0, split));
            body.push_back('.');
            body.append(digits.substr(split));
        }
    }

    const std::size_t total_len = body.size() + (neg ? 1 : 0);
    if (total_len >= min_width) {
        return neg ? ("-" + body) : body;
    }
    std::string out;
    out.reserve(min_width);
    if (neg) out.push_back('-');
    out.append(min_width - total_len, '0');
    out.append(body);
    return out;
}

[[nodiscard]] bool bigint_fits_int64(const coreutils::math::BigInt& v, std::int64_t& out) noexcept {
    static const coreutils::math::BigInt kMin(std::numeric_limits<std::int64_t>::min());
    static const coreutils::math::BigInt kMax(std::numeric_limits<std::int64_t>::max());
    if (v < kMin || v > kMax) return false;
    auto parsed = coreutils::parse::parse_int64(coreutils::math::to_string(v));
    if (!parsed) return false;
    out = *parsed;
    return true;
}

[[nodiscard]] std::string format_scaled_i64(std::int64_t val, std::size_t scale, std::size_t min_width) {
    const bool neg = val < 0;
    const std::uint64_t mag = neg
        ? (static_cast<std::uint64_t>(-(val + 1)) + 1ULL)
        : static_cast<std::uint64_t>(val);
    std::string digits = std::to_string(mag);

    std::string body;
    if (scale == 0) {
        body = std::move(digits);
    } else if (digits.size() <= scale) {
        body = "0.";
        body.append(scale - digits.size(), '0');
        body.append(digits);
    } else {
        const std::size_t split = digits.size() - scale;
        body.append(digits.data(), split);
        body.push_back('.');
        body.append(digits.data() + split, scale);
    }

    const std::size_t total_len = body.size() + (neg ? 1 : 0);
    if (total_len >= min_width) {
        return neg ? ("-" + body) : body;
    }
    std::string out;
    out.reserve(min_width);
    if (neg) out.push_back('-');
    out.append(min_width - total_len, '0');
    out.append(body);
    return out;
}

struct ParsedFloat {
    long double value = 0.0L;
    int precision = 0;
    std::size_t width = 0;
    bool has_exponent = false;
};

[[nodiscard]] std::expected<ParsedFloat, std::string> parse_float_operand(std::string_view raw) {
    std::size_t i = 0;
    while (i < raw.size() && std::isspace(static_cast<unsigned char>(raw[i]))) ++i;
    std::string s(raw.substr(i));
    if (s.empty()) {
        return std::unexpected(std::format("invalid floating point argument: '{}'", raw));
    }
    char* endptr = nullptr;
    errno = 0;
    long double val = std::strtold(s.c_str(), &endptr);
    if (endptr == s.c_str() || *endptr != '\0') {
        return std::unexpected(std::format("invalid floating point argument: '{}'", raw));
    }
    if (std::isnan(val)) {
        return std::unexpected(std::format("invalid 'not-a-number' argument: '{}'", raw));
    }

    ParsedFloat pf{};
    pf.value = val;
    pf.width = s.size();

    const std::size_t exp_pos = s.find_first_of("eEpP");
    pf.has_exponent = (exp_pos != std::string::npos);
    const std::size_t dot_pos = s.find('.');
    if (dot_pos != std::string::npos && (exp_pos == std::string::npos || dot_pos < exp_pos)) {
        const std::size_t frac_end = (exp_pos == std::string::npos) ? s.size() : exp_pos;
        pf.precision = static_cast<int>(frac_end - dot_pos - 1);
    }
    if (pf.has_exponent) {
        long exp_val = std::strtol(s.c_str() + exp_pos + 1, nullptr, 10);
        if (exp_val < 0) {
            pf.precision = std::max(0, pf.precision - static_cast<int>(exp_val));
        } else {
            pf.precision = std::max(0, pf.precision - static_cast<int>(exp_val));
        }
    }
    return pf;
}

[[nodiscard]] std::string snprintf_ld(const std::string& fmt, long double val) {
    char stack_buf[128];
    const int needed = std::snprintf(stack_buf, sizeof(stack_buf), fmt.c_str(), val);
    if (needed < 0) return {};
    if (static_cast<std::size_t>(needed) < sizeof(stack_buf)) {
        return std::string(stack_buf, static_cast<std::size_t>(needed));
    }
    std::string heap_buf(static_cast<std::size_t>(needed) + 1, '\0');
    std::snprintf(heap_buf.data(), heap_buf.size(), fmt.c_str(), val);
    heap_buf.resize(static_cast<std::size_t>(needed));
    return heap_buf;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    SeqOptions opts{};
    std::vector<std::string> operands;
    bool end_of_options = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (end_of_options) {
            operands.emplace_back(arg);
            continue;
        }
        if (arg == "--") {
            end_of_options = true;
            continue;
        }
        if (arg == "--help") {
            print_help(prog);
            return coreutils::exit_code::kSuccess;
        }
        if (arg == "--version") {
            coreutils::print_version(kProgramFallback);
            return coreutils::exit_code::kSuccess;
        }
        if (arg.starts_with("--format=")) {
            opts.format_str = std::string(arg.substr(9));
            continue;
        }
        if (arg == "--format") {
            if (i + 1 >= argc) {
                coreutils::error_msg(prog, "option '--format' requires an argument");
                coreutils::print_try_help(prog);
                return coreutils::exit_code::kFailure;
            }
            opts.format_str = argv[++i];
            continue;
        }
        if (arg.starts_with("--separator=")) {
            opts.separator = std::string(arg.substr(12));
            continue;
        }
        if (arg == "--separator") {
            if (i + 1 >= argc) {
                coreutils::error_msg(prog, "option '--separator' requires an argument");
                coreutils::print_try_help(prog);
                return coreutils::exit_code::kFailure;
            }
            opts.separator = argv[++i];
            continue;
        }
        if (arg == "--equal-width") {
            opts.equal_width = true;
            continue;
        }
        if (arg.size() >= 2 && arg[0] == '-' && arg[1] != '-' && !looks_like_negative_number(arg)) {
            for (std::size_t j = 1; j < arg.size(); ++j) {
                const char ch = arg[j];
                if (ch == 'w') {
                    opts.equal_width = true;
                } else if (ch == 'f') {
                    if (j + 1 < arg.size()) {
                        opts.format_str = std::string(arg.substr(j + 1));
                    } else if (i + 1 < argc) {
                        opts.format_str = argv[++i];
                    } else {
                        coreutils::error_msg(prog, "option requires an argument -- 'f'");
                        coreutils::print_try_help(prog);
                        return coreutils::exit_code::kFailure;
                    }
                    break;
                } else if (ch == 's') {
                    if (j + 1 < arg.size()) {
                        opts.separator = std::string(arg.substr(j + 1));
                    } else if (i + 1 < argc) {
                        opts.separator = argv[++i];
                    } else {
                        coreutils::error_msg(prog, "option requires an argument -- 's'");
                        coreutils::print_try_help(prog);
                        return coreutils::exit_code::kFailure;
                    }
                    break;
                } else {
                    coreutils::error_msg(prog, "invalid option -- '{}'", ch);
                    coreutils::print_try_help(prog);
                    return coreutils::exit_code::kFailure;
                }
            }
            continue;
        }
        if (arg.starts_with("--")) {
            coreutils::error_msg(prog, "unrecognized option '{}'", arg);
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        // Operand (including negative numbers)
        operands.emplace_back(arg);
        end_of_options = true;
    }

    if (operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (operands.size() > 3) {
        coreutils::error_msg(prog, "extra operand '{}'", operands[3]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (opts.format_str && opts.equal_width) {
        coreutils::error_msg(prog, "format string may not be specified when printing equal width strings");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const std::string_view first_str = (operands.size() >= 2) ? std::string_view(operands[0]) : "1";
    const std::string_view inc_str   = (operands.size() == 3) ? std::string_view(operands[1]) : "1";
    const std::string_view last_str  = operands.back();

    BufferedWriter writer(stdout);

    // Path 1: Exact fixed-point decimal engine (no -f, all operands exact decimal)
    if (!opts.format_str) {
        auto d_first = try_parse_exact_decimal(first_str);
        auto d_inc   = try_parse_exact_decimal(inc_str);
        auto d_last  = try_parse_exact_decimal(last_str);

        if (d_first && d_inc && d_last) {
            const std::size_t out_scale = std::max(d_first->scale(), d_inc->scale());
            const std::size_t calc_scale = std::max(out_scale, d_last->scale());

            const auto zero = coreutils::math::BigInt(std::int64_t{0});
            const auto b_first = to_scaled_bigint(*d_first, calc_scale);
            const auto b_inc   = to_scaled_bigint(*d_inc, calc_scale);
            const auto b_last  = to_scaled_bigint(*d_last, calc_scale);

            if (b_inc == zero) {
                coreutils::error_msg(prog, "invalid Zero increment value: '{}'", inc_str);
                coreutils::print_try_help(prog);
                return coreutils::exit_code::kFailure;
            }

            const bool increasing = (b_inc > zero);
            if ((increasing && b_first > b_last) || (!increasing && b_first < b_last)) {
                return coreutils::exit_code::kSuccess;
            }

            // Compute exact last emitted value for -w width calculation
            const coreutils::math::BigInt diff = increasing ? coreutils::math::BigInt(b_last - b_first)
                                                            : coreutils::math::BigInt(b_first - b_last);
            const coreutils::math::BigInt abs_inc = increasing ? b_inc : coreutils::math::BigInt(-b_inc);
            const coreutils::math::BigInt steps = diff / abs_inc;
            const coreutils::math::BigInt b_final = b_first + steps * b_inc;

            // Output values have precision `out_scale`, so divide by 10^(calc_scale - out_scale)
            coreutils::math::BigInt scale_div(std::int64_t{1});
            for (std::size_t k = out_scale; k < calc_scale; ++k) {
                scale_div *= coreutils::math::BigInt(std::int64_t{10});
            }
            const coreutils::math::BigInt out_first = b_first / scale_div;
            const coreutils::math::BigInt out_inc   = b_inc / scale_div;
            const coreutils::math::BigInt out_final = b_final / scale_div;

            std::size_t min_width = 0;
            if (opts.equal_width) {
                const std::string s1 = format_scaled_bigint(out_first, out_scale, 0);
                const std::string s2 = format_scaled_bigint(out_final, out_scale, 0);
                min_width = std::max(s1.size(), s2.size());
            }

            // Fast int64 loop when values fit cleanly inside int64_t
            std::int64_t i_cur = 0, i_inc = 0, i_final = 0;
            if (bigint_fits_int64(out_first, i_cur) &&
                bigint_fits_int64(out_inc, i_inc) &&
                bigint_fits_int64(out_final, i_final) &&
                (i_inc > 0 ? (i_final <= std::numeric_limits<std::int64_t>::max() - i_inc)
                           : (i_final >= std::numeric_limits<std::int64_t>::min() - i_inc))) {
                bool first_elem = true;
                for (std::int64_t v = i_cur; increasing ? (v <= i_final) : (v >= i_final); v += i_inc) {
                    if (!first_elem) {
                        if (auto r = writer.append(opts.separator); !r) {
                            coreutils::error_msg(prog, "write error: {}", r.error());
                            return coreutils::exit_code::kFailure;
                        }
                    }
                    first_elem = false;
                    const std::string formatted = format_scaled_i64(v, out_scale, min_width);
                    if (auto r = writer.append(formatted); !r) {
                        coreutils::error_msg(prog, "write error: {}", r.error());
                        return coreutils::exit_code::kFailure;
                    }
                }
            } else {
                bool first_elem = true;
                for (auto v = out_first; increasing ? (v <= out_final) : (v >= out_final); v += out_inc) {
                    if (!first_elem) {
                        if (auto r = writer.append(opts.separator); !r) {
                            coreutils::error_msg(prog, "write error: {}", r.error());
                            return coreutils::exit_code::kFailure;
                        }
                    }
                    first_elem = false;
                    const std::string formatted = format_scaled_bigint(v, out_scale, min_width);
                    if (auto r = writer.append(formatted); !r) {
                        coreutils::error_msg(prog, "write error: {}", r.error());
                        return coreutils::exit_code::kFailure;
                    }
                }
            }

            if (auto r = writer.append("\n"); !r) {
                coreutils::error_msg(prog, "write error: {}", r.error());
                return coreutils::exit_code::kFailure;
            }
            if (auto r = writer.flush(); !r) {
                coreutils::error_msg(prog, "write error: {}", r.error());
                return coreutils::exit_code::kFailure;
            }
            return coreutils::exit_code::kSuccess;
        }
    }

    // Path 2: General long double engine (-f or scientific notation / inf)
    auto pf_first = parse_float_operand(first_str);
    if (!pf_first) {
        coreutils::error_msg(prog, "{}", pf_first.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    auto pf_inc = parse_float_operand(inc_str);
    if (!pf_inc) {
        coreutils::error_msg(prog, "{}", pf_inc.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    auto pf_last = parse_float_operand(last_str);
    if (!pf_last) {
        coreutils::error_msg(prog, "{}", pf_last.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (pf_inc->value == 0.0L) {
        coreutils::error_msg(prog, "invalid Zero increment value: '{}'", inc_str);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    std::string printf_fmt;
    if (opts.format_str) {
        auto adapted = validate_and_adapt_format(*opts.format_str);
        if (!adapted) {
            coreutils::error_msg(prog, "{}", adapted.error());
            return coreutils::exit_code::kFailure;
        }
        printf_fmt = std::move(*adapted);
    } else {
        const int prec = std::max(pf_first->precision, pf_inc->precision);
        if (opts.equal_width && std::isfinite(pf_first->value) && std::isfinite(pf_last->value)) {
            const std::string base_fmt = std::format("%.{}Lf", prec);
            const std::string s1 = snprintf_ld(base_fmt, pf_first->value);
            const std::string s2 = snprintf_ld(base_fmt, pf_last->value);
            const std::size_t width = std::max(s1.size(), s2.size());
            printf_fmt = std::format("%0{}.{}Lf", width, prec);
        } else if (pf_first->has_exponent || pf_inc->has_exponent || pf_last->has_exponent) {
            printf_fmt = "%Lg";
        } else {
            printf_fmt = std::format("%.{}Lf", prec);
        }
    }

    const long double first = pf_first->value;
    const long double inc   = pf_inc->value;
    const long double last  = pf_last->value;
    const bool increasing = (inc > 0.0L);

    if ((increasing && first > last) || (!increasing && first < last)) {
        return coreutils::exit_code::kSuccess;
    }

    bool emitted = false;
    for (std::uint64_t step = 0; ; ++step) {
        const long double val = first + static_cast<long double>(step) * inc;
        const bool out_of_bounds = increasing ? (val > last) : (val < last);
        if (out_of_bounds) {
            // Tolerance check for binary floating-point rounding on final endpoint
            const long double eps = std::fabsl(inc) * 1e-12L;
            if (std::fabsl(val - last) <= eps) {
                const std::string formatted = snprintf_ld(printf_fmt, last);
                if (emitted) {
                    if (auto r = writer.append(opts.separator); !r) {
                        coreutils::error_msg(prog, "write error: {}", r.error());
                        return coreutils::exit_code::kFailure;
                    }
                }
                emitted = true;
                if (auto r = writer.append(formatted); !r) {
                    coreutils::error_msg(prog, "write error: {}", r.error());
                    return coreutils::exit_code::kFailure;
                }
            }
            break;
        }
        if (emitted) {
            if (auto r = writer.append(opts.separator); !r) {
                coreutils::error_msg(prog, "write error: {}", r.error());
                return coreutils::exit_code::kFailure;
            }
        }
        emitted = true;
        const std::string formatted = snprintf_ld(printf_fmt, val);
        if (auto r = writer.append(formatted); !r) {
            coreutils::error_msg(prog, "write error: {}", r.error());
            return coreutils::exit_code::kFailure;
        }
        if (!std::isfinite(val)) break;
        if (step > 0 && val == first + static_cast<long double>(step - 1) * inc) break;
    }

    if (emitted) {
        if (auto r = writer.append("\n"); !r) {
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
