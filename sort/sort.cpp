// sort.cpp - Sort lines of text files
//
// Modern C++26 implementation of GNU `sort`.
//
// Key C++26 & design concepts demonstrated:
// - Declarative CLI parsing with `coreutils::args` and `std::expected` error propagation.
// - Full POSIX/GNU `-k F[.C][OPTS][,F[.C][OPTS]]` key extraction with per-key option
//   inheritance rules and independent start/end blank-skipping.
// - Exact decimal numeric comparison (`-n`), human SI/IEC magnitude comparison (`-h`),
//   general floating-point comparison (`-g`), month ordering (`-M`), GNU `filevercmp`-style
//   version sorting (`-V`), dictionary/printable/case-folding transforms (`-d`, `-i`, `-f`),
//   and seeded random grouping (`-R`).
// - K-way heap merge (`-m`) and optional external sort spillover (`-S`, `-T`) using
//   64 KiB buffered C stdio I/O.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <clocale>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <iterator>
#include <limits>
#include <optional>
#include <print>
#include <queue>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "sort";

struct KeyFlags {
    bool ignore_blanks_start = false;
    bool ignore_blanks_end = false;
    bool dictionary_order = false;
    bool ignore_case = false;
    bool general_numeric = false;
    bool human_numeric = false;
    bool ignore_nonprinting = false;
    bool month_sort = false;
    bool numeric = false;
    bool random_sort = false;
    bool reverse = false;
    bool version_sort = false;

    [[nodiscard]] bool has_any_order_option() const noexcept {
        return ignore_blanks_start || ignore_blanks_end || dictionary_order ||
               ignore_case || general_numeric || human_numeric ||
               ignore_nonprinting || month_sort || numeric || random_sort ||
               reverse || version_sort;
    }

    [[nodiscard]] int numeric_mode_count() const noexcept {
        return static_cast<int>(general_numeric) + static_cast<int>(human_numeric) +
               static_cast<int>(month_sort) + static_cast<int>(numeric) +
               static_cast<int>(random_sort) + static_cast<int>(version_sort);
    }
};

struct KeySpec {
    std::size_t start_field = 1; // 1-based
    std::size_t start_char = 1;  // 1-based
    std::size_t end_field = 0;   // 0 = end of line
    std::size_t end_char = 0;    // 0 = end of end_field
    KeyFlags flags{};
};

enum class CheckMode {
    None,
    DiagnoseFirst,
    Quiet,
};

struct SortOptions {
    KeyFlags global_flags{};
    std::vector<KeySpec> keys;
    std::optional<char> separator = std::nullopt;
    std::optional<std::string> output_file = std::nullopt;
    std::optional<std::string> random_source = std::nullopt;
    std::optional<std::string> temp_dir = std::nullopt;
    std::optional<std::size_t> buffer_size = std::nullopt;
    CheckMode check_mode = CheckMode::None;
    bool merge_only = false;
    bool stable = false;
    bool unique = false;
    bool use_locale_collate = false;
    std::size_t parallel = 0; // 0 = auto
    char delim = '\n';
    std::uint64_t random_seed = 0;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Write sorted concatenation of all FILE(s) to standard output.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("Ordering options:");
    std::println("  -b, --ignore-leading-blanks  ignore leading blanks");
    std::println("  -d, --dictionary-order       consider only blanks and alphanumeric characters");
    std::println("  -f, --ignore-case            fold lower case to upper case characters");
    std::println("  -g, --general-numeric-sort   compare according to general numerical value");
    std::println("  -i, --ignore-nonprinting     consider only printable characters");
    std::println("  -M, --month-sort             compare (unknown) < 'JAN' < ... < 'DEC'");
    std::println("  -h, --human-numeric-sort     compare human readable numbers (e.g., 2K 1G)");
    std::println("  -n, --numeric-sort           compare according to string numerical value");
    std::println("  -R, --random-sort            shuffle, but group identical keys");
    std::println("      --random-source=FILE     get random bytes from FILE");
    std::println("  -r, --reverse                reverse the result of comparisons");
    std::println("  -V, --version-sort           natural sort of (version) numbers within text");
    std::println("");
    std::println("Other options:");
    std::println("  -c, --check, --check=diagnose-first  check for sorted input; do not sort");
    std::println("  -C, --check=quiet, --check=silent    like -c, but do not report first bad line");
    std::println("  -k, --key=KEYDEF             sort via a key; KEYDEF gives location and type");
    std::println("  -m, --merge                  merge already sorted files; do not sort");
    std::println("  -o, --output=FILE            write result to FILE instead of standard output");
    std::println("      --parallel=N             change the number of sorts run concurrently to N");
    std::println("  -s, --stable                 stabilize sort by disabling last-resort comparison");
    std::println("  -S, --buffer-size=SIZE       use SIZE for main memory buffer");
    std::println("  -t, --field-separator=SEP    use SEP instead of non-blank to blank transition");
    std::println("  -T, --temporary-directory=DIR  use DIR for temporaries");
    std::println("  -u, --unique                 with -c, check for strict ordering;");
    std::println("                                 without -c, output only the first of an equal run");
    std::println("  -z, --zero-terminated        line delimiter is NUL, not newline");
    std::println("      --help                   display this help and exit");
    std::println("      --version                output version information and exit");
}

[[nodiscard]] constexpr bool is_blank(unsigned char ch) noexcept {
    return ch == ' ' || ch == '\t';
}

[[nodiscard]] constexpr bool is_digit_ascii(unsigned char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

[[nodiscard]] constexpr bool is_alpha_ascii(unsigned char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

[[nodiscard]] constexpr bool is_alnum_ascii(unsigned char ch) noexcept {
    return is_alpha_ascii(ch) || is_digit_ascii(ch);
}

[[nodiscard]] constexpr bool is_print_ascii(unsigned char ch) noexcept {
    return ch >= 0x20 && ch <= 0x7E;
}

[[nodiscard]] constexpr unsigned char to_upper_ascii(unsigned char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') ? static_cast<unsigned char>(ch - 'a' + 'A') : ch;
}

[[nodiscard]] std::expected<void, std::string>
apply_key_opt_char(KeyFlags& flags, char ch, bool is_start) {
    switch (ch) {
        case 'b':
            if (is_start) flags.ignore_blanks_start = true;
            else flags.ignore_blanks_end = true;
            return {};
        case 'd': flags.dictionary_order = true; return {};
        case 'f': flags.ignore_case = true; return {};
        case 'g': flags.general_numeric = true; return {};
        case 'h': flags.human_numeric = true; return {};
        case 'i': flags.ignore_nonprinting = true; return {};
        case 'M': flags.month_sort = true; return {};
        case 'n': flags.numeric = true; return {};
        case 'R': flags.random_sort = true; return {};
        case 'r': flags.reverse = true; return {};
        case 'V': flags.version_sort = true; return {};
        default:
            return std::unexpected(std::format("invalid key modifier '{}'", ch));
    }
}

[[nodiscard]] std::expected<std::size_t, std::string>
parse_key_number(std::string_view& s, bool allow_zero) {
    std::size_t i = 0;
    while (i < s.size() && is_digit_ascii(static_cast<unsigned char>(s[i]))) {
        ++i;
    }
    if (i == 0) {
        return std::unexpected("invalid number in key specification");
    }
    auto val = coreutils::parse::parse_uint64(s.substr(0, i));
    if (!val) {
        return std::unexpected("number overflow in key specification");
    }
    if (!allow_zero && *val == 0) {
        return std::unexpected("field/character number is zero");
    }
    s.remove_prefix(i);
    return static_cast<std::size_t>(*val);
}

[[nodiscard]] std::expected<KeySpec, std::string>
parse_keydef(std::string_view spec_str, const KeyFlags& global_flags) {
    if (spec_str.empty()) {
        return std::unexpected("empty key specification");
    }
    KeySpec ks{};
    std::string_view s = spec_str;

    auto sf = parse_key_number(s, false);
    if (!sf) return std::unexpected(std::format("invalid key '{}': {}", spec_str, sf.error()));
    ks.start_field = *sf;

    if (!s.empty() && s[0] == '.') {
        s.remove_prefix(1);
        auto sc = parse_key_number(s, false);
        if (!sc) return std::unexpected(std::format("invalid key '{}': {}", spec_str, sc.error()));
        ks.start_char = *sc;
    } else {
        ks.start_char = 1;
    }

    while (!s.empty() && s[0] != ',') {
        auto r = apply_key_opt_char(ks.flags, s[0], true);
        if (!r) return std::unexpected(std::format("invalid key '{}': {}", spec_str, r.error()));
        s.remove_prefix(1);
    }

    if (!s.empty() && s[0] == ',') {
        s.remove_prefix(1);
        auto ef = parse_key_number(s, false);
        if (!ef) return std::unexpected(std::format("invalid key '{}': {}", spec_str, ef.error()));
        ks.end_field = *ef;

        if (!s.empty() && s[0] == '.') {
            s.remove_prefix(1);
            auto ec = parse_key_number(s, true);
            if (!ec) return std::unexpected(std::format("invalid key '{}': {}", spec_str, ec.error()));
            ks.end_char = *ec;
        } else {
            ks.end_char = 0;
        }

        while (!s.empty()) {
            auto r = apply_key_opt_char(ks.flags, s[0], false);
            if (!r) return std::unexpected(std::format("invalid key '{}': {}", spec_str, r.error()));
            s.remove_prefix(1);
        }
    }

    if (!ks.flags.has_any_order_option()) {
        ks.flags = global_flags;
    }
    if (ks.flags.numeric_mode_count() > 1) {
        return std::unexpected(std::format("incompatible options in key '{}'", spec_str));
    }
    return ks;
}

[[nodiscard]] std::expected<std::size_t, std::string>
parse_buffer_size(std::string_view s) {
    if (s.empty()) return std::unexpected("empty buffer size");
    if (s.back() == '%') {
        auto pct = coreutils::parse::parse_uint64(s.substr(0, s.size() - 1));
        if (!pct || *pct == 0 || *pct > 100) {
            return std::unexpected(std::format("invalid buffer size '{}'", s));
        }
        // Conservative percentage of 1 GiB fallback baseline
        return static_cast<std::size_t>((*pct) * (1024ULL * 1024ULL * 10ULL));
    }
    // Plain number in GNU sort -S means KiB
    bool all_digits = std::ranges::all_of(s, [](char c) {
        return is_digit_ascii(static_cast<unsigned char>(c));
    });
    if (all_digits) {
        auto val = coreutils::parse::parse_uint64(s);
        if (!val) return std::unexpected(std::format("invalid buffer size '{}'", s));
        if (*val > std::numeric_limits<std::size_t>::max() / 1024) {
            return std::numeric_limits<std::size_t>::max();
        }
        return static_cast<std::size_t>(*val * 1024ULL);
    }
    auto sz = coreutils::parse::parse_size(s);
    if (!sz) return std::unexpected(std::format("invalid buffer size '{}'", s));
    return static_cast<std::size_t>(*sz);
}

// Extract the substring of `line` (without trailing delimiter) corresponding to `ks`.
[[nodiscard]] std::string_view extract_key(std::string_view line,
                                           const KeySpec& ks,
                                           std::optional<char> sep) noexcept {
    const std::size_t n = line.size();

    auto find_field_start = [&](std::size_t field_1based) -> std::size_t {
        if (field_1based <= 1) return 0;
        std::size_t pos = 0;
        if (sep.has_value()) {
            const char delim = *sep;
            std::size_t current = 1;
            while (pos < n && current < field_1based) {
                if (line[pos] == delim) {
                    ++current;
                }
                ++pos;
            }
            return (current == field_1based) ? pos : n;
        } else {
            // Without -t: field starts at the blanks preceding the non-blanks
            std::size_t current = 1;
            while (pos < n && current < field_1based) {
                while (pos < n && is_blank(static_cast<unsigned char>(line[pos]))) ++pos;
                while (pos < n && !is_blank(static_cast<unsigned char>(line[pos]))) ++pos;
                ++current;
            }
            return pos;
        }
    };

    auto find_field_end = [&](std::size_t field_1based) -> std::size_t {
        if (sep.has_value()) {
            std::size_t start = find_field_start(field_1based);
            if (start >= n) return n;
            const char delim = *sep;
            std::size_t pos = start;
            while (pos < n && line[pos] != delim) ++pos;
            return pos;
        } else {
            std::size_t start = find_field_start(field_1based);
            std::size_t pos = start;
            while (pos < n && is_blank(static_cast<unsigned char>(line[pos]))) ++pos;
            while (pos < n && !is_blank(static_cast<unsigned char>(line[pos]))) ++pos;
            return pos;
        }
    };

    std::size_t beg = find_field_start(ks.start_field);
    if (ks.flags.ignore_blanks_start) {
        while (beg < n && is_blank(static_cast<unsigned char>(line[beg]))) ++beg;
    }
    if (ks.start_char > 1) {
        const std::size_t adv = ks.start_char - 1;
        beg = (beg + adv < n) ? (beg + adv) : n;
    }

    std::size_t end = n;
    if (ks.end_field > 0) {
        if (ks.end_char == 0) {
            end = find_field_end(ks.end_field);
        } else {
            std::size_t fstart = find_field_start(ks.end_field);
            if (ks.flags.ignore_blanks_end) {
                while (fstart < n && is_blank(static_cast<unsigned char>(line[fstart]))) ++fstart;
            }
            end = (fstart + ks.end_char < n) ? (fstart + ks.end_char) : n;
            // For -t, clamp end to field boundary if desired; GNU sort does NOT clamp beyond field
            // when sep is set unless it hits next separator. Actually GNU sort clamps to end of field
            // only if end_char == 0; with -t, if char passes sep it stops at sep.
            if (sep.has_value()) {
                std::size_t fend = find_field_end(ks.end_field);
                if (end > fend) end = fend;
            }
        }
    }

    if (beg >= end) return {};
    return line.substr(beg, end - beg);
}

// Parse exact decimal numeric prefix for `-n` and `-h`.
struct ParsedNumeric {
    bool negative = false;
    std::string_view int_digits;  // leading zeros stripped
    std::string_view frac_digits; // trailing zeros stripped
    bool is_zero = true;
    int suffix_rank = 0;          // for -h: 0=none, 1=K, 2=M, ..., 10=Q
};

[[nodiscard]] int human_suffix_rank(unsigned char ch) noexcept {
    switch (ch) {
        case 'k': case 'K': return 1;
        case 'M': return 2;
        case 'G': return 3;
        case 'T': return 4;
        case 'P': return 5;
        case 'E': return 6;
        case 'Z': return 7;
        case 'Y': return 8;
        case 'R': return 9;
        case 'Q': return 10;
        default: return 0;
    }
}

[[nodiscard]] ParsedNumeric parse_numeric_prefix(std::string_view s, bool with_human_suffix) noexcept {
    ParsedNumeric res{};
    std::size_t i = 0;
    while (i < s.size() && is_blank(static_cast<unsigned char>(s[i]))) ++i;
    if (i < s.size() && s[i] == '-') {
        res.negative = true;
        ++i;
    }

    std::size_t int_start = i;
    while (i < s.size() && is_digit_ascii(static_cast<unsigned char>(s[i]))) ++i;
    std::string_view raw_int = s.substr(int_start, i - int_start);

    std::string_view raw_frac;
    if (i < s.size() && s[i] == '.') {
        ++i;
        std::size_t frac_start = i;
        while (i < s.size() && is_digit_ascii(static_cast<unsigned char>(s[i]))) ++i;
        raw_frac = s.substr(frac_start, i - frac_start);
    }

    if (with_human_suffix && (!raw_int.empty() || !raw_frac.empty()) && i < s.size()) {
        res.suffix_rank = human_suffix_rank(static_cast<unsigned char>(s[i]));
    }

    // Strip leading zeros from integer part
    std::size_t nz = 0;
    while (nz < raw_int.size() && raw_int[nz] == '0') ++nz;
    res.int_digits = raw_int.substr(nz);

    // Strip trailing zeros from fractional part
    std::size_t f_end = raw_frac.size();
    while (f_end > 0 && raw_frac[f_end - 1] == '0') --f_end;
    res.frac_digits = raw_frac.substr(0, f_end);

    res.is_zero = res.int_digits.empty() && res.frac_digits.empty();
    if (res.is_zero) {
        res.negative = false;
        res.suffix_rank = 0;
    }
    return res;
}

[[nodiscard]] int compare_numeric_parsed(const ParsedNumeric& a, const ParsedNumeric& b) noexcept {
    if (a.is_zero && b.is_zero) return 0;
    if (a.negative != b.negative) return a.negative ? -1 : 1;
    if (a.is_zero) return b.negative ? 1 : -1;
    if (b.is_zero) return a.negative ? -1 : 1;

    int mag_cmp = 0;
    if (a.suffix_rank != b.suffix_rank) {
        mag_cmp = (a.suffix_rank < b.suffix_rank) ? -1 : 1;
    } else if (a.int_digits.size() != b.int_digits.size()) {
        mag_cmp = (a.int_digits.size() < b.int_digits.size()) ? -1 : 1;
    } else {
        int ic = a.int_digits.compare(b.int_digits);
        if (ic != 0) {
            mag_cmp = (ic < 0) ? -1 : 1;
        } else {
            int fc = a.frac_digits.compare(b.frac_digits);
            mag_cmp = (fc < 0) ? -1 : (fc > 0 ? 1 : 0);
        }
    }
    return a.negative ? -mag_cmp : mag_cmp;
}

template <typename T>
concept HasFloatFromChars = requires(const char* p, T& v) {
    std::from_chars(p, p, v, std::chars_format::general);
};

template <typename T = double>
[[nodiscard]] std::pair<bool, T> parse_general_float_prefix(std::string_view sv) {
    while (!sv.empty() && is_blank(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
    if (sv.empty()) return {false, T{0}};
    if constexpr (HasFloatFromChars<T>) {
        // std::from_chars does not accept a leading '+'
        bool neg = false;
        if (sv.front() == '+') {
            sv.remove_prefix(1);
            if (sv.empty() || sv.front() == '-' || sv.front() == '+') return {false, T{0}};
        } else if (sv.front() == '-') {
            neg = true;
            sv.remove_prefix(1);
            if (sv.empty() || sv.front() == '-' || sv.front() == '+') return {false, T{0}};
        }
        T val = 0;
        std::from_chars_result res{};
        if (sv.size() >= 2 && sv[0] == '0' && (sv[1] == 'x' || sv[1] == 'X')) {
            const std::string_view hex = sv.substr(2);
            res = std::from_chars(hex.data(), hex.data() + hex.size(), val, std::chars_format::hex);
            if (res.ptr == hex.data()) return {true, neg ? -T{0} : T{0}};
        } else {
            res = std::from_chars(sv.data(), sv.data() + sv.size(), val, std::chars_format::general);
            if (res.ptr == sv.data()) return {false, T{0}};
        }
        if (res.ec == std::errc::result_out_of_range) {
            val = (val == 0) ? T{0} : std::numeric_limits<T>::infinity();
        }
        return {true, neg ? -val : val};
    } else {
        std::string tmp(sv);
        char* endptr = nullptr;
        errno = 0;
        const T val = static_cast<T>(std::strtod(tmp.c_str(), &endptr));
        if (endptr == tmp.c_str()) return {false, T{0}};
        return {true, val};
    }
}

[[nodiscard]] int compare_general_numeric(std::string_view a, std::string_view b) {
    auto [ok_a, va] = parse_general_float_prefix<double>(a);
    auto [ok_b, vb] = parse_general_float_prefix<double>(b);

    // Invalid numbers sort before valid numbers; NaN sorts before everything valid
    if (!ok_a && !ok_b) return 0;
    if (!ok_a) return -1;
    if (!ok_b) return 1;

    const bool nan_a = std::isnan(va);
    const bool nan_b = std::isnan(vb);
    if (nan_a && nan_b) return 0;
    if (nan_a) return -1;
    if (nan_b) return 1;

    if (va < vb) return -1;
    if (va > vb) return 1;
    return 0;
}

[[nodiscard]] int month_rank(std::string_view s) noexcept {
    static constexpr std::array<std::string_view, 12> kMonths = {
        "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
        "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"
    };
    std::size_t i = 0;
    while (i < s.size() && is_blank(static_cast<unsigned char>(s[i]))) ++i;
    if (i + 3 > s.size()) return 0;
    char buf[3] = {
        static_cast<char>(to_upper_ascii(static_cast<unsigned char>(s[i]))),
        static_cast<char>(to_upper_ascii(static_cast<unsigned char>(s[i + 1]))),
        static_cast<char>(to_upper_ascii(static_cast<unsigned char>(s[i + 2]))),
    };
    std::string_view prefix(buf, 3);
    for (int m = 0; m < 12; ++m) {
        if (prefix == kMonths[static_cast<std::size_t>(m)]) return m + 1;
    }
    return 0;
}

// GNU filevercmp-compatible version comparison
[[nodiscard]] int ver_char_order(unsigned char ch) noexcept {
    if (is_digit_ascii(ch)) return 0;
    if (is_alpha_ascii(ch)) return static_cast<int>(ch);
    if (ch == '~') return -1;
    return static_cast<int>(ch) + 256;
}

[[nodiscard]] int verrevcmp(std::string_view a, std::string_view b) noexcept {
    std::size_t ia = 0, ib = 0;
    const std::size_t na = a.size(), nb = b.size();

    while (ia < na || ib < nb) {
        // Non-digit segments
        while ((ia < na && !is_digit_ascii(static_cast<unsigned char>(a[ia]))) ||
               (ib < nb && !is_digit_ascii(static_cast<unsigned char>(b[ib])))) {
            const int ca = (ia < na) ? ver_char_order(static_cast<unsigned char>(a[ia])) : 0;
            const int cb = (ib < nb) ? ver_char_order(static_cast<unsigned char>(b[ib])) : 0;
            if (ca != cb) return (ca < cb) ? -1 : 1;
            if (ia < na) ++ia;
            if (ib < nb) ++ib;
        }
        // Skip leading zeros
        while (ia < na && a[ia] == '0') ++ia;
        while (ib < nb && b[ib] == '0') ++ib;

        // Compare digit runs
        int first_diff = 0;
        while (ia < na && is_digit_ascii(static_cast<unsigned char>(a[ia])) &&
               ib < nb && is_digit_ascii(static_cast<unsigned char>(b[ib]))) {
            if (first_diff == 0 && a[ia] != b[ib]) {
                first_diff = (static_cast<unsigned char>(a[ia]) < static_cast<unsigned char>(b[ib])) ? -1 : 1;
            }
            ++ia;
            ++ib;
        }
        const bool more_a = (ia < na && is_digit_ascii(static_cast<unsigned char>(a[ia])));
        const bool more_b = (ib < nb && is_digit_ascii(static_cast<unsigned char>(b[ib])));
        if (more_a) return 1;
        if (more_b) return -1;
        if (first_diff != 0) return first_diff;
    }
    return 0;
}

[[nodiscard]] std::size_t match_file_suffix(std::string_view s) noexcept {
    // Matches (\.[A-Za-z~][A-Za-z0-9~]*)*$ at the end of s
    std::size_t pos = 0;
    std::size_t suffix_start = s.size();
    bool read_alpha = false;
    while (pos < s.size()) {
        if (read_alpha) {
            read_alpha = false;
            if (!is_alpha_ascii(static_cast<unsigned char>(s[pos])) && s[pos] != '~') {
                suffix_start = s.size();
            }
        } else if (s[pos] == '.') {
            read_alpha = true;
            if (suffix_start == s.size()) suffix_start = pos;
        } else if (!is_alnum_ascii(static_cast<unsigned char>(s[pos])) && s[pos] != '~') {
            suffix_start = s.size();
        }
        ++pos;
    }
    if (read_alpha) suffix_start = s.size();
    return suffix_start;
}

[[nodiscard]] int compare_version(std::string_view a, std::string_view b) noexcept {
    if (a == b) return 0;
    if (a.empty()) return -1;
    if (b.empty()) return 1;
    if (a == ".") return -1;
    if (b == ".") return 1;
    if (a == "..") return -1;
    if (b == "..") return 1;
    if (a[0] == '.' && b[0] != '.') return -1;
    if (a[0] != '.' && b[0] == '.') return 1;

    // Strip leading dots before suffix matching
    std::string_view sa = a;
    std::string_view sb = b;
    if (sa[0] == '.' && sb[0] == '.') {
        sa.remove_prefix(1);
        sb.remove_prefix(1);
    }

    const std::size_t aprefix = match_file_suffix(sa);
    const std::size_t bprefix = match_file_suffix(sb);
    int c = verrevcmp(sa.substr(0, aprefix), sb.substr(0, bprefix));
    if (c != 0) return c;
    return verrevcmp(sa, sb);
}

[[nodiscard]] std::uint64_t splitmix64(std::uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

[[nodiscard]] std::uint64_t hash_key_random(std::string_view s, const KeyFlags& flags, std::uint64_t seed) noexcept {
    std::uint64_t h = seed ^ 0xCBF29CE484222325ULL;
    for (char raw : s) {
        unsigned char ch = static_cast<unsigned char>(raw);
        if (flags.dictionary_order && !(is_blank(ch) || is_alnum_ascii(ch))) continue;
        if (flags.ignore_nonprinting && !is_print_ascii(ch)) continue;
        if (flags.ignore_case) ch = to_upper_ascii(ch);
        h ^= ch;
        h *= 0x100000001B3ULL;
    }
    return splitmix64(h);
}

[[nodiscard]] int compare_text_filtered(std::string_view a, std::string_view b,
                                        const KeyFlags& flags, bool use_locale_collate = false) noexcept {
    if (!flags.dictionary_order && !flags.ignore_nonprinting && !flags.ignore_case) {
        if (use_locale_collate) {
            // std::strcoll requires NUL-terminated strings; safe fallback for strings without embedded NUL
            if (a.find('\0') == std::string_view::npos && b.find('\0') == std::string_view::npos) {
                const std::string sa(a);
                const std::string sb(b);
                const int c = std::strcoll(sa.c_str(), sb.c_str());
                if (c != 0) return (c < 0) ? -1 : 1;
            }
        }
        const int c = a.compare(b);
        return (c < 0) ? -1 : (c > 0 ? 1 : 0);
    }

    std::size_t ia = 0, ib = 0;
    const std::size_t na = a.size(), nb = b.size();
    auto skip_ignored = [&](std::string_view sv, std::size_t& idx) {
        while (idx < sv.size()) {
            unsigned char ch = static_cast<unsigned char>(sv[idx]);
            if (flags.dictionary_order && !(is_blank(ch) || is_alnum_ascii(ch))) {
                ++idx;
                continue;
            }
            if (flags.ignore_nonprinting && !is_print_ascii(ch)) {
                ++idx;
                continue;
            }
            break;
        }
    };

    while (true) {
        skip_ignored(a, ia);
        skip_ignored(b, ib);
        if (ia >= na && ib >= nb) return 0;
        if (ia >= na) return -1;
        if (ib >= nb) return 1;
        unsigned char ca = static_cast<unsigned char>(a[ia++]);
        unsigned char cb = static_cast<unsigned char>(b[ib++]);
        if (flags.ignore_case) {
            ca = to_upper_ascii(ca);
            cb = to_upper_ascii(cb);
        }
        if (ca != cb) return (ca < cb) ? -1 : 1;
    }
}

[[nodiscard]] int compare_single_key(std::string_view ka, std::string_view kb,
                                     const KeyFlags& flags, std::uint64_t random_seed,
                                     bool use_locale_collate = false) {
    int cmp = 0;
    if (flags.numeric) {
        cmp = compare_numeric_parsed(parse_numeric_prefix(ka, false),
                                     parse_numeric_prefix(kb, false));
    } else if (flags.human_numeric) {
        cmp = compare_numeric_parsed(parse_numeric_prefix(ka, true),
                                     parse_numeric_prefix(kb, true));
    } else if (flags.general_numeric) {
        cmp = compare_general_numeric(ka, kb);
    } else if (flags.month_sort) {
        const int ma = month_rank(ka);
        const int mb = month_rank(kb);
        cmp = (ma < mb) ? -1 : (ma > mb ? 1 : 0);
    } else if (flags.version_sort) {
        cmp = compare_version(ka, kb);
    } else if (flags.random_sort) {
        if (compare_text_filtered(ka, kb, flags, use_locale_collate) == 0) {
            cmp = 0;
        } else {
            const std::uint64_t ha = hash_key_random(ka, flags, random_seed);
            const std::uint64_t hb = hash_key_random(kb, flags, random_seed);
            if (ha != hb) {
                cmp = (ha < hb) ? -1 : 1;
            } else {
                // Hash collision tie-break by filtered text
                cmp = compare_text_filtered(ka, kb, flags, use_locale_collate);
            }
        }
    } else {
        cmp = compare_text_filtered(ka, kb, flags, use_locale_collate);
    }
    return flags.reverse ? -cmp : cmp;
}

class LineComparator {
public:
    explicit LineComparator(const SortOptions& opts) noexcept : opts_(opts) {}

    // Compare only by keys (used for -u equivalence and primary ordering).
    [[nodiscard]] int compare_keys(std::string_view a, std::string_view b) const {
        if (opts_.keys.empty()) {
            std::string_view ka = a;
            std::string_view kb = b;
            if (opts_.global_flags.ignore_blanks_start) {
                while (!ka.empty() && is_blank(static_cast<unsigned char>(ka.front()))) ka.remove_prefix(1);
                while (!kb.empty() && is_blank(static_cast<unsigned char>(kb.front()))) kb.remove_prefix(1);
            }
            return compare_single_key(ka, kb, opts_.global_flags, opts_.random_seed, opts_.use_locale_collate);
        }

        for (const auto& ks : opts_.keys) {
            std::string_view ka = extract_key(a, ks, opts_.separator);
            std::string_view kb = extract_key(b, ks, opts_.separator);
            int c = compare_single_key(ka, kb, ks.flags, opts_.random_seed, opts_.use_locale_collate);
            if (c != 0) return c;
        }
        return 0;
    }

    // Full comparison including last-resort whole-line tie-break (unless -s or -u).
    [[nodiscard]] int compare_full(std::string_view a, std::string_view b) const {
        int c = compare_keys(a, b);
        if (c != 0) return c;
        if (opts_.stable || opts_.unique) return 0;
        const int raw = a.compare(b);
        const int res = (raw < 0) ? -1 : (raw > 0 ? 1 : 0);
        return opts_.global_flags.reverse ? -res : res;
    }

    [[nodiscard]] bool operator()(std::string_view a, std::string_view b) const {
        return compare_full(a, b) < 0;
    }

private:
    const SortOptions& opts_;
};

// Buffered writer for high-throughput output
class BufferedWriter {
public:
    explicit BufferedWriter(std::FILE* fp) : fp_(fp) {
        buf_.reserve(coreutils::io::kBufferSize);
    }

    [[nodiscard]] std::expected<void, std::string> write_line(std::string_view line, char delim) {
        if (buf_.size() + line.size() + 1 > coreutils::io::kBufferSize) {
            auto r = flush();
            if (!r) return r;
        }
        if (line.size() + 1 > coreutils::io::kBufferSize) {
            if (auto r = coreutils::io::write_all(fp_, line); !r) return r;
            return coreutils::io::write_all(fp_, std::string_view(&delim, 1));
        }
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

// Strip trailing delimiter from a record read by coreutils::io::read_record
void strip_trailing_delim(std::string& rec, char delim) noexcept {
    if (!rec.empty() && rec.back() == delim) {
        rec.pop_back();
    }
}

// Check mode (-c / -C)
[[nodiscard]] int run_check(std::string_view prog, const SortOptions& opts,
                            const std::vector<std::string>& files) {
    if (files.size() > 1) {
        coreutils::error_msg(prog, "extra operand '{}'", files[1]);
        return coreutils::exit_code::kMisuse;
    }
    const std::string_view path = files.empty() ? std::string_view("-") : std::string_view(files[0]);
    auto fp = coreutils::io::open_input(path, true);
    if (!fp) {
        coreutils::error_msg(prog, "{}", fp.error());
        return coreutils::exit_code::kMisuse;
    }

    LineComparator cmp(opts);
    std::string prev;
    std::string curr;
    bool has_prev = false;
    std::uint64_t line_no = 0;

    while (true) {
        auto ok = coreutils::io::read_record(fp->get(), curr, opts.delim);
        if (!ok) {
            coreutils::error_msg(prog, "{}: {}", path, ok.error());
            return coreutils::exit_code::kMisuse;
        }
        if (!*ok) break;
        ++line_no;
        strip_trailing_delim(curr, opts.delim);

        if (has_prev) {
            const int c = opts.unique ? cmp.compare_keys(prev, curr) : cmp.compare_keys(prev, curr);
            const bool bad = opts.unique ? (c >= 0) : (c > 0);
            if (bad) {
                if (opts.check_mode == CheckMode::DiagnoseFirst) {
                    std::println(stderr, "{}: {}:{}: disorder: {}", prog, path, line_no, curr);
                }
                return coreutils::exit_code::kFailure;
            }
        }
        prev.swap(curr);
        has_prev = true;
    }
    return coreutils::exit_code::kSuccess;
}

// K-way merge of pre-sorted files (or temp runs)
[[nodiscard]] std::expected<void, std::string>
merge_files(const SortOptions& opts, const std::vector<std::string>& input_paths, std::FILE* out_fp) {
    struct StreamState {
        coreutils::io::UniqueFile file;
        std::string current;
        bool valid = false;
        std::size_t index = 0;
    };

    std::vector<StreamState> streams;
    streams.reserve(input_paths.size());

    for (std::size_t i = 0; i < input_paths.size(); ++i) {
        auto fp = coreutils::io::open_input(input_paths[i], true);
        if (!fp) return std::unexpected(fp.error());
        StreamState st{std::move(*fp), {}, false, i};
        auto ok = coreutils::io::read_record(st.file.get(), st.current, opts.delim);
        if (!ok) return std::unexpected(std::format("{}: {}", input_paths[i], ok.error()));
        if (*ok) {
            strip_trailing_delim(st.current, opts.delim);
            st.valid = true;
        }
        streams.push_back(std::move(st));
    }

    LineComparator cmp(opts);
    auto heap_cmp = [&](std::size_t a, std::size_t b) {
        const int c = cmp.compare_full(streams[a].current, streams[b].current);
        if (c != 0) return c > 0; // min-heap
        return a > b;             // preserve input stream order on tie
    };

    std::priority_queue<std::size_t, std::vector<std::size_t>, decltype(heap_cmp)> pq(heap_cmp);
    for (std::size_t i = 0; i < streams.size(); ++i) {
        if (streams[i].valid) pq.push(i);
    }

    BufferedWriter writer(out_fp);
    std::string last_emitted;
    bool has_last = false;

    while (!pq.empty()) {
        const std::size_t idx = pq.top();
        pq.pop();

        const std::string& line = streams[idx].current;
        if (!opts.unique || !has_last || cmp.compare_keys(last_emitted, line) != 0) {
            if (auto r = writer.write_line(line, opts.delim); !r) return r;
            if (opts.unique) {
                last_emitted = line;
                has_last = true;
            }
        }

        auto ok = coreutils::io::read_record(streams[idx].file.get(), streams[idx].current, opts.delim);
        if (!ok) return std::unexpected(std::format("{}: {}", input_paths[idx], ok.error()));
        if (*ok) {
            strip_trailing_delim(streams[idx].current, opts.delim);
            pq.push(idx);
        }
    }

    return writer.flush();
}

// Multi-threaded parallel merge sort on trivially-copyable line views or strings.
// Uses out-of-place merge into a single auxiliary buffer (much faster than std::inplace_merge
// on std::string_view slices because no heap allocations or swaps occur).
template <typename Item>
void parallel_sort_items(std::vector<Item>& items, const SortOptions& opts, const LineComparator& cmp) {
    const bool need_stable = opts.stable || opts.unique;
    auto less = [&](const Item& a, const Item& b) {
        return cmp.compare_full(a, b) < 0;
    };

    std::size_t nthreads = opts.parallel;
    if (nthreads == 0) {
        const unsigned hw = std::thread::hardware_concurrency();
        nthreads = std::clamp<std::size_t>(hw == 0 ? 1 : hw, 1, 8);
    }

    constexpr std::size_t kMinParallelThreshold = 8192;
    if (nthreads <= 1 || items.size() < kMinParallelThreshold) {
        if (need_stable) std::stable_sort(items.begin(), items.end(), less);
        else std::sort(items.begin(), items.end(), less);
        return;
    }

    nthreads = std::min<std::size_t>(nthreads, items.size() / 2048);
    if (nthreads <= 1) {
        if (need_stable) std::stable_sort(items.begin(), items.end(), less);
        else std::sort(items.begin(), items.end(), less);
        return;
    }

    std::vector<std::size_t> bounds(nthreads + 1);
    for (std::size_t i = 0; i <= nthreads; ++i) {
        bounds[i] = (items.size() * i) / nthreads;
    }

    {
#if defined(__cpp_lib_jthread)
        std::vector<std::jthread> workers;
#else
        std::vector<std::thread> workers;
#endif
        workers.reserve(nthreads - 1);
        for (std::size_t t = 1; t < nthreads; ++t) {
            const auto first = items.begin() + static_cast<std::ptrdiff_t>(bounds[t]);
            const auto last  = items.begin() + static_cast<std::ptrdiff_t>(bounds[t + 1]);
            workers.emplace_back([first, last, need_stable, &less]() {
                if (need_stable) std::stable_sort(first, last, less);
                else std::sort(first, last, less);
            });
        }
        const auto first0 = items.begin() + static_cast<std::ptrdiff_t>(bounds[0]);
        const auto last0  = items.begin() + static_cast<std::ptrdiff_t>(bounds[1]);
        if (need_stable) std::stable_sort(first0, last0, less);
        else std::sort(first0, last0, less);
#if !defined(__cpp_lib_jthread)
        for (auto& w : workers) w.join();
#endif
    }

    // Bottom-up parallel stable merge using a single ping-pong auxiliary buffer
    std::vector<Item> aux(items.size());
    std::vector<Item>* src = &items;
    std::vector<Item>* dst = &aux;
    std::vector<std::size_t> cur = std::move(bounds);

    while (cur.size() > 2) {
        std::vector<std::size_t> next;
        next.push_back(cur[0]);
        const std::size_t pairs = (cur.size() - 1) / 2;

        {
#if defined(__cpp_lib_jthread)
            std::vector<std::jthread> mergers;
#else
            std::vector<std::thread> mergers;
#endif
            if (pairs > 1) mergers.reserve(pairs - 1);
            for (std::size_t p = 1; p < pairs; ++p) {
                const std::size_t i = p * 2;
                const std::size_t b_idx = cur[i], m_idx = cur[i + 1], e_idx = cur[i + 2];
                mergers.emplace_back([src, dst, b_idx, m_idx, e_idx, &less]() {
                    std::merge(
                        std::make_move_iterator(src->begin() + static_cast<std::ptrdiff_t>(b_idx)),
                        std::make_move_iterator(src->begin() + static_cast<std::ptrdiff_t>(m_idx)),
                        std::make_move_iterator(src->begin() + static_cast<std::ptrdiff_t>(m_idx)),
                        std::make_move_iterator(src->begin() + static_cast<std::ptrdiff_t>(e_idx)),
                        dst->begin() + static_cast<std::ptrdiff_t>(b_idx),
                        less);
                });
            }
            // Merge pair 0 on main thread
            {
                const std::size_t b_idx = cur[0], m_idx = cur[1], e_idx = cur[2];
                std::merge(
                    std::make_move_iterator(src->begin() + static_cast<std::ptrdiff_t>(b_idx)),
                    std::make_move_iterator(src->begin() + static_cast<std::ptrdiff_t>(m_idx)),
                    std::make_move_iterator(src->begin() + static_cast<std::ptrdiff_t>(m_idx)),
                    std::make_move_iterator(src->begin() + static_cast<std::ptrdiff_t>(e_idx)),
                    dst->begin() + static_cast<std::ptrdiff_t>(b_idx),
                    less);
            }
            // Carry over odd trailing chunk unchanged
            if (cur.size() % 2 == 0) {
                const std::size_t tail_b = cur[cur.size() - 2];
                const std::size_t tail_e = cur[cur.size() - 1];
                std::move(src->begin() + static_cast<std::ptrdiff_t>(tail_b),
                          src->begin() + static_cast<std::ptrdiff_t>(tail_e),
                          dst->begin() + static_cast<std::ptrdiff_t>(tail_b));
            }
#if !defined(__cpp_lib_jthread)
            for (auto& m : mergers) m.join();
#endif
        }

        for (std::size_t p = 0; p < pairs; ++p) next.push_back(cur[p * 2 + 2]);
        if (cur.size() % 2 == 0) next.push_back(cur.back());
        cur = std::move(next);
        std::swap(src, dst);
    }

    if (src != &items) {
        items.swap(aux);
    }
}

void parallel_sort_lines(std::vector<std::string>& lines, const SortOptions& opts, const LineComparator& cmp) {
    parallel_sort_items(lines, opts, cmp);
}

// Write a sorted chunk to a temporary file for external merge
[[nodiscard]] std::expected<std::string, std::string>
spill_temp_run(const SortOptions& opts, std::vector<std::string>& lines, std::size_t run_id) {
    LineComparator cmp(opts);
    parallel_sort_lines(lines, opts, cmp);

    std::error_code ec;
    std::filesystem::path dir = opts.temp_dir
        ? std::filesystem::path(*opts.temp_dir)
        : std::filesystem::temp_directory_path(ec);
    if (ec) return std::unexpected("cannot determine temporary directory");

    std::random_device rd;
    const std::uint64_t tag = (static_cast<std::uint64_t>(rd()) << 32) ^ static_cast<std::uint64_t>(rd());
    std::filesystem::path tmp_path = dir / std::format("cu_sort_{:016x}_{}.tmp", tag, run_id);

    auto out = coreutils::io::open_output(tmp_path.string(), true, false);
    if (!out) return std::unexpected(out.error());

    BufferedWriter writer(out->get());
    std::string_view prev;
    bool has_prev = false;
    for (const auto& line : lines) {
        if (opts.unique && has_prev && cmp.compare_keys(prev, line) == 0) {
            continue;
        }
        if (auto r = writer.write_line(line, opts.delim); !r) return std::unexpected(r.error());
        prev = line;
        has_prev = true;
    }
    if (auto r = writer.flush(); !r) return std::unexpected(r.error());
    lines.clear();
    return tmp_path.string();
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    enum OptId {
        kHelp = 1000,
        kVersion,
        kRandomSource,
        kCheckQuiet,
        kParallel,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 26> kSpecs = {{
        {'b', "ignore-leading-blanks", coreutils::args::ArgRequirement::None, 'b'},
        {'d', "dictionary-order",      coreutils::args::ArgRequirement::None, 'd'},
        {'f', "ignore-case",           coreutils::args::ArgRequirement::None, 'f'},
        {'g', "general-numeric-sort",  coreutils::args::ArgRequirement::None, 'g'},
        {'h', "human-numeric-sort",    coreutils::args::ArgRequirement::None, 'h'},
        {'i', "ignore-nonprinting",    coreutils::args::ArgRequirement::None, 'i'},
        {'M', "month-sort",            coreutils::args::ArgRequirement::None, 'M'},
        {'n', "numeric-sort",          coreutils::args::ArgRequirement::None, 'n'},
        {'R', "random-sort",           coreutils::args::ArgRequirement::None, 'R'},
        {'\0', "random-source",        coreutils::args::ArgRequirement::Required, kRandomSource},
        {'r', "reverse",               coreutils::args::ArgRequirement::None, 'r'},
        {'V', "version-sort",          coreutils::args::ArgRequirement::None, 'V'},
        {'c', "check",                 coreutils::args::ArgRequirement::Optional, 'c'},
        {'C', "",                      coreutils::args::ArgRequirement::None, kCheckQuiet},
        {'k', "key",                   coreutils::args::ArgRequirement::Required, 'k'},
        {'m', "merge",                 coreutils::args::ArgRequirement::None, 'm'},
        {'o', "output",                coreutils::args::ArgRequirement::Required, 'o'},
        {'\0', "parallel",             coreutils::args::ArgRequirement::Required, kParallel},
        {'s', "stable",                coreutils::args::ArgRequirement::None, 's'},
        {'S', "buffer-size",           coreutils::args::ArgRequirement::Required, 'S'},
        {'t', "field-separator",       coreutils::args::ArgRequirement::Required, 't'},
        {'T', "temporary-directory",   coreutils::args::ArgRequirement::Required, 'T'},
        {'u', "unique",                coreutils::args::ArgRequirement::None, 'u'},
        {'z', "zero-terminated",       coreutils::args::ArgRequirement::None, 'z'},
        {'\0', "help",                 coreutils::args::ArgRequirement::None, kHelp},
        {'\0', "version",              coreutils::args::ArgRequirement::None, kVersion},
    }};

    auto parsed = coreutils::args::parse(argc, argv, kSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kMisuse;
    }

    if (parsed->has_id(kHelp)) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kVersion)) {
        coreutils::print_version(kProgramFallback);
        return coreutils::exit_code::kSuccess;
    }

    SortOptions opts{};
    std::vector<std::string_view> raw_keys;

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'b':
                opts.global_flags.ignore_blanks_start = true;
                opts.global_flags.ignore_blanks_end = true;
                break;
            case 'd': opts.global_flags.dictionary_order = true; break;
            case 'f': opts.global_flags.ignore_case = true; break;
            case 'g': opts.global_flags.general_numeric = true; break;
            case 'h': opts.global_flags.human_numeric = true; break;
            case 'i': opts.global_flags.ignore_nonprinting = true; break;
            case 'M': opts.global_flags.month_sort = true; break;
            case 'n': opts.global_flags.numeric = true; break;
            case 'R': opts.global_flags.random_sort = true; break;
            case 'r': opts.global_flags.reverse = true; break;
            case 'V': opts.global_flags.version_sort = true; break;
            case kRandomSource:
                opts.random_source = *opt.value;
                break;
            case 'c':
                if (!opt.value || *opt.value == "diagnose-first") {
                    opts.check_mode = CheckMode::DiagnoseFirst;
                } else if (*opt.value == "quiet" || *opt.value == "silent") {
                    opts.check_mode = CheckMode::Quiet;
                } else {
                    coreutils::error_msg(prog, "invalid argument '{}' for '--check'", *opt.value);
                    return coreutils::exit_code::kMisuse;
                }
                break;
            case kCheckQuiet:
                opts.check_mode = CheckMode::Quiet;
                break;
            case 'k':
                raw_keys.emplace_back(*opt.value);
                break;
            case 'm':
                opts.merge_only = true;
                break;
            case 'o':
                opts.output_file = *opt.value;
                break;
            case kParallel: {
                auto n = coreutils::parse::parse_uint64(*opt.value);
                if (!n || *n == 0) {
                    coreutils::error_msg(prog, "invalid number of threads: '{}'", *opt.value);
                    return coreutils::exit_code::kMisuse;
                }
                opts.parallel = static_cast<std::size_t>(std::min<std::uint64_t>(*n, 256));
                break;
            }
            case 's':
                opts.stable = true;
                break;
            case 'S': {
                auto sz = parse_buffer_size(*opt.value);
                if (!sz) {
                    coreutils::error_msg(prog, "{}", sz.error());
                    return coreutils::exit_code::kMisuse;
                }
                opts.buffer_size = *sz;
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
                    return coreutils::exit_code::kMisuse;
                }
                break;
            }
            case 'T':
                opts.temp_dir = *opt.value;
                break;
            case 'u':
                opts.unique = true;
                break;
            case 'z':
                opts.delim = '\0';
                break;
            default:
                break;
        }
    }

    // Enable locale collation when LC_COLLATE / LC_ALL / LANG specifies a non-C/POSIX locale
    {
        const char* lc = std::getenv("LC_ALL");
        if (!lc || !*lc) lc = std::getenv("LC_COLLATE");
        if (!lc || !*lc) lc = std::getenv("LANG");
        if (lc && *lc && std::string_view(lc) != "C" && std::string_view(lc) != "POSIX" &&
            std::string_view(lc) != "C.UTF-8") {
            if (const char* set_lc = std::setlocale(LC_COLLATE, "");
                set_lc && std::string_view(set_lc) != "C" && std::string_view(set_lc) != "POSIX") {
                opts.use_locale_collate = true;
            }
        }
    }

    if (opts.global_flags.numeric_mode_count() > 1) {
        coreutils::error_msg(prog, "incompatible sort ordering options");
        return coreutils::exit_code::kMisuse;
    }

    for (std::string_view rk : raw_keys) {
        auto ks = parse_keydef(rk, opts.global_flags);
        if (!ks) {
            coreutils::error_msg(prog, "{}", ks.error());
            return coreutils::exit_code::kMisuse;
        }
        opts.keys.push_back(*ks);
    }

    // Initialize random seed for -R if needed
    bool needs_random = opts.global_flags.random_sort ||
        std::ranges::any_of(opts.keys, [](const KeySpec& k) { return k.flags.random_sort; });
    if (needs_random) {
        if (opts.random_source) {
            auto rfp = coreutils::io::open_input(*opts.random_source, true);
            if (!rfp) {
                coreutils::error_msg(prog, "{}", rfp.error());
                return coreutils::exit_code::kMisuse;
            }
            std::uint64_t seed = 0;
            if (std::fread(&seed, 1, sizeof(seed), rfp->get()) < sizeof(seed)) {
                coreutils::error_msg(prog, "{}: end of file", *opts.random_source);
                return coreutils::exit_code::kMisuse;
            }
            opts.random_seed = seed;
        } else {
            std::random_device rd;
            opts.random_seed = (static_cast<std::uint64_t>(rd()) << 32) ^ static_cast<std::uint64_t>(rd());
        }
    }

    std::vector<std::string> files = parsed->operands;
    if (files.empty()) {
        files.emplace_back("-");
    }

    if (opts.check_mode != CheckMode::None) {
        return run_check(prog, opts, files);
    }

    // Merge mode (-m)
    if (opts.merge_only) {
        // If -o coincides with an input file, buffer output into memory or temp file?
        // For merge, check if output_file matches any input path; if so write to temp then move.
        if (opts.output_file && *opts.output_file != "-") {
            auto out_fp = coreutils::io::open_output(*opts.output_file, true, false);
            if (!out_fp) {
                coreutils::error_msg(prog, "{}", out_fp.error());
                return coreutils::exit_code::kMisuse;
            }
            auto r = merge_files(opts, files, out_fp->get());
            if (!r) {
                coreutils::error_msg(prog, "{}", r.error());
                return coreutils::exit_code::kMisuse;
            }
            return coreutils::exit_code::kSuccess;
        } else {
            auto r = merge_files(opts, files, stdout);
            if (!r) {
                coreutils::error_msg(prog, "{}", r.error());
                return coreutils::exit_code::kMisuse;
            }
            return coreutils::exit_code::kSuccess;
        }
    }

    // Fast contiguous Line Arena path when -S spillover is not requested:
    // Reads all inputs into one contiguous byte buffer and sorts zero-copy std::string_view slices!
    if (!opts.buffer_size) {
        std::vector<char> arena;
        std::array<char, coreutils::io::kBufferSize> io_buf{};
        for (const auto& path : files) {
            auto fp = coreutils::io::open_input(path, true);
            if (!fp) {
                coreutils::error_msg(prog, "{}", fp.error());
                return coreutils::exit_code::kMisuse;
            }
            const std::size_t start_size = arena.size();
            while (true) {
                const std::size_t n = std::fread(io_buf.data(), 1, io_buf.size(), fp->get());
                if (n > 0) {
                    arena.insert(arena.end(), io_buf.data(), io_buf.data() + n);
                }
                if (n < io_buf.size()) {
                    if (std::ferror(fp->get())) {
                        coreutils::error_msg(prog, "{}: {}", path, coreutils::io::errno_message(errno));
                        return coreutils::exit_code::kMisuse;
                    }
                    break;
                }
            }
            if (arena.size() > start_size && arena.back() != opts.delim) {
                arena.push_back(opts.delim);
            }
        }

        // Index line slices in a single memchr pass
        std::vector<std::string_view> views;
        views.reserve(arena.size() / 32 + 16);
        const char* p = arena.data();
        const char* const end = p + arena.size();
        while (p < end) {
            const void* hit = std::memchr(p, static_cast<unsigned char>(opts.delim), static_cast<std::size_t>(end - p));
            const char* line_end = hit ? static_cast<const char*>(hit) : end;
            views.emplace_back(p, static_cast<std::size_t>(line_end - p));
            p = hit ? (line_end + 1) : end;
        }

        coreutils::io::UniqueFile out_owner(stdout, coreutils::io::FileCloser{false});
        if (opts.output_file && *opts.output_file != "-") {
            auto opened = coreutils::io::open_output(*opts.output_file, true, false);
            if (!opened) {
                coreutils::error_msg(prog, "{}", opened.error());
                return coreutils::exit_code::kMisuse;
            }
            out_owner = std::move(*opened);
        }

        LineComparator cmp(opts);
        parallel_sort_items(views, opts, cmp);

        BufferedWriter writer(out_owner.get());
        std::string_view prev;
        bool has_prev = false;
        for (std::string_view line : views) {
            if (opts.unique && has_prev && cmp.compare_keys(prev, line) == 0) {
                continue;
            }
            if (auto r = writer.write_line(line, opts.delim); !r) {
                coreutils::error_msg(prog, "write error: {}", r.error());
                return coreutils::exit_code::kMisuse;
            }
            prev = line;
            has_prev = true;
        }
        if (auto r = writer.flush(); !r) {
            coreutils::error_msg(prog, "write error: {}", r.error());
            return coreutils::exit_code::kMisuse;
        }
        return coreutils::exit_code::kSuccess;
    }

    // Read all input lines (spilling to temporary files if -S threshold is exceeded)
    std::vector<std::string> lines;
    std::vector<std::string> temp_runs;
    std::size_t current_bytes = 0;

    auto cleanup_temps = [&]() {
        std::error_code ec;
        for (const auto& tp : temp_runs) {
            std::filesystem::remove(tp, ec);
        }
    };

    for (const auto& path : files) {
        auto fp = coreutils::io::open_input(path, true);
        if (!fp) {
            cleanup_temps();
            coreutils::error_msg(prog, "{}", fp.error());
            return coreutils::exit_code::kMisuse;
        }

        std::string rec;
        while (true) {
            auto ok = coreutils::io::read_record(fp->get(), rec, opts.delim);
            if (!ok) {
                cleanup_temps();
                coreutils::error_msg(prog, "{}: {}", path, ok.error());
                return coreutils::exit_code::kMisuse;
            }
            if (!*ok) break;
            strip_trailing_delim(rec, opts.delim);
            current_bytes += rec.size() + sizeof(std::string);
            lines.push_back(std::move(rec));

            if (opts.buffer_size && current_bytes >= *opts.buffer_size && lines.size() > 1) {
                auto run = spill_temp_run(opts, lines, temp_runs.size());
                if (!run) {
                    cleanup_temps();
                    coreutils::error_msg(prog, "{}", run.error());
                    return coreutils::exit_code::kMisuse;
                }
                temp_runs.push_back(std::move(*run));
                current_bytes = 0;
            }
        }
    }

    // All inputs have now been completely read, so opening -o even if it overwrites an input file is safe!
    coreutils::io::UniqueFile out_owner(stdout, coreutils::io::FileCloser{false});
    if (opts.output_file && *opts.output_file != "-") {
        auto opened = coreutils::io::open_output(*opts.output_file, true, false);
        if (!opened) {
            cleanup_temps();
            coreutils::error_msg(prog, "{}", opened.error());
            return coreutils::exit_code::kMisuse;
        }
        out_owner = std::move(*opened);
    }

    if (!temp_runs.empty()) {
        if (!lines.empty()) {
            auto run = spill_temp_run(opts, lines, temp_runs.size());
            if (!run) {
                cleanup_temps();
                coreutils::error_msg(prog, "{}", run.error());
                return coreutils::exit_code::kMisuse;
            }
            temp_runs.push_back(std::move(*run));
        }
        auto mr = merge_files(opts, temp_runs, out_owner.get());
        cleanup_temps();
        if (!mr) {
            coreutils::error_msg(prog, "{}", mr.error());
            return coreutils::exit_code::kMisuse;
        }
        return coreutils::exit_code::kSuccess;
    }

    // Pure in-memory sort (single-threaded or multi-threaded via --parallel=N)
    LineComparator cmp(opts);
    parallel_sort_lines(lines, opts, cmp);

    BufferedWriter writer(out_owner.get());
    std::string_view prev;
    bool has_prev = false;
    for (const auto& line : lines) {
        if (opts.unique && has_prev && cmp.compare_keys(prev, line) == 0) {
            continue;
        }
        if (auto r = writer.write_line(line, opts.delim); !r) {
            coreutils::error_msg(prog, "write error: {}", r.error());
            return coreutils::exit_code::kMisuse;
        }
        prev = line;
        has_prev = true;
    }
    if (auto r = writer.flush(); !r) {
        coreutils::error_msg(prog, "write error: {}", r.error());
        return coreutils::exit_code::kMisuse;
    }
    return coreutils::exit_code::kSuccess;
}
