// expr — evaluate expressions (arithmetic, comparison, string, and regex).
// C++26 showcase: recursive-descent parser, std::expected, std::regex, std::from_chars.

#include <charconv>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <print>
#include <regex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

std::optional<std::int64_t> to_int(std::string_view s) noexcept {
    if (s.empty()) return std::nullopt;
    std::int64_t v = 0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || ptr != s.data() + s.size()) return std::nullopt;
    return v;
}

bool is_truthy(std::string_view s) noexcept {
    if (s.empty()) return false;
    if (auto n = to_int(s)) return *n != 0;
    return true;
}

[[nodiscard]] constexpr std::expected<std::int64_t, std::string_view> checked_add(std::int64_t a, std::int64_t b) noexcept {
    constexpr auto kMax = std::numeric_limits<std::int64_t>::max();
    constexpr auto kMin = std::numeric_limits<std::int64_t>::min();
    if ((b > 0 && a > kMax - b) || (b < 0 && a < kMin - b)) return std::unexpected("integer overflow");
    return a + b;
}

[[nodiscard]] constexpr std::expected<std::int64_t, std::string_view> checked_sub(std::int64_t a, std::int64_t b) noexcept {
    constexpr auto kMax = std::numeric_limits<std::int64_t>::max();
    constexpr auto kMin = std::numeric_limits<std::int64_t>::min();
    if ((b < 0 && a > kMax + b) || (b > 0 && a < kMin + b)) return std::unexpected("integer overflow");
    return a - b;
}

[[nodiscard]] constexpr std::expected<std::int64_t, std::string_view> checked_mul(std::int64_t a, std::int64_t b) noexcept {
    constexpr auto kMax = std::numeric_limits<std::int64_t>::max();
    constexpr auto kMin = std::numeric_limits<std::int64_t>::min();
    if (a == 0 || b == 0) return 0;
    if (a > 0) {
        if (b > 0 ? (a > kMax / b) : (b < kMin / a)) return std::unexpected("integer overflow");
    } else {
        if (b > 0 ? (a < kMin / b) : (b < kMax / a)) return std::unexpected("integer overflow");
    }
    return a * b;
}

[[nodiscard]] constexpr std::expected<std::int64_t, std::string_view> checked_div(std::int64_t a, std::int64_t b, bool mod) noexcept {
    constexpr auto kMin = std::numeric_limits<std::int64_t>::min();
    if (b == 0) return std::unexpected("division by zero");
    if (a == kMin && b == -1) return std::unexpected("integer overflow");
    return mod ? (a % b) : (a / b);
}

static_assert(!checked_add(std::numeric_limits<std::int64_t>::max(), 1).has_value());
static_assert(!checked_sub(std::numeric_limits<std::int64_t>::min(), 1).has_value());
static_assert(!checked_mul(std::numeric_limits<std::int64_t>::max(), 2).has_value());
static_assert(!checked_div(std::numeric_limits<std::int64_t>::min(), -1, false).has_value());
static_assert(checked_add(2, 3) == 5);

class Evaluator {
public:
    explicit Evaluator(std::span<const std::string_view> tok) : tok_(tok) {}

    std::expected<std::string, std::string> run() {
        auto v = parse_or();
        if (!v) return v;
        if (pos_ != tok_.size()) return std::unexpected(std::format("unexpected token '{}'", tok_[pos_]));
        return v;
    }

private:
    std::span<const std::string_view> tok_;
    std::size_t pos_ = 0;

    bool at_end() const noexcept { return pos_ >= tok_.size(); }
    std::string_view peek() const noexcept { return tok_[pos_]; }

    std::expected<std::string, std::string> parse_or() {
        auto lhs = parse_and();
        if (!lhs) return lhs;
        while (!at_end() && peek() == "|") {
            ++pos_;
            auto rhs = parse_and();
            if (!rhs) return rhs;
            if (!is_truthy(*lhs)) lhs = std::move(*rhs);
        }
        return lhs;
    }

    std::expected<std::string, std::string> parse_and() {
        auto lhs = parse_cmp();
        if (!lhs) return lhs;
        while (!at_end() && peek() == "&") {
            ++pos_;
            auto rhs = parse_cmp();
            if (!rhs) return rhs;
            if (!is_truthy(*lhs) || !is_truthy(*rhs)) *lhs = "0";
        }
        return lhs;
    }

    std::expected<std::string, std::string> parse_cmp() {
        auto lhs = parse_add();
        if (!lhs) return lhs;
        while (!at_end()) {
            const std::string_view op = peek();
            if (op != "=" && op != "!=" && op != "<" && op != "<=" && op != ">" && op != ">=") break;
            ++pos_;
            auto rhs = parse_add();
            if (!rhs) return rhs;
            int cmp = 0;
            if (auto a = to_int(*lhs), b = to_int(*rhs); a && b) {
                cmp = (*a < *b) ? -1 : (*a > *b ? 1 : 0);
            } else {
                cmp = lhs->compare(*rhs);
            }
            bool res = false;
            if (op == "=") res = (cmp == 0);
            else if (op == "!=") res = (cmp != 0);
            else if (op == "<") res = (cmp < 0);
            else if (op == "<=") res = (cmp <= 0);
            else if (op == ">") res = (cmp > 0);
            else if (op == ">=") res = (cmp >= 0);
            *lhs = res ? "1" : "0";
        }
        return lhs;
    }

    std::expected<std::string, std::string> parse_add() {
        auto lhs = parse_mul();
        if (!lhs) return lhs;
        while (!at_end() && (peek() == "+" || peek() == "-")) {
            const std::string_view op = tok_[pos_++];
            auto rhs = parse_mul();
            if (!rhs) return rhs;
            auto a = to_int(*lhs), b = to_int(*rhs);
            if (!a || !b) return std::unexpected("non-integer argument");
            const auto res = (op == "+") ? checked_add(*a, *b) : checked_sub(*a, *b);
            if (!res) return std::unexpected(std::string(res.error()));
            *lhs = std::to_string(*res);
        }
        return lhs;
    }

    std::expected<std::string, std::string> parse_mul() {
        auto lhs = parse_match();
        if (!lhs) return lhs;
        while (!at_end() && (peek() == "*" || peek() == "/" || peek() == "%")) {
            const std::string_view op = tok_[pos_++];
            auto rhs = parse_match();
            if (!rhs) return rhs;
            auto a = to_int(*lhs), b = to_int(*rhs);
            if (!a || !b) return std::unexpected("non-integer argument");
            const auto res = (op == "*") ? checked_mul(*a, *b) : checked_div(*a, *b, op == "%");
            if (!res) return std::unexpected(std::string(res.error()));
            *lhs = std::to_string(*res);
        }
        return lhs;
    }

    std::expected<std::string, std::string> parse_match() {
        auto lhs = parse_primary();
        if (!lhs) return lhs;
        while (!at_end() && peek() == ":") {
            ++pos_;
            auto rhs = parse_primary();
            if (!rhs) return rhs;
            try {
                const std::regex re(*rhs, std::regex::basic);
                std::smatch m;
                if (std::regex_search(*lhs, m, re, std::regex_constants::match_continuous)) {
                    *lhs = (m.size() > 1) ? m[1].str() : std::to_string(m[0].length());
                } else {
                    *lhs = (re.mark_count() > 0) ? "" : "0";
                }
            } catch (const std::regex_error& e) {
                return std::unexpected(std::format("invalid regex: {}", e.what()));
            }
        }
        return lhs;
    }

    std::expected<std::string, std::string> parse_primary() {
        if (at_end()) return std::unexpected("syntax error: missing argument");
        const std::string_view t = tok_[pos_++];
        if (t == "(") {
            auto inner = parse_or();
            if (!inner) return inner;
            if (at_end() || tok_[pos_++] != ")") return std::unexpected("missing ')'");
            return inner;
        }
        if (t == "length") {
            auto s = parse_primary();
            if (!s) return s;
            return std::to_string(s->size());
        }
        if (t == "substr") {
            auto s = parse_primary(), p = parse_primary(), l = parse_primary();
            if (!s || !p || !l) return std::unexpected("syntax error in substr");
            auto pos = to_int(*p), len = to_int(*l);
            if (!pos || !len || *pos <= 0 || *len <= 0 || static_cast<std::size_t>(*pos) > s->size()) return std::string{};
            return s->substr(static_cast<std::size_t>(*pos - 1), static_cast<std::size_t>(*len));
        }
        if (t == "index") {
            auto s = parse_primary(), chars = parse_primary();
            if (!s || !chars) return std::unexpected("syntax error in index");
            const auto hit = s->find_first_of(*chars);
            return std::to_string(hit == std::string::npos ? 0 : hit + 1);
        }
        return std::string(t);
    }
};

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    if (argc == 2 && std::string_view(args[1]) == "--help") {
        std::println("Usage: expr EXPRESSION\nEvaluate expression and print result to stdout.");
        return 0;
    }
    if (argc == 2 && std::string_view(args[1]) == "--version") { std::println("expr (coreutils-cpp C++26)"); return 0; }
    if (argc < 2) {
        std::println(stderr, "expr: missing operand");
        return 2;
    }

    std::vector<std::string_view> tokens;
    for (int i = 1; i < argc; ++i) tokens.emplace_back(args[static_cast<std::size_t>(i)]);

    Evaluator eval(tokens);
    auto res = eval.run();
    if (!res) {
        std::println(stderr, "expr: {}", res.error());
        return 2;
    }
    std::println("{}", *res);
    return is_truthy(*res) ? 0 : 1;
}
