/**
 * @file tr.cpp
 * @brief Modern C++26 implementation of GNU `tr` (translate or delete characters).
 *
 * Key C++26 & Systems Concepts Demonstrated:
 *  - Full GNU SET1/SET2 specification parser supporting ranges (`a-z`), POSIX character classes
 *    (`[:alnum:]`, `[:alpha:]`, `[:blank:]`, `[:cntrl:]`, `[:digit:]`, `[:graph:]`, `[:lower:]`,
 *    `[:print:]`, `[:punct:]`, `[:space:]`, `[:upper:]`, `[:xdigit:]`), repeat constructs
 *    (`[c*n]`, `[c*]`), equivalence classes (`[=c=]`), and octal/backslash escapes.
 *  - 256-entry precomputed byte lookup tables (`xlate`, `delete_set`, `squeeze_set`) enabling
 *    branch-minimal, allocation-free 64 KiB streaming translation.
 *  - Complete GNU flag semantics: `-c`/`-C`/`--complement`, `-d`/`--delete`, `-s`/`--squeeze-repeats`,
 *    and `-t`/`--truncate-set1`.
 *
 * Algorithm Design:
 *  1. Parse `SET1` (and optional `SET2`) into structured token lists preserving indefinite repeats
 *     (`[c*]`) so `SET2` can expand accurately to match `SET1`'s length (after complement if `-c`).
 *  2. Compile the resulting byte mappings into fixed 256-byte lookup arrays.
 *  3. Stream `stdin` to `stdout` in 64 KiB buffers applying delete, translate, and/or squeeze passes
 *     at memory-bandwidth speed.
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <format>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "tr";

struct SetSpec {
    std::vector<std::uint8_t> bytes;
    std::optional<std::size_t> indefinite_repeat_pos;
    std::uint8_t indefinite_repeat_char = 0;
    bool has_lower_or_upper_class = false;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... STRING1 [STRING2]", prog);
    std::println("Translate, squeeze, and/or delete characters from standard input,");
    std::println("writing to standard output.");
    std::println("");
    std::println("  -c, -C, --complement    use the complement of ARRAY1");
    std::println("  -d, --delete            delete characters in ARRAY1, do not translate");
    std::println("  -s, --squeeze-repeats   replace each sequence of a repeated character");
    std::println("                            that is listed in the last specified ARRAY,");
    std::println("                            with a single occurrence of that character");
    std::println("  -t, --truncate-set1     first truncate ARRAY1 to length of ARRAY2");
    std::println("      --help              display this help and exit");
    std::println("      --version           output version information and exit");
}

[[nodiscard]] std::expected<std::vector<std::uint8_t>, std::string>
expand_char_class(std::string_view name) {
    std::vector<std::uint8_t> out;
    auto push_pred = [&](auto pred) {
        for (int c = 0; c < 256; ++c) {
            if (pred(static_cast<unsigned char>(c))) {
                out.push_back(static_cast<std::uint8_t>(c));
            }
        }
    };

    if (name == "alnum") {
        push_pred([](unsigned char c) { return std::isalnum(c) != 0; });
    } else if (name == "alpha") {
        push_pred([](unsigned char c) { return std::isalpha(c) != 0; });
    } else if (name == "blank") {
        out = {'\t', ' '};
    } else if (name == "cntrl") {
        push_pred([](unsigned char c) { return std::iscntrl(c) != 0; });
    } else if (name == "digit") {
        push_pred([](unsigned char c) { return std::isdigit(c) != 0; });
    } else if (name == "graph") {
        push_pred([](unsigned char c) { return std::isgraph(c) != 0; });
    } else if (name == "lower") {
        push_pred([](unsigned char c) { return std::islower(c) != 0; });
    } else if (name == "print") {
        push_pred([](unsigned char c) { return std::isprint(c) != 0; });
    } else if (name == "punct") {
        push_pred([](unsigned char c) { return std::ispunct(c) != 0; });
    } else if (name == "space") {
        push_pred([](unsigned char c) { return std::isspace(c) != 0; });
    } else if (name == "upper") {
        push_pred([](unsigned char c) { return std::isupper(c) != 0; });
    } else if (name == "xdigit") {
        push_pred([](unsigned char c) { return std::isxdigit(c) != 0; });
    } else {
        return std::unexpected(std::format("invalid character class '{}'", name));
    }
    return out;
}

/// Unescape a single character (or backslash escape) starting at `s[pos]`, advancing `pos`.
[[nodiscard]] std::uint8_t parse_single_char(std::string_view s, std::size_t& pos, bool& was_escaped) noexcept {
    was_escaped = false;
    if (s[pos] != '\\' || pos + 1 >= s.size()) {
        return static_cast<std::uint8_t>(s[pos++]);
    }
    was_escaped = true;
    ++pos; // skip '\'
    const char c = s[pos];
    if (c >= '0' && c <= '7') {
        unsigned int val = static_cast<unsigned int>(c - '0');
        ++pos;
        if (pos < s.size() && s[pos] >= '0' && s[pos] <= '7') {
            val = val * 8 + static_cast<unsigned int>(s[pos] - '0');
            ++pos;
            if (pos < s.size() && s[pos] >= '0' && s[pos] <= '7') {
                const unsigned int next_val = val * 8 + static_cast<unsigned int>(s[pos] - '0');
                if (next_val <= 255) {
                    val = next_val;
                    ++pos;
                }
            }
        }
        return static_cast<std::uint8_t>(val);
    }
    ++pos;
    switch (c) {
        case '\\': return '\\';
        case 'a':  return '\a';
        case 'b':  return '\b';
        case 'f':  return '\f';
        case 'n':  return '\n';
        case 'r':  return '\r';
        case 't':  return '\t';
        case 'v':  return '\v';
        default:   return static_cast<std::uint8_t>(c);
    }
}

/// Parse a decimal or octal (leading '0') repeat count in `[c*n]`.
[[nodiscard]] std::expected<std::size_t, std::string> parse_repeat_count(std::string_view num) {
    if (num.empty()) return 0;
    const int base = (num[0] == '0') ? 8 : 10;
    std::size_t val = 0;
    for (char ch : num) {
        if (ch < '0' || ch >= '0' + base) {
            return std::unexpected(std::format("invalid repeat count '{}' in [c*n] construct", num));
        }
        const std::size_t digit = static_cast<std::size_t>(ch - '0');
        if (val > (std::size_t{1} << 24)) {
            return std::unexpected(std::format("repeat count '{}' is too large", num));
        }
        val = val * static_cast<std::size_t>(base) + digit;
    }
    return val;
}

[[nodiscard]] std::expected<SetSpec, std::string> parse_set(std::string_view s, bool is_set2) {
    SetSpec spec;
    std::size_t pos = 0;

    while (pos < s.size()) {
        // Check bracket constructs: [:class:], [=c=], [c*n], [c*]
        if (s[pos] == '[') {
            // 1. Character class: [:name:]
            if (pos + 2 < s.size() && s[pos + 1] == ':') {
                const std::size_t close = s.find(":]", pos + 2);
                if (close != std::string_view::npos) {
                    const std::string_view cname = s.substr(pos + 2, close - (pos + 2));
                    auto cls = expand_char_class(cname);
                    if (!cls) return std::unexpected(cls.error());
                    if (cname == "lower" || cname == "upper") {
                        spec.has_lower_or_upper_class = true;
                    }
                    spec.bytes.insert(spec.bytes.end(), cls->begin(), cls->end());
                    pos = close + 2;
                    continue;
                }
            }

            // 2. Equivalence class: [=c=]
            if (pos + 2 < s.size() && s[pos + 1] == '=') {
                std::size_t p = pos + 2;
                if (p < s.size()) {
                    bool esc = false;
                    const std::uint8_t ch = parse_single_char(s, p, esc);
                    if (p + 1 < s.size() && s[p] == '=' && s[p + 1] == ']') {
                        spec.bytes.push_back(ch);
                        pos = p + 2;
                        continue;
                    }
                }
            }

            // 3. Repeat construct: [c*n] or [c*]
            {
                std::size_t p = pos + 1;
                if (p < s.size()) {
                    bool esc = false;
                    const std::uint8_t ch = parse_single_char(s, p, esc);
                    if (p < s.size() && s[p] == '*') {
                        const std::size_t close = s.find(']', p + 1);
                        if (close != std::string_view::npos) {
                            const std::string_view num_str = s.substr(p + 1, close - (p + 1));
                            auto count = parse_repeat_count(num_str);
                            if (!count) return std::unexpected(count.error());
                            if (*count == 0) {
                                if (!is_set2) {
                                    return std::unexpected("the [c*] repeat construct may not appear in string1");
                                }
                                if (spec.indefinite_repeat_pos.has_value()) {
                                    return std::unexpected("only one [c*] repeat construct may appear in string2");
                                }
                                spec.indefinite_repeat_pos = spec.bytes.size();
                                spec.indefinite_repeat_char = ch;
                            } else {
                                spec.bytes.insert(spec.bytes.end(), *count, ch);
                            }
                            pos = close + 1;
                            continue;
                        }
                    }
                }
            }
        }

        // Single character or range c1-c2
        bool esc1 = false;
        const std::uint8_t c1 = parse_single_char(s, pos, esc1);

        // Check for range `c1-c2` (must have '-' followed by another character)
        if (pos + 1 < s.size() && s[pos] == '-') {
            std::size_t next_pos = pos + 1;
            bool esc2 = false;
            const std::uint8_t c2 = parse_single_char(s, next_pos, esc2);
            if (c1 > c2) {
                return std::unexpected(std::format(
                    "range-endpoints of '{}-{}' are in reverse collating sequence order",
                    static_cast<char>(c1), static_cast<char>(c2)));
            }
            for (unsigned int v = c1; v <= c2; ++v) {
                spec.bytes.push_back(static_cast<std::uint8_t>(v));
            }
            pos = next_pos;
            continue;
        }

        spec.bytes.push_back(c1);
    }

    return spec;
}

[[nodiscard]] std::vector<std::uint8_t> complement_bytes(const std::vector<std::uint8_t>& in) {
    std::array<bool, 256> present{};
    for (std::uint8_t b : in) present[b] = true;
    std::vector<std::uint8_t> out;
    out.reserve(256);
    for (int i = 0; i < 256; ++i) {
        if (!present[static_cast<std::size_t>(i)]) {
            out.push_back(static_cast<std::uint8_t>(i));
        }
    }
    return out;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    enum OptId : int {
        kHelp = 256,
        kVersion,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 7> kSpecs = {{
        {'c', "complement", coreutils::args::ArgRequirement::None, 'c'},
        {'C', "", coreutils::args::ArgRequirement::None, 'c'},
        {'d', "delete", coreutils::args::ArgRequirement::None, 'd'},
        {'s', "squeeze-repeats", coreutils::args::ArgRequirement::None, 's'},
        {'t', "truncate-set1", coreutils::args::ArgRequirement::None, 't'},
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
        coreutils::print_version("tr");
        return coreutils::exit_code::kSuccess;
    }

    const bool opt_complement = parsed->has_id('c');
    const bool opt_delete = parsed->has_id('d');
    const bool opt_squeeze = parsed->has_id('s');
    const bool opt_truncate = parsed->has_id('t');
    const auto& operands = parsed->operands;

    // Validate operand count according to GNU tr rules
    if (operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const bool need_two = (!opt_delete && !opt_squeeze) || (opt_delete && opt_squeeze);
    if (need_two && operands.size() < 2) {
        coreutils::error_msg(prog, "missing operand after '{}'", operands[0]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (opt_delete && !opt_squeeze && operands.size() > 1) {
        coreutils::error_msg(prog, "extra operand '{}'", operands[1]);
        std::println(stderr, "Only one string may be given when deleting without squeezing repeats.");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (operands.size() > 2) {
        coreutils::error_msg(prog, "extra operand '{}'", operands[2]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const bool translating = !opt_delete && (operands.size() == 2);

    auto set1_res = parse_set(operands[0], false);
    if (!set1_res) {
        coreutils::error_msg(prog, "{}", set1_res.error());
        return coreutils::exit_code::kFailure;
    }

    std::vector<std::uint8_t> set1 = opt_complement ? complement_bytes(set1_res->bytes) : std::move(set1_res->bytes);

    std::vector<std::uint8_t> set2;
    if (operands.size() == 2) {
        auto set2_res = parse_set(operands[1], true);
        if (!set2_res) {
            coreutils::error_msg(prog, "{}", set2_res.error());
            return coreutils::exit_code::kFailure;
        }
        set2 = std::move(set2_res->bytes);
        if (set2_res->indefinite_repeat_pos.has_value()) {
            const std::size_t insert_at = *set2_res->indefinite_repeat_pos;
            const std::size_t fill = (set1.size() > set2.size()) ? (set1.size() - set2.size()) : 0;
            set2.insert(set2.begin() + static_cast<std::ptrdiff_t>(insert_at),
                        fill, set2_res->indefinite_repeat_char);
        }
    }

    // Build lookup tables
    std::array<std::uint8_t, 256> xlate{};
    for (int i = 0; i < 256; ++i) xlate[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(i);
    std::array<bool, 256> del_mask{};
    std::array<bool, 256> squeeze_mask{};

    if (opt_delete) {
        for (std::uint8_t b : set1) del_mask[b] = true;
        if (opt_squeeze) {
            for (std::uint8_t b : set2) squeeze_mask[b] = true;
        }
    } else if (translating) {
        if (opt_truncate) {
            if (set1.size() > set2.size()) {
                set1.resize(set2.size());
            }
        } else if (!set1.empty()) {
            if (set2.empty()) {
                coreutils::error_msg(prog, "when not truncating set1, string2 must be non-empty");
                return coreutils::exit_code::kFailure;
            }
            if (set2.size() < set1.size()) {
                set2.resize(set1.size(), set2.back());
            }
        }
        for (std::size_t i = 0; i < set1.size(); ++i) {
            xlate[set1[i]] = set2[i];
        }
        if (opt_squeeze) {
            for (std::uint8_t b : set2) squeeze_mask[b] = true;
        }
    } else if (opt_squeeze) {
        // Squeeze only (-s SET1)
        for (std::uint8_t b : set1) squeeze_mask[b] = true;
    }

    // High-speed 64 KiB streaming loop
    std::array<std::uint8_t, coreutils::io::kBufferSize> in_buf{};
    std::array<std::uint8_t, coreutils::io::kBufferSize> out_buf{};
    int last_emitted = -1;

    while (true) {
        const std::size_t n = std::fread(in_buf.data(), 1, in_buf.size(), stdin);
        if (n > 0) {
            std::size_t out_n = 0;
            if (opt_delete && !opt_squeeze) {
                for (std::size_t i = 0; i < n; ++i) {
                    const std::uint8_t b = in_buf[i];
                    if (!del_mask[b]) {
                        out_buf[out_n++] = b;
                    }
                }
            } else if (opt_delete && opt_squeeze) {
                for (std::size_t i = 0; i < n; ++i) {
                    const std::uint8_t b = in_buf[i];
                    if (del_mask[b]) continue;
                    if (static_cast<int>(b) == last_emitted && squeeze_mask[b]) continue;
                    out_buf[out_n++] = b;
                    last_emitted = static_cast<int>(b);
                }
            } else if (translating && !opt_squeeze) {
                for (std::size_t i = 0; i < n; ++i) {
                    out_buf[out_n++] = xlate[in_buf[i]];
                }
            } else if (translating && opt_squeeze) {
                for (std::size_t i = 0; i < n; ++i) {
                    const std::uint8_t b = xlate[in_buf[i]];
                    if (static_cast<int>(b) == last_emitted && squeeze_mask[b]) continue;
                    out_buf[out_n++] = b;
                    last_emitted = static_cast<int>(b);
                }
            } else {
                // Squeeze only
                for (std::size_t i = 0; i < n; ++i) {
                    const std::uint8_t b = in_buf[i];
                    if (static_cast<int>(b) == last_emitted && squeeze_mask[b]) continue;
                    out_buf[out_n++] = b;
                    last_emitted = static_cast<int>(b);
                }
            }

            if (out_n > 0) {
                auto w = coreutils::io::write_all(
                    stdout, std::as_bytes(std::span<const std::uint8_t>(out_buf.data(), out_n)));
                if (!w) {
                    coreutils::error_msg(prog, "write error: {}", w.error());
                    return coreutils::exit_code::kFailure;
                }
            }
        }

        if (n < in_buf.size()) {
            if (std::ferror(stdin)) {
                coreutils::error_msg(prog, "read error: {}", coreutils::io::errno_message(errno));
                return coreutils::exit_code::kFailure;
            }
            break;
        }
    }

    return coreutils::exit_code::kSuccess;
}
