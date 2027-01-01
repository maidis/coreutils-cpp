// factor — print prime factors of 64-bit unsigned integers.
// C++26 showcase: constexpr deterministic Miller-Rabin + static_assert M61 proof,
//                 Pollard's rho, portable 64-bit modular arithmetic (zero __int128 / zero #ifdef).

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <iostream>
#include <numeric>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

// Portable overflow-free (a * b) % mod for 64-bit unsigned integers.
constexpr std::uint64_t mul_mod(std::uint64_t a, std::uint64_t b, std::uint64_t mod) noexcept {
    std::uint64_t res = 0;
    a %= mod;
    while (b > 0) {
        if (b & 1ULL) {
            res = (res >= mod - a) ? (res - (mod - a)) : (res + a);
        }
        a = (a >= mod - a) ? (a - (mod - a)) : (a + a);
        b >>= 1;
    }
    return res;
}

constexpr std::uint64_t pow_mod(std::uint64_t base, std::uint64_t exp, std::uint64_t mod) noexcept {
    std::uint64_t res = 1;
    base %= mod;
    while (exp > 0) {
        if (exp & 1ULL) res = mul_mod(res, base, mod);
        base = mul_mod(base, base, mod);
        exp >>= 1;
    }
    return res;
}

// Deterministic Miller-Rabin for all 64-bit unsigned integers.
constexpr bool is_prime(std::uint64_t n) noexcept {
    if (n < 2) return false;
    constexpr std::array<std::uint64_t, 12> kBases{2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37};
    for (std::uint64_t p : kBases) {
        if (n == p) return true;
        if (n % p == 0) return false;
    }

    std::uint64_t d = n - 1;
    int s = 0;
    while ((d & 1ULL) == 0) { d >>= 1; ++s; }

    for (std::uint64_t a : kBases) {
        if (a % n == 0) continue;
        std::uint64_t x = pow_mod(a, d, n);
        if (x == 1 || x == n - 1) continue;
        bool composite = true;
        for (int r = 1; r < s; ++r) {
            x = mul_mod(x, x, n);
            if (x == n - 1) { composite = false; break; }
        }
        if (composite) return false;
    }
    return true;
}

// Compile-time primality self-verification (including Carmichael 561 and Mersenne prime M61 = 2^61 - 1).
static_assert(!is_prime(0) && !is_prime(1) && is_prime(2) && is_prime(999999937ULL));
static_assert(!is_prime(561ULL));
static_assert(is_prime(2305843009213693951ULL));

// Pollard's rho factorization step.
std::uint64_t pollard_rho(std::uint64_t n) noexcept {
    if ((n & 1ULL) == 0) return 2;
    for (std::uint64_t c = 1;; ++c) {
        auto f = [&](std::uint64_t x) noexcept { return (mul_mod(x, x, n) + c) % n; };
        std::uint64_t x = 2, y = 2, d = 1;
        while (d == 1) {
            x = f(x);
            y = f(f(y));
            const std::uint64_t diff = (x > y) ? (x - y) : (y - x);
            d = std::gcd(diff, n);
        }
        if (d != n) return d;
    }
}

void factorize(std::uint64_t n, std::vector<std::uint64_t>& out) {
    if (n <= 1) return;
    if (is_prime(n)) {
        out.push_back(n);
        return;
    }
    const std::uint64_t d = pollard_rho(n);
    factorize(d, out);
    factorize(n / d, out);
}

bool print_factors(std::string_view token, bool exponents) {
    std::uint64_t n = 0;
    auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), n);
    if (ec != std::errc{} || ptr != token.data() + token.size()) {
        std::println(stderr, "factor: '{}' is not a valid positive integer", token);
        return false;
    }

    std::vector<std::uint64_t> factors;
    factorize(n, factors);
    std::ranges::sort(factors);

    std::print("{}:", n);
    if (exponents) {
        for (std::size_t i = 0; i < factors.size();) {
            std::size_t j = i;
            while (j < factors.size() && factors[j] == factors[i]) ++j;
            const std::size_t exp = j - i;
            if (exp > 1) std::print(" {}^{}", factors[i], exp);
            else std::print(" {}", factors[i]);
            i = j;
        }
    } else {
        for (std::uint64_t f : factors) std::print(" {}", f);
    }
    std::println("");
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool exponents = false;
    std::vector<std::string_view> nums;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: factor [-h|--exponents] [NUMBER]...\nPrint the prime factors of each integer.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("factor (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-h" || arg == "--exponents")) { exponents = true; continue; }
        nums.push_back(arg);
    }

    int status = 0;
    if (nums.empty()) {
        std::string tok;
        while (std::cin >> tok) {
            if (!print_factors(tok, exponents)) status = 1;
        }
    } else {
        for (std::string_view tok : nums) {
            if (!print_factors(tok, exponents)) status = 1;
        }
    }
    return status;
}
