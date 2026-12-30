// expr.cpp - Evaluate expressions
//
// Modern C++26 implementation of POSIX / GNU `expr`.
//
// Key C++26 & design concepts demonstrated:
// - Recursive-descent parser matching exact POSIX/GNU operator precedence:
//   `|`, `&`, `< <= = == != >= >`, `+ -`, `* / %`, `:`, and prefix primitives
//   (`match`, `substr`, `index`, `length`, `+ TOKEN`, `( EXPR )`).
// - Arbitrary-precision integer arithmetic powered by `coreutils::math::BigInt`.
// - Anchored Basic Regular Expression (BRE) matching with `\(...\)` group extraction
//   (native POSIX `<regex.h>` on Linux/macOS and `std::regex` on Windows).
// - Exact GNU exit codes: 0 (non-null/non-zero), 1 (null/0), 2 (invalid expr), 3 (exec error).

#include "coreutils/args.hpp"
#include "coreutils/bigint.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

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

#if !defined(_WIN32)
#include <regex.h>
#else
#include <regex>
#endif

namespace {

constexpr std::string_view kProgramFallback = "expr";
constexpr int kExitNullOrZero = 1;
constexpr int kExitInvalidExpr = 2;
constexpr int kExitExecError = 3;

void print_help(std::string_view prog) {
    std::println("Usage: {} EXPRESSION", prog);
    std::println("  or:  {} OPTION", prog);
    std::println("");
    std::println("      --help     display this help and exit");
    std::println("      --version  output version information and exit");
    std::println("");
    std::println("Print the value of EXPRESSION to standard output.  A blank line below");
    std::println("separates increasing precedence groups.  EXPRESSION may be:");
    std::println("");
    std::println("  ARG1 | ARG2       ARG1 if it is neither null nor 0, otherwise ARG2");
    std::println("  ARG1 & ARG2       ARG1 if neither argument is null or 0, otherwise 0");
    std::println("  ARG1 < ARG2       ARG1 is less than ARG2 (also <=, =, !=, >=, >)");
    std::println("  ARG1 + ARG2       arithmetic sum of ARG1 and ARG2 (also -)");
    std::println("  ARG1 * ARG2       arithmetic product of ARG1 and ARG2 (also /, %)");
    std::println("  STRING : REGEXP   anchored pattern match of REGEXP in STRING");
    std::println("  match STRING REGEXP        same as STRING : REGEXP");
    std::println("  substr STRING POS LENGTH   substring of STRING, POS counted from 1");
    std::println("  index STRING CHARS         index in STRING where any CHARS is found, or 0");
    std::println("  length STRING              length of STRING");
    std::println("  + TOKEN                    interpret TOKEN as a string, even if it is a keyword");
    std::println("  ( EXPRESSION )             value of EXPRESSION");
}

struct Value {
    bool is_int = false;
    coreutils::math::BigInt int_val = coreutils::math::BigInt(std::int64_t{0});
    std::string str_val;

    static Value from_int(coreutils::math::BigInt v) {
        Value val;
        val.is_int = true;
        val.int_val = std::move(v);
        return val;
    }

    static Value from_string(std::string s) {
        Value val;
        val.is_int = false;
        val.str_val = std::move(s);
        return val;
    }

    [[nodiscard]] std::string as_string() const {
        return is_int ? coreutils::math::to_string(int_val) : str_val;
    }

    [[nodiscard]] std::optional<coreutils::math::BigInt> try_as_int() const {
        if (is_int) return int_val;
        if (str_val.empty()) return std::nullopt;
        std::size_t i = 0;
        if (str_val[0] == '-') {
            if (str_val.size() == 1) return std::nullopt;
            i = 1;
        }
        for (; i < str_val.size(); ++i) {
            if (str_val[i] < '0' || str_val[i] > '9') return std::nullopt;
        }
        // Strip leading zeros so Boost cpp_int never interprets decimal as octal
        const bool neg = (str_val[0] == '-');
        std::size_t nz = neg ? 1 : 0;
        while (nz + 1 < str_val.size() && str_val[nz] == '0') ++nz;
        std::string canonical;
        if (neg && !(nz + 1 == str_val.size() && str_val[nz] == '0')) {
            canonical.push_back('-');
        }
        canonical.append(str_val.data() + nz, str_val.size() - nz);
        auto parsed = coreutils::math::parse_bigint(canonical);
        if (!parsed) return std::nullopt;
        return *parsed;
    }

    [[nodiscard]] bool is_null_or_zero() const {
        if (is_int) {
            return int_val == coreutils::math::BigInt(std::int64_t{0});
        }
        if (str_val.empty()) return true;
        std::size_t i = 0;
        if (str_val[0] == '-') {
            if (str_val.size() == 1) return false;
            i = 1;
        }
        for (; i < str_val.size(); ++i) {
            if (str_val[i] != '0') return false;
        }
        return true;
    }
};

// Anchored BRE regex match (STRING : REGEXP)
[[nodiscard]] std::expected<Value, std::string>
do_regex_match(const std::string& str, const std::string& pat) {
#if !defined(_WIN32)
    // Anchor at start of string via leading '^' unless already anchored
    std::string anchored;
    if (!pat.empty() && pat[0] == '^') {
        anchored = pat;
    } else {
        anchored.reserve(pat.size() + 1);
        anchored.push_back('^');
        anchored.append(pat);
    }

    regex_t re{};
    const int rc = regcomp(&re, anchored.c_str(), 0); // POSIX BRE
    if (rc != 0) {
        char errbuf[256]{};
        regerror(rc, &re, errbuf, sizeof(errbuf));
        return std::unexpected(std::string(errbuf));
    }

    const std::size_t nmatch = re.re_nsub + 1;
    std::vector<regmatch_t> pmatch(nmatch);
    const int exec_rc = regexec(&re, str.c_str(), nmatch, pmatch.data(), 0);
    const std::size_t nsub = re.re_nsub;
    regfree(&re);

    if (exec_rc == 0 && pmatch[0].rm_so == 0) {
        if (nsub > 0) {
            if (pmatch[1].rm_so >= 0 && pmatch[1].rm_eo >= pmatch[1].rm_so) {
                return Value::from_string(str.substr(
                    static_cast<std::size_t>(pmatch[1].rm_so),
                    static_cast<std::size_t>(pmatch[1].rm_eo - pmatch[1].rm_so)));
            }
            return Value::from_string("");
        }
        return Value::from_int(coreutils::math::BigInt(
            static_cast<std::int64_t>(pmatch[0].rm_eo)));
    }
    if (nsub > 0) {
        return Value::from_string("");
    }
    return Value::from_int(coreutils::math::BigInt(std::int64_t{0}));
#else
    try {
        std::regex re(pat, std::regex_constants::basic);
        std::smatch m;
        const bool matched = std::regex_search(str, m, re, std::regex_constants::match_continuous);
        const std::size_t nsub = re.mark_count();
        if (matched) {
            if (nsub > 0) {
                if (m.size() > 1 && m[1].matched) {
                    return Value::from_string(m[1].str());
                }
                return Value::from_string("");
            }
            return Value::from_int(coreutils::math::BigInt(static_cast<std::int64_t>(m[0].length())));
        }
        if (nsub > 0) return Value::from_string("");
        return Value::from_int(coreutils::math::BigInt(std::int64_t{0}));
    } catch (const std::regex_error& e) {
        return std::unexpected(std::string(e.what()));
    }
#endif
}

class Parser {
public:
    explicit Parser(std::span<const std::string_view> tokens) noexcept : tokens_(tokens) {}

    [[nodiscard]] std::expected<Value, std::string> parse_full() {
        auto val = parse_or(true);
        if (!val) return std::unexpected(val.error());
        if (!eof()) {
            return std::unexpected(std::format("syntax error: unexpected argument '{}'", peek()));
        }
        return val;
    }

private:
    std::span<const std::string_view> tokens_;
    std::size_t pos_ = 0;

    [[nodiscard]] bool eof() const noexcept { return pos_ >= tokens_.size(); }
    [[nodiscard]] std::string_view peek() const noexcept { return tokens_[pos_]; }
    std::string_view next() noexcept { return tokens_[pos_++]; }

    bool match_tok(std::string_view tok) noexcept {
        if (!eof() && peek() == tok) {
            ++pos_;
            return true;
        }
        return false;
    }

    // Precedence 1: |
    [[nodiscard]] std::expected<Value, std::string> parse_or(bool eval) {
        auto lhs = parse_and(eval);
        if (!lhs) return std::unexpected(lhs.error());
        while (match_tok("|")) {
            const bool eval_rhs = eval && lhs->is_null_or_zero();
            auto rhs = parse_and(eval_rhs);
            if (!rhs) return std::unexpected(rhs.error());
            if (eval && lhs->is_null_or_zero()) {
                lhs = std::move(rhs);
            }
        }
        return lhs;
    }

    // Precedence 2: &
    [[nodiscard]] std::expected<Value, std::string> parse_and(bool eval) {
        auto lhs = parse_rel(eval);
        if (!lhs) return std::unexpected(lhs.error());
        while (match_tok("&")) {
            const bool eval_rhs = eval && !lhs->is_null_or_zero();
            auto rhs = parse_rel(eval_rhs);
            if (!rhs) return std::unexpected(rhs.error());
            if (eval) {
                if (lhs->is_null_or_zero() || rhs->is_null_or_zero()) {
                    lhs = Value::from_int(coreutils::math::BigInt(std::int64_t{0}));
                }
            }
        }
        return lhs;
    }

    // Precedence 3: <, <=, =, ==, !=, >=, >
    [[nodiscard]] std::expected<Value, std::string> parse_rel(bool eval) {
        auto lhs = parse_add(eval);
        if (!lhs) return std::unexpected(lhs.error());

        while (!eof()) {
            const std::string_view op = peek();
            if (op != "<" && op != "<=" && op != "=" && op != "==" &&
                op != "!=" && op != ">=" && op != ">") {
                break;
            }
            next();
            auto rhs = parse_add(eval);
            if (!rhs) return std::unexpected(rhs.error());
            if (!eval) continue;

            int cmp = 0;
            auto li = lhs->try_as_int();
            auto ri = rhs->try_as_int();
            if (li && ri) {
                cmp = (*li < *ri) ? -1 : (*li > *ri ? 1 : 0);
            } else {
                const std::string ls = lhs->as_string();
                const std::string rs = rhs->as_string();
                const int c = ls.compare(rs);
                cmp = (c < 0) ? -1 : (c > 0 ? 1 : 0);
            }

            bool res = false;
            if (op == "<") res = (cmp < 0);
            else if (op == "<=") res = (cmp <= 0);
            else if (op == "=" || op == "==") res = (cmp == 0);
            else if (op == "!=") res = (cmp != 0);
            else if (op == ">=") res = (cmp >= 0);
            else if (op == ">") res = (cmp > 0);
            lhs = Value::from_int(coreutils::math::BigInt(std::int64_t{res ? 1 : 0}));
        }
        return lhs;
    }

    // Precedence 4: +, -
    [[nodiscard]] std::expected<Value, std::string> parse_add(bool eval) {
        auto lhs = parse_mul(eval);
        if (!lhs) return std::unexpected(lhs.error());

        while (!eof() && (peek() == "+" || peek() == "-")) {
            const std::string_view op = next();
            auto rhs = parse_mul(eval);
            if (!rhs) return std::unexpected(rhs.error());
            if (!eval) continue;

            auto li = lhs->try_as_int();
            auto ri = rhs->try_as_int();
            if (!li || !ri) {
                return std::unexpected("non-integer argument");
            }
            coreutils::math::BigInt arith = (op == "+")
                ? coreutils::math::BigInt(*li + *ri)
                : coreutils::math::BigInt(*li - *ri);
            lhs = Value::from_int(std::move(arith));
        }
        return lhs;
    }

    // Precedence 5: *, /, %
    [[nodiscard]] std::expected<Value, std::string> parse_mul(bool eval) {
        auto lhs = parse_colon(eval);
        if (!lhs) return std::unexpected(lhs.error());

        while (!eof() && (peek() == "*" || peek() == "/" || peek() == "%")) {
            const std::string_view op = next();
            auto rhs = parse_colon(eval);
            if (!rhs) return std::unexpected(rhs.error());
            if (!eval) continue;

            auto li = lhs->try_as_int();
            auto ri = rhs->try_as_int();
            if (!li || !ri) {
                return std::unexpected("non-integer argument");
            }
            if (op == "*") {
                lhs = Value::from_int(*li * *ri);
            } else {
                if (*ri == coreutils::math::BigInt(std::int64_t{0})) {
                    return std::unexpected("division by zero");
                }
                coreutils::math::BigInt arith = (op == "/")
                    ? coreutils::math::BigInt(*li / *ri)
                    : coreutils::math::BigInt(*li % *ri);
                lhs = Value::from_int(std::move(arith));
            }
        }
        return lhs;
    }

    // Precedence 6: :
    [[nodiscard]] std::expected<Value, std::string> parse_colon(bool eval) {
        auto lhs = parse_primary(eval);
        if (!lhs) return std::unexpected(lhs.error());

        while (match_tok(":")) {
            auto rhs = parse_primary(eval);
            if (!rhs) return std::unexpected(rhs.error());
            if (!eval) continue;

            auto matched = do_regex_match(lhs->as_string(), rhs->as_string());
            if (!matched) return std::unexpected(matched.error());
            lhs = std::move(*matched);
        }
        return lhs;
    }

    // Precedence 7: primaries
    [[nodiscard]] std::expected<Value, std::string> parse_primary(bool eval) {
        if (eof()) {
            return std::unexpected("syntax error: missing argument");
        }

        if (match_tok("(")) {
            auto inner = parse_or(eval);
            if (!inner) return std::unexpected(inner.error());
            if (!match_tok(")")) {
                return std::unexpected("syntax error: expecting ')'");
            }
            return inner;
        }

        if (match_tok(")")) {
            return std::unexpected("syntax error: unexpected ')'");
        }

        if (match_tok("+")) {
            if (eof()) {
                return std::unexpected("syntax error: missing argument after '+'");
            }
            return Value::from_string(std::string(next()));
        }

        if (match_tok("match")) {
            auto s = parse_primary(eval);
            if (!s) return std::unexpected(s.error());
            auto p = parse_primary(eval);
            if (!p) return std::unexpected(p.error());
            if (!eval) return Value::from_string("");
            return do_regex_match(s->as_string(), p->as_string());
        }

        if (match_tok("substr")) {
            auto s = parse_primary(eval);
            if (!s) return std::unexpected(s.error());
            auto pos_v = parse_primary(eval);
            if (!pos_v) return std::unexpected(pos_v.error());
            auto len_v = parse_primary(eval);
            if (!len_v) return std::unexpected(len_v.error());
            if (!eval) return Value::from_string("");

            const std::string str = s->as_string();
            auto pos_bi = pos_v->try_as_int();
            auto len_bi = len_v->try_as_int();
            const auto zero = coreutils::math::BigInt(std::int64_t{0});
            const auto slen_bi = coreutils::math::BigInt(static_cast<std::int64_t>(str.size()));
            if (!pos_bi || !len_bi || *pos_bi <= zero || *len_bi <= zero || *pos_bi > slen_bi) {
                return Value::from_string("");
            }
            auto pos_i64 = coreutils::parse::parse_uint64(coreutils::math::to_string(*pos_bi));
            if (!pos_i64 || *pos_i64 == 0 || *pos_i64 > str.size()) {
                return Value::from_string("");
            }
            const std::size_t start = static_cast<std::size_t>(*pos_i64 - 1);
            const std::size_t avail = str.size() - start;
            std::size_t count = avail;
            if (*len_bi < coreutils::math::BigInt(static_cast<std::int64_t>(avail))) {
                auto len_u64 = coreutils::parse::parse_uint64(coreutils::math::to_string(*len_bi));
                if (len_u64) count = static_cast<std::size_t>(*len_u64);
            }
            return Value::from_string(str.substr(start, count));
        }

        if (match_tok("index")) {
            auto s = parse_primary(eval);
            if (!s) return std::unexpected(s.error());
            auto chars = parse_primary(eval);
            if (!chars) return std::unexpected(chars.error());
            if (!eval) return Value::from_int(coreutils::math::BigInt(std::int64_t{0}));

            const std::string str = s->as_string();
            const std::string set = chars->as_string();
            const std::size_t idx = str.find_first_of(set);
            if (idx == std::string::npos) {
                return Value::from_int(coreutils::math::BigInt(std::int64_t{0}));
            }
            return Value::from_int(coreutils::math::BigInt(static_cast<std::int64_t>(idx + 1)));
        }

        if (match_tok("length")) {
            auto s = parse_primary(eval);
            if (!s) return std::unexpected(s.error());
            if (!eval) return Value::from_int(coreutils::math::BigInt(std::int64_t{0}));
            return Value::from_int(coreutils::math::BigInt(
                static_cast<std::int64_t>(s->as_string().size())));
        }

        return Value::from_string(std::string(next()));
    }
};

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    if (argc == 2) {
        const std::string_view arg1(argv[1]);
        if (arg1 == "--help") {
            print_help(prog);
            return coreutils::exit_code::kSuccess;
        }
        if (arg1 == "--version") {
            coreutils::print_version(kProgramFallback);
            return coreutils::exit_code::kSuccess;
        }
    }

    int start_idx = 1;
    if (argc >= 2 && std::string_view(argv[1]) == "--") {
        start_idx = 2;
    }

    if (start_idx >= argc) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return kExitInvalidExpr;
    }

    std::vector<std::string_view> tokens;
    tokens.reserve(static_cast<std::size_t>(argc - start_idx));
    for (int i = start_idx; i < argc; ++i) {
        tokens.emplace_back(argv[i]);
    }

    Parser parser(tokens);
    auto res = parser.parse_full();
    if (!res) {
        coreutils::error_msg(prog, "{}", res.error());
        return kExitInvalidExpr;
    }

    const std::string out = res->as_string();
    if (auto w = coreutils::io::write_all(stdout, out + "\n"); !w) {
        coreutils::error_msg(prog, "write error: {}", w.error());
        return kExitExecError;
    }
    if (std::fflush(stdout) != 0) {
        coreutils::error_msg(prog, "write error");
        return kExitExecError;
    }

    return res->is_null_or_zero() ? kExitNullOrZero : coreutils::exit_code::kSuccess;
}
