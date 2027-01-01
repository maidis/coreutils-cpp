// test — check file types and compare values (POSIX expression evaluator).
// C++26 showcase: recursive-descent parser, std::expected, std::filesystem, std::from_chars.

#include <charconv>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace {

std::expected<std::int64_t, std::string> parse_int(std::string_view s) {
    std::int64_t v = 0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || ptr != s.data() + s.size()) {
        return std::unexpected(std::format("integer expression expected: '{}'", s));
    }
    return v;
}

class Parser {
public:
    explicit Parser(std::span<const std::string_view> tokens) : tok_(tokens) {}

    std::expected<bool, std::string> eval() {
        if (tok_.empty()) return false;
        auto res = parse_or();
        if (!res) return res;
        if (pos_ != tok_.size()) return std::unexpected(std::format("extra argument '{}'", tok_[pos_]));
        return res;
    }

private:
    std::span<const std::string_view> tok_;
    std::size_t pos_ = 0;

    bool at_end() const noexcept { return pos_ >= tok_.size(); }
    std::string_view peek(std::size_t off = 0) const noexcept { return tok_[pos_ + off]; }

    std::expected<bool, std::string> parse_or() {
        auto lhs = parse_and();
        if (!lhs) return lhs;
        while (!at_end() && peek() == "-o") {
            ++pos_;
            auto rhs = parse_and();
            if (!rhs) return rhs;
            *lhs = *lhs || *rhs;
        }
        return lhs;
    }

    std::expected<bool, std::string> parse_and() {
        auto lhs = parse_not();
        if (!lhs) return lhs;
        while (!at_end() && peek() == "-a") {
            ++pos_;
            auto rhs = parse_not();
            if (!rhs) return rhs;
            *lhs = *lhs && *rhs;
        }
        return lhs;
    }

    std::expected<bool, std::string> parse_not() {
        if (!at_end() && peek() == "!") {
            ++pos_;
            auto v = parse_not();
            if (!v) return v;
            return !*v;
        }
        return parse_primary();
    }

    std::expected<bool, std::string> parse_primary() {
        if (at_end()) return std::unexpected("expected expression");

        if (peek() == "(") {
            ++pos_;
            auto inner = parse_or();
            if (!inner) return inner;
            if (at_end() || peek() != ")") return std::unexpected("missing ')'");
            ++pos_;
            return inner;
        }

        // Binary operators: A OP B
        if (pos_ + 2 < tok_.size()) {
            const std::string_view a = peek(0), op = peek(1), b = peek(2);
            if (op == "=" || op == "==")  { pos_ += 3; return a == b; }
            if (op == "!=")               { pos_ += 3; return a != b; }
            if (op == "<")                { pos_ += 3; return a < b; }
            if (op == ">")                { pos_ += 3; return a > b; }
            if (op == "-eq" || op == "-ne" || op == "-lt" || op == "-le" || op == "-gt" || op == "-ge") {
                pos_ += 3;
                auto ia = parse_int(a), ib = parse_int(b);
                if (!ia) return std::unexpected(ia.error());
                if (!ib) return std::unexpected(ib.error());
                if (op == "-eq") return *ia == *ib;
                if (op == "-ne") return *ia != *ib;
                if (op == "-lt") return *ia <  *ib;
                if (op == "-le") return *ia <= *ib;
                if (op == "-gt") return *ia >  *ib;
                return *ia >= *ib;
            }
        }

        // Unary operators: OP ARG
        if (pos_ + 1 < tok_.size()) {
            const std::string_view op = peek(0), arg = peek(1);
            std::error_code ec;
            if (op == "-z") { pos_ += 2; return arg.empty(); }
            if (op == "-n") { pos_ += 2; return !arg.empty(); }
            if (op == "-e") { pos_ += 2; return fs::exists(arg, ec); }
            if (op == "-f") { pos_ += 2; return fs::is_regular_file(arg, ec); }
            if (op == "-d") { pos_ += 2; return fs::is_directory(arg, ec); }
            if (op == "-L" || op == "-h") { pos_ += 2; return fs::is_symlink(fs::symlink_status(arg, ec)); }
            if (op == "-s") { pos_ += 2; return fs::is_regular_file(arg, ec) && fs::file_size(arg, ec) > 0; }
            if (op == "-r") { pos_ += 2; return fs::exists(arg, ec) && (fs::status(arg, ec).permissions() & fs::perms::owner_read) != fs::perms::none; }
            if (op == "-w") { pos_ += 2; return fs::exists(arg, ec) && (fs::status(arg, ec).permissions() & fs::perms::owner_write) != fs::perms::none; }
            if (op == "-x") { pos_ += 2; return fs::exists(arg, ec) && (fs::status(arg, ec).permissions() & fs::perms::owner_exec) != fs::perms::none; }
        }

        // Bare string: true iff non-empty
        return !tok_[pos_++].empty();
    }
};

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    if (argc == 2 && std::string_view(args[1]) == "--help") {
        std::println("Usage: test EXPRESSION\nEvaluate conditional expression (exit 0=true, 1=false, 2=error).");
        return 0;
    }
    if (argc == 2 && std::string_view(args[1]) == "--version") { std::println("test (coreutils-cpp C++26)"); return 0; }

    std::vector<std::string_view> tokens;
    tokens.reserve(static_cast<std::size_t>(argc));
    for (int i = 1; i < argc; ++i) tokens.emplace_back(args[static_cast<std::size_t>(i)]);

    Parser parser(tokens);
    auto result = parser.eval();
    if (!result) {
        std::println(stderr, "test: {}", result.error());
        return 2;
    }
    return *result ? 0 : 1;
}
