// numfmt.cpp - Convert numbers from/to human-readable strings
//
// Modern C++26 implementation of GNU `numfmt`.
//
// Key C++26 & design concepts demonstrated:
// - Full GNU unit scaling (`--from=none|auto|si|iec|iec-i`, `--to=none|si|iec|iec-i`,
//   `--from-unit=N`, `--to-unit=N`) with all 5 rounding modes (`up`, `down`,
//   `from-zero`, `towards-zero`, `nearest`).
// - Field range selection (`--field=FIELDS`), custom delimiter (`-d/--delimiter`),
//   header passthrough (`--header[=N]`), printf formatting (`--format`), padding
//   (`--padding`), suffixes (`--suffix`), error policies (`--invalid`), and `-z`.
// - High-precision `long double` scaling with clean negative-number CLI operand handling.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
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

constexpr std::string_view kProgramFallback = "numfmt";
constexpr int kExitConversionError = 2;

enum class ScaleType {
    None,
    Auto,
    Si,
    Iec,
    IecI,
};

enum class RoundMethod {
    Up,
    Down,
    FromZero,
    TowardsZero,
    Nearest,
};

enum class InvalidMode {
    Abort,
    Fail,
    Warn,
    Ignore,
};

struct FieldRange {
    std::size_t lo = 1; // 1-based inclusive
    std::size_t hi = std::numeric_limits<std::size_t>::max(); // 1-based inclusive
};

struct FormatInfo {
    std::string prefix;
    std::string suffix;
    std::optional<int> width;
    std::optional<int> precision;
    bool left_align = false;
    bool zero_pad = false;
    bool grouping = false;
};

struct NumfmtOptions {
    ScaleType scale_from = ScaleType::None;
    ScaleType scale_to = ScaleType::None;
    std::uint64_t from_unit = 1;
    std::uint64_t to_unit = 1;
    RoundMethod round_method = RoundMethod::FromZero;
    InvalidMode invalid_mode = InvalidMode::Abort;
    std::optional<std::int64_t> padding = std::nullopt;
    std::string suffix;
    std::optional<FormatInfo> format_info = std::nullopt;
    std::vector<FieldRange> fields;
    std::optional<char> delimiter = std::nullopt;
    std::uint64_t header_lines = 0;
    char line_delim = '\n';
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [NUMBER]...", prog);
    std::println("Reformat NUMBER(s), or the numbers from standard input if none are specified.");
    std::println("");
    std::println("  -d, --delimiter=X    use X instead of whitespace for field delimiter");
    std::println("      --field=FIELDS   replace the numbers in these input fields (default=1)");
    std::println("      --format=FORMAT  use printf style floating-point FORMAT");
    std::println("      --from=UNIT      auto-scale input numbers to UNITs (none, auto, si, iec, iec-i)");
    std::println("      --from-unit=N    specify the input unit size (instead of the default 1)");
    std::println("      --header[=N]     print (without converting) the first N header lines (default 1)");
    std::println("      --invalid=MODE   failure mode for invalid numbers: abort, fail, warn, ignore");
    std::println("      --padding=N      pad the output to N characters; positive right-aligns,");
    std::println("                         negative left-aligns");
    std::println("      --round=METHOD   use METHOD for rounding: up, down, from-zero, towards-zero, nearest");
    std::println("      --suffix=SUFFIX  add SUFFIX to output numbers, and accept optional SUFFIX in input");
    std::println("      --to=UNIT        auto-scale output numbers to UNITs (none, si, iec, iec-i)");
    std::println("      --to-unit=N      the output unit size (instead of the default 1)");
    std::println("  -z, --zero-terminated  line delimiter is NUL, not newline");
    std::println("      --help           display this help and exit");
    std::println("      --version        output version information and exit");
}

inline constexpr std::array<char, 11> kSuffixLetters = {
    '\0', 'K', 'M', 'G', 'T', 'P', 'E', 'Z', 'Y', 'R', 'Q'
};

[[nodiscard]] int suffix_power(char ch) noexcept {
    for (int i = 1; i <= 10; ++i) {
        if (kSuffixLetters[static_cast<std::size_t>(i)] == ch) return i;
    }
    return 0;
}

[[nodiscard]] std::expected<ScaleType, std::string> parse_scale(std::string_view s, bool allow_auto) {
    if (s == "none") return ScaleType::None;
    if (s == "auto" && allow_auto) return ScaleType::Auto;
    if (s == "si") return ScaleType::Si;
    if (s == "iec") return ScaleType::Iec;
    if (s == "iec-i") return ScaleType::IecI;
    return std::unexpected(std::format("invalid unit '{}'", s));
}

[[nodiscard]] std::expected<RoundMethod, std::string> parse_round(std::string_view s) {
    if (s == "up") return RoundMethod::Up;
    if (s == "down") return RoundMethod::Down;
    if (s == "from-zero") return RoundMethod::FromZero;
    if (s == "towards-zero") return RoundMethod::TowardsZero;
    if (s == "nearest") return RoundMethod::Nearest;
    return std::unexpected(std::format("invalid rounding method '{}'", s));
}

[[nodiscard]] std::expected<InvalidMode, std::string> parse_invalid(std::string_view s) {
    if (s == "abort") return InvalidMode::Abort;
    if (s == "fail") return InvalidMode::Fail;
    if (s == "warn") return InvalidMode::Warn;
    if (s == "ignore") return InvalidMode::Ignore;
    return std::unexpected(std::format("invalid mode '{}'", s));
}

[[nodiscard]] std::expected<std::vector<FieldRange>, std::string> parse_fields(std::string_view spec) {
    std::vector<FieldRange> out;
    if (spec.empty()) return std::unexpected("empty field specification");

    std::size_t i = 0;
    while (i < spec.size()) {
        std::size_t end = spec.find(',', i);
        if (end == std::string_view::npos) end = spec.size();
        std::string_view part = spec.substr(i, end - i);
        if (part.empty()) return std::unexpected(std::format("invalid field range '{}'", spec));

        if (part == "-") {
            out.push_back(FieldRange{1, std::numeric_limits<std::size_t>::max()});
        } else {
            const std::size_t dash = part.find('-');
            if (dash == std::string_view::npos) {
                auto v = coreutils::parse::parse_uint64(part);
                if (!v || *v == 0) return std::unexpected(std::format("invalid field value '{}'", part));
                out.push_back(FieldRange{static_cast<std::size_t>(*v), static_cast<std::size_t>(*v)});
            } else {
                std::size_t lo = 1;
                std::size_t hi = std::numeric_limits<std::size_t>::max();
                if (dash > 0) {
                    auto v = coreutils::parse::parse_uint64(part.substr(0, dash));
                    if (!v || *v == 0) return std::unexpected(std::format("invalid field range '{}'", part));
                    lo = static_cast<std::size_t>(*v);
                }
                if (dash + 1 < part.size()) {
                    auto v = coreutils::parse::parse_uint64(part.substr(dash + 1));
                    if (!v || *v == 0) return std::unexpected(std::format("invalid field range '{}'", part));
                    hi = static_cast<std::size_t>(*v);
                }
                if (lo > hi) return std::unexpected(std::format("invalid decreasing range '{}'", part));
                out.push_back(FieldRange{lo, hi});
            }
        }
        i = (end == spec.size()) ? end : (end + 1);
    }
    return out;
}

[[nodiscard]] bool is_field_selected(std::size_t field_1based, const std::vector<FieldRange>& ranges) noexcept {
    if (ranges.empty()) return field_1based == 1;
    for (const auto& r : ranges) {
        if (field_1based >= r.lo && field_1based <= r.hi) return true;
    }
    return false;
}

[[nodiscard]] std::expected<FormatInfo, std::string> parse_format(std::string_view fmt) {
    FormatInfo info{};
    int spec_count = 0;
    std::string* target = &info.prefix;

    for (std::size_t i = 0; i < fmt.size(); ) {
        if (fmt[i] != '%') {
            target->push_back(fmt[i++]);
            continue;
        }
        if (i + 1 < fmt.size() && fmt[i + 1] == '%') {
            target->push_back('%');
            i += 2;
            continue;
        }
        ++spec_count;
        if (spec_count > 1) {
            return std::unexpected(std::format("format '{}' has too many % directives", fmt));
        }
        ++i;
        while (i < fmt.size() && (fmt[i] == '-' || fmt[i] == '0' || fmt[i] == '\'' || fmt[i] == ' ')) {
            if (fmt[i] == '-') info.left_align = true;
            else if (fmt[i] == '0') info.zero_pad = true;
            else if (fmt[i] == '\'') info.grouping = true;
            ++i;
        }
        if (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i]))) {
            std::size_t wstart = i;
            while (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i]))) ++i;
            auto w = coreutils::parse::parse_int64(fmt.substr(wstart, i - wstart));
            if (!w) return std::unexpected(std::format("invalid width in format '{}'", fmt));
            info.width = static_cast<int>(*w);
        }
        if (i < fmt.size() && fmt[i] == '.') {
            ++i;
            std::size_t pstart = i;
            while (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i]))) ++i;
            if (i == pstart) {
                info.precision = 0;
            } else {
                auto p = coreutils::parse::parse_int64(fmt.substr(pstart, i - pstart));
                if (!p) return std::unexpected(std::format("invalid precision in format '{}'", fmt));
                info.precision = static_cast<int>(*p);
            }
        }
        if (i >= fmt.size() || fmt[i] != 'f') {
            return std::unexpected(std::format("invalid format '{}', directive must be %f", fmt));
        }
        ++i;
        target = &info.suffix;
    }

    if (spec_count == 0) {
        return std::unexpected(std::format("format '{}' has no % directive", fmt));
    }
    return info;
}

[[nodiscard]] long double round_scaled(long double val, int precision, RoundMethod method) noexcept {
    const long double factor = std::pow(10.0L, static_cast<long double>(precision));
    const long double scaled = val * factor;
    // Small tolerance for binary floating-point representation noise (e.g. 1.2 * 10 = 12.0000000000000001)
    constexpr long double kEps = 1e-12L;
    long double rounded = 0.0L;
    switch (method) {
        case RoundMethod::Up:
            rounded = std::ceill(scaled - kEps);
            break;
        case RoundMethod::Down:
            rounded = std::floorl(scaled + kEps);
            break;
        case RoundMethod::FromZero:
            rounded = (scaled >= 0.0L) ? std::ceill(scaled - kEps) : std::floorl(scaled + kEps);
            break;
        case RoundMethod::TowardsZero:
            rounded = (scaled >= 0.0L) ? std::floorl(scaled + kEps) : std::ceill(scaled - kEps);
            break;
        case RoundMethod::Nearest:
            rounded = (scaled >= 0.0L) ? std::floorl(scaled + 0.5L + kEps) : std::ceill(scaled - 0.5L - kEps);
            break;
    }
    long double res = rounded / factor;
    if (res == 0.0L) res = 0.0L; // avoid -0.0
    return res;
}

[[nodiscard]] std::string add_thousands_grouping(std::string_view num) {
    bool neg = false;
    if (!num.empty() && num[0] == '-') {
        neg = true;
        num.remove_prefix(1);
    }
    const std::size_t dot = num.find('.');
    const std::string_view int_part = (dot == std::string_view::npos) ? num : num.substr(0, dot);
    const std::string_view frac_part = (dot == std::string_view::npos) ? std::string_view{} : num.substr(dot);

    std::string out;
    if (neg) out.push_back('-');
    for (std::size_t i = 0; i < int_part.size(); ++i) {
        if (i > 0 && (int_part.size() - i) % 3 == 0) out.push_back(',');
        out.push_back(int_part[i]);
    }
    out.append(frac_part);
    return out;
}

[[nodiscard]] std::expected<std::string, std::string>
convert_number(std::string_view token, const NumfmtOptions& opts, std::size_t auto_pad_width) {
    // Trim leading/trailing blanks inside token
    std::size_t lead = 0;
    while (lead < token.size() && (token[lead] == ' ' || token[lead] == '\t')) ++lead;
    std::size_t trail = token.size();
    while (trail > lead && (token[trail - 1] == ' ' || token[trail - 1] == '\t')) --trail;
    std::string_view s = token.substr(lead, trail - lead);
    if (s.empty()) {
        return std::unexpected(std::format("invalid number: '{}'", token));
    }

    // Strip optional user suffix from input
    if (!opts.suffix.empty() && s.size() >= opts.suffix.size() && s.ends_with(opts.suffix)) {
        s.remove_suffix(opts.suffix.size());
    }

    // Parse sign + numeric digits + optional decimal point
    std::size_t pos = 0;
    bool neg = false;
    if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) {
        neg = (s[pos] == '-');
        ++pos;
    }
    const std::size_t num_start = pos;
    bool saw_digit = false;
    while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) {
        saw_digit = true;
        ++pos;
    }
    int input_prec = 0;
    if (pos < s.size() && s[pos] == '.') {
        ++pos;
        const std::size_t fstart = pos;
        while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) {
            saw_digit = true;
            ++pos;
        }
        input_prec = static_cast<int>(pos - fstart);
    }
    if (!saw_digit) {
        return std::unexpected(std::format("invalid number: '{}'", token));
    }

    std::string num_str(neg ? "-" : "");
    num_str.append(s.substr(num_start, pos - num_start));
    char* endptr = nullptr;
    errno = 0;
    long double val = std::strtold(num_str.c_str(), &endptr);
    if (endptr == num_str.c_str() || !std::isfinite(val)) {
        return std::unexpected(std::format("invalid number: '{}'", token));
    }

    // Parse input unit suffix
    std::string_view rem = s.substr(pos);
    if (!rem.empty()) {
        if (opts.scale_from == ScaleType::None) {
            return std::unexpected(std::format("invalid suffix in input: '{}'", token));
        }
        int power = suffix_power(rem[0]);
        if (power == 0) {
            return std::unexpected(std::format("invalid suffix in input: '{}'", token));
        }
        double base = 1000.0;
        if (opts.scale_from == ScaleType::Si) {
            if (rem.size() != 1) return std::unexpected(std::format("invalid suffix in input: '{}'", token));
            base = 1000.0;
        } else if (opts.scale_from == ScaleType::Iec) {
            if (rem.size() != 1) return std::unexpected(std::format("invalid suffix in input: '{}'", token));
            base = 1024.0;
        } else if (opts.scale_from == ScaleType::IecI) {
            if (rem.size() != 2 || rem[1] != 'i') {
                return std::unexpected(std::format("invalid suffix in input: '{}'", token));
            }
            base = 1024.0;
        } else if (opts.scale_from == ScaleType::Auto) {
            if (rem.size() == 1) {
                base = 1000.0;
            } else if (rem.size() == 2 && rem[1] == 'i') {
                base = 1024.0;
            } else {
                return std::unexpected(std::format("invalid suffix in input: '{}'", token));
            }
        }
        val *= std::pow(static_cast<long double>(base), static_cast<long double>(power));
    }

    // Apply from-unit and to-unit
    if (opts.from_unit != 1) {
        val *= static_cast<long double>(opts.from_unit);
    }
    if (opts.to_unit != 1) {
        val /= static_cast<long double>(opts.to_unit);
    }

    // Scale to output unit
    int out_power = 0;
    long double out_base = 1000.0L;
    if (opts.scale_to != ScaleType::None) {
        out_base = (opts.scale_to == ScaleType::Si) ? 1000.0L : 1024.0L;
        while (std::fabsl(val) >= out_base && out_power < 10) {
            val /= out_base;
            ++out_power;
        }
    }

    // Determine output precision
    int out_prec = 0;
    bool explicit_prec = opts.format_info && opts.format_info->precision.has_value();
    if (explicit_prec) {
        out_prec = *opts.format_info->precision;
    } else if (opts.scale_to == ScaleType::None) {
        out_prec = input_prec;
    } else if (out_power == 0) {
        out_prec = 0;
    } else {
        out_prec = (std::fabsl(val) < 10.0L) ? 1 : 0;
    }

    long double rounded = round_scaled(val, out_prec, opts.round_method);

    // Handle promotion if rounding pushed e.g. 9.96 -> 10.0 or 999.9 -> 1000.0
    if (opts.scale_to != ScaleType::None && !explicit_prec) {
        if (out_power > 0 && out_prec == 1 && std::fabsl(rounded) >= 10.0L) {
            out_prec = 0;
            rounded = round_scaled(val, 0, opts.round_method);
        }
        if (std::fabsl(rounded) >= out_base && out_power < 10) {
            val /= out_base;
            ++out_power;
            out_prec = (std::fabsl(val) < 10.0L) ? 1 : 0;
            rounded = round_scaled(val, out_prec, opts.round_method);
        }
    }

    char buf[256];
    const std::string fmt_spec = std::format("%.{}Lf", out_prec);
    std::snprintf(buf, sizeof(buf), fmt_spec.c_str(), rounded);
    std::string formatted(buf);

    if (opts.format_info && opts.format_info->grouping) {
        formatted = add_thousands_grouping(formatted);
    }

    if (out_power > 0) {
        formatted.push_back(kSuffixLetters[static_cast<std::size_t>(out_power)]);
        if (opts.scale_to == ScaleType::IecI) {
            formatted.push_back('i');
        }
    }
    if (!opts.suffix.empty()) {
        formatted += opts.suffix;
    }

    // Apply padding (from --padding, --format width, or auto-padding)
    std::int64_t pad = 0;
    bool zero_pad = false;
    if (opts.padding) {
        pad = *opts.padding;
    } else if (opts.format_info && opts.format_info->width) {
        pad = opts.format_info->left_align ? -(*opts.format_info->width) : *opts.format_info->width;
        zero_pad = opts.format_info->zero_pad && !opts.format_info->left_align;
    } else if (auto_pad_width > 0) {
        pad = static_cast<std::int64_t>(auto_pad_width);
    }

    if (pad != 0) {
        const std::size_t target_w = static_cast<std::size_t>(pad < 0 ? -pad : pad);
        if (formatted.size() < target_w) {
            const std::size_t diff = target_w - formatted.size();
            if (pad < 0) {
                formatted.append(diff, ' ');
            } else if (zero_pad) {
                if (!formatted.empty() && formatted[0] == '-') {
                    formatted.insert(1, diff, '0');
                } else {
                    formatted.insert(0, diff, '0');
                }
            } else {
                formatted.insert(0, diff, ' ');
            }
        }
    }

    if (opts.format_info) {
        formatted = opts.format_info->prefix + formatted + opts.format_info->suffix;
    }
    return formatted;
}

[[nodiscard]] bool looks_like_negative_number(std::string_view arg) noexcept {
    if (arg.size() < 2 || arg[0] != '-') return false;
    const unsigned char c1 = static_cast<unsigned char>(arg[1]);
    return std::isdigit(c1) || c1 == '.';
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    // Separate options from negative-number operands before calling args::parse
    std::vector<std::string_view> opt_args;
    std::vector<std::string_view> tail_operands;
    bool saw_double_dash = false;
    for (int i = 1; i < argc; ++i) {
        std::string_view a(argv[i]);
        if (saw_double_dash) {
            tail_operands.push_back(a);
            continue;
        }
        if (a == "--") {
            saw_double_dash = true;
            continue;
        }
        if (looks_like_negative_number(a)) {
            tail_operands.push_back(a);
            continue;
        }
        opt_args.push_back(a);
    }

    enum OptId {
        kHelp = 1000,
        kVersion,
        kFrom,
        kFromUnit,
        kTo,
        kToUnit,
        kPadding,
        kRound,
        kSuffix,
        kFormat,
        kField,
        kHeader,
        kInvalid,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 15> kSpecs = {{
        {'d', "delimiter",       coreutils::args::ArgRequirement::Required, 'd'},
        {'\0', "field",          coreutils::args::ArgRequirement::Required, kField},
        {'\0', "format",         coreutils::args::ArgRequirement::Required, kFormat},
        {'\0', "from",           coreutils::args::ArgRequirement::Required, kFrom},
        {'\0', "from-unit",      coreutils::args::ArgRequirement::Required, kFromUnit},
        {'\0', "header",         coreutils::args::ArgRequirement::Optional, kHeader},
        {'\0', "invalid",        coreutils::args::ArgRequirement::Required, kInvalid},
        {'\0', "padding",        coreutils::args::ArgRequirement::Required, kPadding},
        {'\0', "round",          coreutils::args::ArgRequirement::Required, kRound},
        {'\0', "suffix",         coreutils::args::ArgRequirement::Required, kSuffix},
        {'\0', "to",             coreutils::args::ArgRequirement::Required, kTo},
        {'\0', "to-unit",        coreutils::args::ArgRequirement::Required, kToUnit},
        {'z', "zero-terminated", coreutils::args::ArgRequirement::None, 'z'},
        {'\0', "help",           coreutils::args::ArgRequirement::None, kHelp},
        {'\0', "version",        coreutils::args::ArgRequirement::None, kVersion},
    }};

    auto parsed = coreutils::args::parse(opt_args, kSpecs);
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

    NumfmtOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'd':
                if (opt.value->size() != 1) {
                    coreutils::error_msg(prog, "the delimiter must be a single character");
                    return coreutils::exit_code::kFailure;
                }
                opts.delimiter = (*opt.value)[0];
                break;
            case kField: {
                auto f = parse_fields(*opt.value);
                if (!f) {
                    coreutils::error_msg(prog, "{}", f.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.fields = std::move(*f);
                break;
            }
            case kFormat: {
                auto f = parse_format(*opt.value);
                if (!f) {
                    coreutils::error_msg(prog, "{}", f.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.format_info = std::move(*f);
                break;
            }
            case kFrom: {
                auto s = parse_scale(*opt.value, true);
                if (!s) {
                    coreutils::error_msg(prog, "{}", s.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.scale_from = *s;
                break;
            }
            case kTo: {
                auto s = parse_scale(*opt.value, false);
                if (!s) {
                    coreutils::error_msg(prog, "{}", s.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.scale_to = *s;
                break;
            }
            case kFromUnit: {
                auto u = coreutils::parse::parse_uint64(*opt.value);
                if (!u || *u == 0) {
                    coreutils::error_msg(prog, "invalid unit size: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.from_unit = *u;
                break;
            }
            case kToUnit: {
                auto u = coreutils::parse::parse_uint64(*opt.value);
                if (!u || *u == 0) {
                    coreutils::error_msg(prog, "invalid unit size: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.to_unit = *u;
                break;
            }
            case kPadding: {
                auto p = coreutils::parse::parse_int64(*opt.value);
                if (!p || *p == 0) {
                    coreutils::error_msg(prog, "invalid padding value '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                opts.padding = *p;
                break;
            }
            case kRound: {
                auto r = parse_round(*opt.value);
                if (!r) {
                    coreutils::error_msg(prog, "{}", r.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.round_method = *r;
                break;
            }
            case kSuffix:
                opts.suffix = *opt.value;
                break;
            case kHeader:
                if (!opt.value) {
                    opts.header_lines = 1;
                } else {
                    auto h = coreutils::parse::parse_uint64(*opt.value);
                    if (!h || *h == 0) {
                        coreutils::error_msg(prog, "invalid header value '{}'", *opt.value);
                        return coreutils::exit_code::kFailure;
                    }
                    opts.header_lines = *h;
                }
                break;
            case kInvalid: {
                auto m = parse_invalid(*opt.value);
                if (!m) {
                    coreutils::error_msg(prog, "{}", m.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.invalid_mode = *m;
                break;
            }
            case 'z':
                opts.line_delim = '\0';
                break;
            default:
                break;
        }
    }

    if (opts.format_info && opts.format_info->width && opts.padding) {
        coreutils::error_msg(prog, "--format width and --padding are mutually exclusive");
        return coreutils::exit_code::kFailure;
    }

    std::vector<std::string> operands = parsed->operands;
    for (std::string_view sv : tail_operands) {
        operands.emplace_back(sv);
    }

    int exit_status = coreutils::exit_code::kSuccess;

    auto handle_invalid = [&](const std::string& err_msg) -> bool {
        switch (opts.invalid_mode) {
            case InvalidMode::Abort:
                coreutils::error_msg(prog, "{}", err_msg);
                exit_status = kExitConversionError;
                return false; // stop processing
            case InvalidMode::Fail:
                coreutils::error_msg(prog, "{}", err_msg);
                exit_status = kExitConversionError;
                return true;
            case InvalidMode::Warn:
                coreutils::error_msg(prog, "{}", err_msg);
                return true;
            case InvalidMode::Ignore:
                return true;
        }
        return false;
    };

    // Mode 1: Command-line operands
    if (!operands.empty()) {
        for (const auto& op : operands) {
            auto conv = convert_number(op, opts, 0);
            if (!conv) {
                if (!handle_invalid(conv.error())) {
                    return exit_status;
                }
                std::string out = op;
                out.push_back(opts.line_delim);
                if (auto w = coreutils::io::write_all(stdout, out); !w) {
                    coreutils::error_msg(prog, "write error: {}", w.error());
                    return coreutils::exit_code::kFailure;
                }
            } else {
                std::string out = std::move(*conv);
                out.push_back(opts.line_delim);
                if (auto w = coreutils::io::write_all(stdout, out); !w) {
                    coreutils::error_msg(prog, "write error: {}", w.error());
                    return coreutils::exit_code::kFailure;
                }
            }
        }
        return exit_status;
    }

    // Mode 2: Standard input lines
    std::string line;
    std::uint64_t line_no = 0;

    while (true) {
        auto ok = coreutils::io::read_record(stdin, line, opts.line_delim);
        if (!ok) {
            coreutils::error_msg(prog, "read error: {}", ok.error());
            return coreutils::exit_code::kFailure;
        }
        if (!*ok) break;
        ++line_no;

        const bool had_delim = !line.empty() && line.back() == opts.line_delim;
        if (had_delim) line.pop_back();

        if (line_no <= opts.header_lines) {
            line.push_back(opts.line_delim);
            if (auto w = coreutils::io::write_all(stdout, line); !w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return coreutils::exit_code::kFailure;
            }
            continue;
        }

        std::string out_line;
        out_line.reserve(line.size() + 16);

        if (opts.delimiter.has_value()) {
            const char d = *opts.delimiter;
            std::size_t pos = 0;
            std::size_t fidx = 1;
            while (pos <= line.size()) {
                std::size_t next = line.find(d, pos);
                if (next == std::string::npos) next = line.size();
                std::string_view field = std::string_view(line).substr(pos, next - pos);
                if (fidx > 1) out_line.push_back(d);

                if (is_field_selected(fidx, opts.fields)) {
                    auto conv = convert_number(field, opts, 0);
                    if (!conv) {
                        if (!handle_invalid(conv.error())) return exit_status;
                        out_line.append(field);
                    } else {
                        out_line.append(*conv);
                    }
                } else {
                    out_line.append(field);
                }

                if (next == line.size()) break;
                pos = next + 1;
                ++fidx;
            }
        } else {
            // Whitespace-delimited fields: preserve separators and auto-pad when leading whitespace exists
            std::size_t pos = 0;
            std::size_t fidx = 1;
            const std::size_t n = line.size();
            while (pos < n) {
                const std::size_t ws_start = pos;
                while (pos < n && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
                const std::size_t tok_start = pos;
                while (pos < n && line[pos] != ' ' && line[pos] != '\t') ++pos;
                const std::size_t tok_end = pos;

                if (tok_start == tok_end) {
                    out_line.append(line.data() + ws_start, tok_start - ws_start);
                    break;
                }

                std::string_view ws = std::string_view(line).substr(ws_start, tok_start - ws_start);
                std::string_view tok = std::string_view(line).substr(tok_start, tok_end - tok_start);

                if (is_field_selected(fidx, opts.fields)) {
                    std::size_t auto_w = 0;
                    if (!opts.padding && !(opts.format_info && opts.format_info->width) && !ws.empty()) {
                        if (fidx == 1) {
                            auto_w = ws.size() + tok.size();
                        } else if (ws.size() > 1) {
                            out_line.push_back(ws[0]);
                            auto_w = (ws.size() - 1) + tok.size();
                        } else {
                            out_line.append(ws);
                        }
                    } else {
                        out_line.append(ws);
                    }
                    auto conv = convert_number(tok, opts, auto_w);
                    if (!conv) {
                        if (!handle_invalid(conv.error())) return exit_status;
                        if (auto_w > 0) {
                            out_line.append(auto_w - tok.size(), ' ');
                        }
                        out_line.append(tok);
                    } else {
                        out_line.append(*conv);
                    }
                } else {
                    out_line.append(ws);
                    out_line.append(tok);
                }
                ++fidx;
            }
        }

        out_line.push_back(opts.line_delim);
        if (auto w = coreutils::io::write_all(stdout, out_line); !w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
