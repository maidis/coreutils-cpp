// test (and '[') — check file types and compare values (POSIX / GNU Coreutils drop-in).
#include "coreutils/args.hpp"
#include "coreutils/bigint.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <expected>
#include <filesystem>
#include <format>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#  include <unistd.h>
#else
#  include <io.h>
#endif

namespace {

bool check_access(const std::filesystem::path& p, int mode) noexcept {
#if defined(_WIN32)
    return _waccess(p.wstring().c_str(), mode) == 0;
#else
    return ::access(p.c_str(), mode) == 0;
#endif
}

bool is_unary_op(std::string_view op) noexcept {
    if (op.size() != 2 || op[0] != '-') return false;
    constexpr std::string_view kOps = "bcdefghkLnpOrsStuwxzNG";
    return kOps.find(op[1]) != std::string_view::npos;
}

bool is_binary_op(std::string_view op) noexcept {
    return op == "=" || op == "==" || op == "!=" || op == "<" || op == ">" ||
           op == "-eq" || op == "-ne" || op == "-gt" || op == "-ge" || op == "-lt" || op == "-le" ||
           op == "-ef" || op == "-nt" || op == "-ot";
}

std::expected<bool, std::string> eval_unary(std::string_view op, std::string_view arg) {
    const char c = op[1];
    if (c == 'z') return arg.empty();
    if (c == 'n') return !arg.empty();
    if (c == 't') {
        auto fd = coreutils::parse::parse_int64(arg);
        if (!fd) return std::unexpected(std::format("invalid integer '{}'", arg));
        return coreutils::platform::is_tty(static_cast<int>(*fd));
    }

    const std::filesystem::path p(arg);
    if (c == 'L' || c == 'h') {
        auto st = coreutils::platform::stat_file(p, false);
        return st && st->is_lnk();
    }
    auto st = coreutils::platform::stat_file(p, true);
    if (!st) return false;
    switch (c) {
        case 'e': return true;
        case 'f': return st->is_reg();
        case 'd': return st->is_dir();
        case 'b': return st->is_blk();
        case 'c': return st->is_chr();
        case 'p': return st->is_fifo();
        case 'S': return st->is_sock();
        case 's': return st->size > 0;
        case 'u': return (st->mode & coreutils::platform::kModeSetUid) != 0;
        case 'g': return (st->mode & coreutils::platform::kModeSetGid) != 0;
        case 'k': return (st->mode & coreutils::platform::kModeSticky) != 0;
        case 'O': return st->uid == coreutils::platform::current_euid();
        case 'G': return st->gid == coreutils::platform::current_egid();
        case 'N': return st->mtime_sec > st->atime_sec || (st->mtime_sec == st->atime_sec && st->mtime_nsec > st->atime_nsec);
        case 'r':
#if defined(_WIN32)
            return check_access(p, 4);
#else
            return check_access(p, R_OK);
#endif
        case 'w':
#if defined(_WIN32)
            return check_access(p, 2);
#else
            return check_access(p, W_OK);
#endif
        case 'x':
#if defined(_WIN32)
            return st->is_dir() || (st->mode & 0111U) != 0;
#else
            return check_access(p, X_OK);
#endif
        default: return false;
    }
}

std::expected<bool, std::string> eval_binary(std::string_view lhs, std::string_view op, std::string_view rhs) {
    if (op == "=" || op == "==") return lhs == rhs;
    if (op == "!=") return lhs != rhs;
    if (op == "<") return lhs < rhs;
    if (op == ">") return lhs > rhs;

    if (op == "-ef" || op == "-nt" || op == "-ot") {
        auto s1 = coreutils::platform::stat_file(std::filesystem::path(lhs), true);
        auto s2 = coreutils::platform::stat_file(std::filesystem::path(rhs), true);
        if (op == "-ef") return s1 && s2 && s1->dev == s2->dev && s1->ino == s2->ino;
        if (op == "-nt") {
            if (!s1) return false;
            if (!s2) return true;
            return s1->mtime_sec > s2->mtime_sec || (s1->mtime_sec == s2->mtime_sec && s1->mtime_nsec > s2->mtime_nsec);
        }
        if (!s2) return false;
        if (!s1) return true;
        return s1->mtime_sec < s2->mtime_sec || (s1->mtime_sec == s2->mtime_sec && s1->mtime_nsec < s2->mtime_nsec);
    }

    // Integer comparison (BigInt for arbitrary precision)
    auto a = coreutils::math::parse_bigint(lhs);
    if (!a) return std::unexpected(std::format("integer expression expected: '{}'", lhs));
    auto b = coreutils::math::parse_bigint(rhs);
    if (!b) return std::unexpected(std::format("integer expression expected: '{}'", rhs));

    if (op == "-eq") return *a == *b;
    if (op == "-ne") return *a != *b;
    if (op == "-lt") return *a < *b;
    if (op == "-le") return *a <= *b;
    if (op == "-gt") return *a > *b;
    if (op == "-ge") return *a >= *b;
    return std::unexpected(std::format("unknown binary operator '{}'", op));
}

class TestParser {
public:
    explicit TestParser(std::span<const std::string_view> toks) noexcept : toks_(toks) {}

    std::expected<bool, std::string> parse_full() {
        if (toks_.empty()) return false;
        // POSIX special rules for 1, 2, 3, 4 arguments
        if (toks_.size() == 1) return !toks_[0].empty();
        if (toks_.size() == 2) {
            if (toks_[0] == "!") return toks_[1].empty();
            if (is_unary_op(toks_[0])) return eval_unary(toks_[0], toks_[1]);
            return std::unexpected(std::format("unary operator expected: '{}'", toks_[0]));
        }
        if (toks_.size() == 3 && is_binary_op(toks_[1])) {
            return eval_binary(toks_[0], toks_[1], toks_[2]);
        }
        auto res = parse_or();
        if (!res) return std::unexpected(res.error());
        if (pos_ < toks_.size()) {
            return std::unexpected(std::format("extra argument '{}'", toks_[pos_]));
        }
        return *res;
    }

private:
    std::span<const std::string_view> toks_;
    std::size_t pos_ = 0;

    std::expected<bool, std::string> parse_or() {
        auto lhs = parse_and();
        if (!lhs) return std::unexpected(lhs.error());
        while (pos_ < toks_.size() && toks_[pos_] == "-o") {
            ++pos_;
            auto rhs = parse_and();
            if (!rhs) return std::unexpected(rhs.error());
            *lhs = *lhs || *rhs;
        }
        return lhs;
    }

    std::expected<bool, std::string> parse_and() {
        auto lhs = parse_not();
        if (!lhs) return std::unexpected(lhs.error());
        while (pos_ < toks_.size() && toks_[pos_] == "-a") {
            ++pos_;
            auto rhs = parse_not();
            if (!rhs) return std::unexpected(rhs.error());
            *lhs = *lhs && *rhs;
        }
        return lhs;
    }

    std::expected<bool, std::string> parse_not() {
        if (pos_ < toks_.size() && toks_[pos_] == "!") {
            ++pos_;
            auto v = parse_not();
            if (!v) return std::unexpected(v.error());
            return !*v;
        }
        return parse_primary();
    }

    std::expected<bool, std::string> parse_primary() {
        if (pos_ >= toks_.size()) return std::unexpected("argument expected");
        if (toks_[pos_] == "(") {
            ++pos_;
            auto v = parse_or();
            if (!v) return std::unexpected(v.error());
            if (pos_ >= toks_.size() || toks_[pos_] != ")") {
                return std::unexpected("')' expected");
            }
            ++pos_;
            return v;
        }
        if (pos_ + 2 < toks_.size() && is_binary_op(toks_[pos_ + 1])) {
            const auto lhs = toks_[pos_], op = toks_[pos_ + 1], rhs = toks_[pos_ + 2];
            pos_ += 3;
            return eval_binary(lhs, op, rhs);
        }
        if (pos_ + 1 < toks_.size() && is_unary_op(toks_[pos_])) {
            const auto op = toks_[pos_], arg = toks_[pos_ + 1];
            pos_ += 2;
            return eval_unary(op, arg);
        }
        const bool non_empty = !toks_[pos_].empty();
        ++pos_;
        return non_empty;
    }
};

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "test");
    const bool bracket_mode = (prog == "[" || prog == "[.exe");

    if (argc == 2) {
        const std::string_view a1(argv[1]);
        if (a1 == "--help") {
            std::println("Usage: test EXPRESSION");
            std::println("  or:  [ EXPRESSION ]");
            std::println("Exit with the status determined by EXPRESSION (0=true, 1=false, 2=error).\n");
            std::println("Supports POSIX/GNU file tests (-e/-f/-d/-r/-w/-x/-s/-L/-h/-b/-c/-p/-S/-u/-g/-k/-O/-G/-N/-t),");
            std::println("file comparisons (-nt/-ot/-ef), string tests (-z/-n/=/!=/</>), integer tests");
            std::println("(-eq/-ne/-gt/-ge/-lt/-le), and boolean logic (!, -a, -o, parentheses).");
            return coreutils::exit_code::kSuccess;
        }
        if (a1 == "--version") {
            coreutils::print_version(bracket_mode ? "[" : "test");
            return coreutils::exit_code::kSuccess;
        }
    }

    int end_idx = argc;
    if (bracket_mode) {
        if (argc < 2 || std::string_view(argv[argc - 1]) != "]") {
            coreutils::error_msg(prog, "missing ']'");
            return coreutils::exit_code::kMisuse;
        }
        --end_idx;
    }

    std::vector<std::string_view> toks;
    for (int i = 1; i < end_idx; ++i) toks.emplace_back(argv[i]);

    TestParser parser(toks);
    auto res = parser.parse_full();
    if (!res) {
        coreutils::error_msg(prog, "{}", res.error());
        return coreutils::exit_code::kMisuse;
    }
    return *res ? coreutils::exit_code::kSuccess : coreutils::exit_code::kFailure;
}
