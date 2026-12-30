// factor.cpp - Factor numbers into prime factors
//
// Modern C++26 implementation of GNU `factor`.
//
// Key C++26 & design concepts demonstrated:
// - Hybrid two-tier factorization engine:
//   1. Ultra-fast 64-bit path: small prime trial division + deterministic 7-base
//      Miller-Rabin + Brent's Pollard's rho with batched GCD (uses `__int128`
//      when available with a clean portable 64-bit fallback).
//   2. Arbitrary-precision `coreutils::math::BigInt` path: trial division + strong
//      20-base Miller-Rabin + Brent's Pollard's rho, dropping down into the 64-bit
//      engine as soon as any cofactor fits in `std::uint64_t`.
// - Full support for `-h/--exponents` (`p^e` notation), CLI operands, and
//   whitespace-separated stdin streaming.

#include "coreutils/args.hpp"
#include "coreutils/bigint.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <format>
#include <limits>
#include <numeric>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "factor";

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION] [NUMBER]...", prog);
    std::println("Print the prime factors of each specified integer NUMBER.  If none");
    std::println("are specified on the command line, read them from standard input.");
    std::println("");
    std::println("  -h, --exponents   print repeated factors in form p^e unless e is 1");
    std::println("      --help        display this help and exit");
    std::println("      --version     output version information and exit");
}

// ============================================================================
// Small primes table for fast trial division (all primes <= 1000)
// ============================================================================
consteval auto generate_small_primes() {
    constexpr std::size_t kLimit = 1000;
    std::array<bool, kLimit + 1> is_comp{};
    std::array<std::uint16_t, 168> primes{};
    std::size_t count = 0;
    for (std::size_t i = 2; i <= kLimit; ++i) {
        if (!is_comp[i]) {
            primes[count++] = static_cast<std::uint16_t>(i);
            for (std::size_t j = i * i; j <= kLimit; j += i) {
                is_comp[j] = true;
            }
        }
    }
    return primes;
}

inline constexpr auto kSmallPrimes = generate_small_primes();

// ============================================================================
// Fast 64-bit modular arithmetic, deterministic Miller-Rabin, and Brent's rho
// ============================================================================

[[nodiscard]] std::uint64_t mul_mod_u64(std::uint64_t a, std::uint64_t b, std::uint64_t mod) noexcept {
#if defined(__SIZEOF_INT128__)
    __extension__ using u128 = unsigned __int128;
    return static_cast<std::uint64_t>((static_cast<u128>(a) * b) % mod);
#else
    std::uint64_t res = 0;
    a %= mod;
    while (b > 0) {
        if (b & 1ULL) {
            res = (res >= mod - a) ? (res - (mod - a)) : (res + a);
        }
        b >>= 1;
        if (b > 0) {
            a = (a >= mod - a) ? (a - (mod - a)) : (a + a);
        }
    }
    return res;
#endif
}

[[nodiscard]] std::uint64_t pow_mod_u64(std::uint64_t base, std::uint64_t exp, std::uint64_t mod) noexcept {
    std::uint64_t res = 1;
    base %= mod;
    while (exp > 0) {
        if (exp & 1ULL) res = mul_mod_u64(res, base, mod);
        base = mul_mod_u64(base, base, mod);
        exp >>= 1;
    }
    return res;
}

[[nodiscard]] bool is_prime_u64(std::uint64_t n) noexcept {
    if (n < 2) return false;
    for (std::uint64_t p : {2ULL, 3ULL, 5ULL, 7ULL, 11ULL, 13ULL, 17ULL, 19ULL, 23ULL, 29ULL, 31ULL, 37ULL}) {
        if (n == p) return true;
        if (n % p == 0) return false;
    }

    std::uint64_t d = n - 1;
    unsigned s = 0;
    while ((d & 1ULL) == 0) {
        d >>= 1;
        ++s;
    }

    // Deterministic bases valid for all 64-bit unsigned integers
    static constexpr std::array<std::uint64_t, 7> kBases = {
        2ULL, 325ULL, 9375ULL, 28178ULL, 450775ULL, 9780504ULL, 1795265022ULL
    };

    for (std::uint64_t a : kBases) {
        if (a % n == 0) continue;
        std::uint64_t x = pow_mod_u64(a, d, n);
        if (x == 1 || x == n - 1) continue;
        bool composite = true;
        for (unsigned r = 1; r < s; ++r) {
            x = mul_mod_u64(x, x, n);
            if (x == n - 1) {
                composite = false;
                break;
            }
        }
        if (composite) return false;
    }
    return true;
}

[[nodiscard]] std::uint64_t pollard_brent_u64(std::uint64_t n) noexcept {
    if ((n & 1ULL) == 0) return 2;
    if (n % 3 == 0) return 3;

    auto f = [n](std::uint64_t x, std::uint64_t c) noexcept -> std::uint64_t {
        std::uint64_t r = mul_mod_u64(x, x, n) + c;
        return r >= n ? r - n : r;
    };

    for (std::uint64_t c = 1; ; ++c) {
        std::uint64_t y = (c * 0x9E3779B97F4A7C15ULL) % (n - 1) + 1;
        std::uint64_t g = 1, q = 1, r = 1;
        std::uint64_t x = y, ys = y;
        constexpr std::uint64_t kBatch = 128;

        while (g == 1) {
            x = y;
            for (std::uint64_t i = 0; i < r; ++i) y = f(y, c);
            std::uint64_t k = 0;
            while (k < r && g == 1) {
                ys = y;
                const std::uint64_t lim = std::min(kBatch, r - k);
                for (std::uint64_t i = 0; i < lim; ++i) {
                    y = f(y, c);
                    const std::uint64_t diff = (x > y) ? (x - y) : (y - x);
                    q = mul_mod_u64(q, diff, n);
                }
                g = std::gcd(q, n);
                k += kBatch;
            }
            r <<= 1;
        }
        if (g == n) {
            do {
                ys = f(ys, c);
                const std::uint64_t diff = (x > ys) ? (x - ys) : (ys - x);
                g = std::gcd(diff, n);
            } while (g == 1);
        }
        if (g != n && g > 1) return g;
    }
}

void factor_u64_recursive(std::uint64_t n, std::vector<std::uint64_t>& out) {
    if (n <= 1) return;
    if (is_prime_u64(n)) {
        out.push_back(n);
        return;
    }
    const std::uint64_t d = pollard_brent_u64(n);
    factor_u64_recursive(d, out);
    factor_u64_recursive(n / d, out);
}

void factor_u64(std::uint64_t n, std::vector<coreutils::math::BigInt>& out) {
    for (std::uint16_t p : kSmallPrimes) {
        if (static_cast<std::uint64_t>(p) * p > n) break;
        while (n % p == 0) {
            out.emplace_back(static_cast<std::uint64_t>(p));
            n /= p;
        }
    }
    if (n > 1) {
        std::vector<std::uint64_t> large;
        factor_u64_recursive(n, large);
        for (std::uint64_t f : large) {
            out.emplace_back(f);
        }
    }
}

// ============================================================================
// Portable BigInt helpers (works with both Boost.Multiprecision and fallback)
// ============================================================================

using BigInt = coreutils::math::BigInt;

[[nodiscard]] bool bi_is_zero(const BigInt& v) {
    return v == BigInt(std::uint64_t{0});
}

[[nodiscard]] bool bi_is_even(const BigInt& v) {
#if defined(COREUTILS_HAS_BOOST_MULTIPRECISION)
    return !boost::multiprecision::bit_test(v, 0);
#else
    return v.is_even();
#endif
}

void bi_shr1(BigInt& v) {
#if defined(COREUTILS_HAS_BOOST_MULTIPRECISION)
    v >>= 1;
#else
    v /= BigInt(std::uint64_t{2});
#endif
}

[[nodiscard]] bool bi_fits_u64(const BigInt& v) {
#if defined(COREUTILS_HAS_BOOST_MULTIPRECISION)
    static const BigInt kMaxU64(std::numeric_limits<std::uint64_t>::max());
    return v >= 0 && v <= kMaxU64;
#else
    return v.fits_u64();
#endif
}

[[nodiscard]] std::uint64_t bi_to_u64(const BigInt& v) {
#if defined(COREUTILS_HAS_BOOST_MULTIPRECISION)
    return static_cast<std::uint64_t>(v);
#else
    return v.to_u64();
#endif
}

[[nodiscard]] BigInt bi_gcd(BigInt a, BigInt b) {
    while (!bi_is_zero(b)) {
        BigInt r = a % b;
        a = std::move(b);
        b = std::move(r);
    }
    return a;
}

[[nodiscard]] BigInt bi_pow_mod(BigInt base, BigInt exp, const BigInt& mod) {
    BigInt res(std::uint64_t{1});
    base %= mod;
    while (!bi_is_zero(exp)) {
        if (!bi_is_even(exp)) {
            res = (res * base) % mod;
        }
        base = (base * base) % mod;
        bi_shr1(exp);
    }
    return res;
}

[[nodiscard]] bool is_prime_bigint(const BigInt& n) {
    if (bi_fits_u64(n)) return is_prime_u64(bi_to_u64(n));
    const BigInt one(std::uint64_t{1});
    const BigInt n_minus_1 = n - one;
    BigInt d = n_minus_1;
    unsigned s = 0;
    while (bi_is_even(d)) {
        bi_shr1(d);
        ++s;
    }

    static constexpr std::array<std::uint64_t, 20> kBases = {
        2, 3, 5, 7, 11, 13, 17, 19, 23, 29,
        31, 37, 41, 43, 47, 53, 59, 61, 67, 71
    };

    for (std::uint64_t base : kBases) {
        BigInt a(base);
        if (bi_is_zero(a % n)) continue;
        BigInt x = bi_pow_mod(a, d, n);
        if (x == one || x == n_minus_1) continue;
        bool composite = true;
        for (unsigned r = 1; r < s; ++r) {
            x = (x * x) % n;
            if (x == n_minus_1) {
                composite = false;
                break;
            }
        }
        if (composite) return false;
    }
    return true;
}

[[nodiscard]] BigInt pollard_brent_bigint(const BigInt& n) {
    const BigInt one(std::uint64_t{1});
    auto f = [&n](const BigInt& x, std::uint64_t c) -> BigInt {
        return (x * x + BigInt(c)) % n;
    };

    for (std::uint64_t c = 1; ; ++c) {
        BigInt y = BigInt(c * 2 + 1) % n;
        BigInt g = one;
        BigInt q = one;
        BigInt x = y;
        BigInt ys = y;
        std::uint64_t r = 1;
        constexpr std::uint64_t kBatch = 64;

        while (g == one) {
            x = y;
            for (std::uint64_t i = 0; i < r; ++i) y = f(y, c);
            std::uint64_t k = 0;
            while (k < r && g == one) {
                ys = y;
                const std::uint64_t lim = std::min(kBatch, r - k);
                for (std::uint64_t i = 0; i < lim; ++i) {
                    y = f(y, c);
                    BigInt diff = (x > y) ? (x - y) : (y - x);
                    q = (q * diff) % n;
                }
                g = bi_gcd(q, n);
                k += kBatch;
            }
            r <<= 1;
        }
        if (g == n) {
            do {
                ys = f(ys, c);
                BigInt diff = (x > ys) ? (x - ys) : (ys - x);
                g = bi_gcd(diff, n);
            } while (g == one);
        }
        if (g != n && g > one) return g;
    }
}

void factor_bigint_recursive(const BigInt& n, std::vector<BigInt>& out) {
    const BigInt one(std::uint64_t{1});
    if (n <= one) return;
    if (bi_fits_u64(n)) {
        factor_u64(bi_to_u64(n), out);
        return;
    }
    if (is_prime_bigint(n)) {
        out.push_back(n);
        return;
    }
    const BigInt d = pollard_brent_bigint(n);
    factor_bigint_recursive(d, out);
    factor_bigint_recursive(n / d, out);
}

void factor_number(BigInt n, std::vector<BigInt>& out) {
    const BigInt one(std::uint64_t{1});
    if (n <= one) return;
    if (bi_fits_u64(n)) {
        factor_u64(bi_to_u64(n), out);
        return;
    }
    for (std::uint16_t p : kSmallPrimes) {
        const BigInt bp(static_cast<std::uint64_t>(p));
        while (bi_is_zero(n % bp)) {
            out.push_back(bp);
            n /= bp;
        }
        if (bi_fits_u64(n)) {
            factor_u64(bi_to_u64(n), out);
            return;
        }
    }
    factor_bigint_recursive(n, out);
}

[[nodiscard]] bool process_token(std::string_view prog, std::string_view raw, bool exponents) {
    // Trim leading/trailing ASCII whitespace
    std::size_t beg = 0;
    while (beg < raw.size() && std::isspace(static_cast<unsigned char>(raw[beg]))) ++beg;
    std::size_t end = raw.size();
    while (end > beg && std::isspace(static_cast<unsigned char>(raw[end - 1]))) --end;
    std::string_view tok = raw.substr(beg, end - beg);

    if (tok.empty()) {
        coreutils::error_msg(prog, "'{}' is not a valid positive integer", raw);
        return false;
    }
    std::string_view digits = tok;
    if (digits[0] == '+') digits.remove_prefix(1);
    if (digits.empty() || !std::ranges::all_of(digits, [](char c) { return c >= '0' && c <= '9'; })) {
        coreutils::error_msg(prog, "'{}' is not a valid positive integer", raw);
        return false;
    }

    // Strip leading zeros so Boost cpp_int never interprets decimal input as octal
    while (digits.size() > 1 && digits.front() == '0') {
        digits.remove_prefix(1);
    }

    auto val = coreutils::math::parse_bigint(digits);
    if (!val) {
        coreutils::error_msg(prog, "'{}' is not a valid positive integer", raw);
        return false;
    }

    std::vector<BigInt> factors;
    factor_number(*val, factors);
    std::sort(factors.begin(), factors.end());

    std::string line = coreutils::math::to_string(*val);
    line.push_back(':');

    if (exponents) {
        for (std::size_t i = 0; i < factors.size(); ) {
            std::size_t j = i + 1;
            while (j < factors.size() && factors[j] == factors[i]) ++j;
            line.push_back(' ');
            line += coreutils::math::to_string(factors[i]);
            if (j - i > 1) {
                line.push_back('^');
                line += std::to_string(j - i);
            }
            i = j;
        }
    } else {
        for (const auto& f : factors) {
            line.push_back(' ');
            line += coreutils::math::to_string(f);
        }
    }
    line.push_back('\n');

    if (auto w = coreutils::io::write_all(stdout, line); !w) {
        coreutils::error_msg(prog, "write error: {}", w.error());
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    enum OptId {
        kHelp = 1000,
        kVersion,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 3> kSpecs = {{
        {'h', "exponents", coreutils::args::ArgRequirement::None, 'h'},
        {'\0', "help",     coreutils::args::ArgRequirement::None, kHelp},
        {'\0', "version",  coreutils::args::ArgRequirement::None, kVersion},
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

    const bool exponents = parsed->has('h');
    bool all_ok = true;

    if (!parsed->operands.empty()) {
        for (const auto& op : parsed->operands) {
            if (!process_token(prog, op, exponents)) {
                all_ok = false;
            }
        }
    } else {
        std::string token;
        char buf[coreutils::io::kBufferSize];
        while (true) {
            const std::size_t n = std::fread(buf, 1, sizeof(buf), stdin);
            for (std::size_t i = 0; i < n; ++i) {
                const unsigned char ch = static_cast<unsigned char>(buf[i]);
                if (std::isspace(ch)) {
                    if (!token.empty()) {
                        if (!process_token(prog, token, exponents)) all_ok = false;
                        token.clear();
                    }
                } else {
                    token.push_back(static_cast<char>(ch));
                }
            }
            if (n < sizeof(buf)) {
                if (std::ferror(stdin)) {
                    coreutils::error_msg(prog, "read error");
                    return coreutils::exit_code::kFailure;
                }
                break;
            }
        }
        if (!token.empty()) {
            if (!process_token(prog, token, exponents)) all_ok = false;
        }
    }

    std::fflush(stdout);
    return all_ok ? coreutils::exit_code::kSuccess : coreutils::exit_code::kFailure;
}
