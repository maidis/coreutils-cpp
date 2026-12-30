#pragma once

#include <algorithm>
#include <concepts>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

#if defined(COREUTILS_HAS_BOOST_MULTIPRECISION)
#include <boost/multiprecision/cpp_int.hpp>
#endif

namespace coreutils::math {

#if defined(COREUTILS_HAS_BOOST_MULTIPRECISION)

/// Arbitrary-precision integer backed by Boost.Multiprecision when available.
using BigInt = boost::multiprecision::cpp_int;

[[nodiscard]] inline std::expected<BigInt, std::string> parse_bigint(std::string_view s) {
    if (s.empty()) return std::unexpected("empty integer");
    std::size_t start = 0;
    if (s[0] == '+' || s[0] == '-') start = 1;
    if (start == s.size()) return std::unexpected("invalid integer");
    for (std::size_t i = start; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') return std::unexpected("invalid integer");
    }
    try {
        std::string tmp(s.substr(s[0] == '+' ? 1 : 0));
        return BigInt(tmp);
    } catch (...) {
        return std::unexpected("invalid integer");
    }
}

[[nodiscard]] inline std::string to_string(const BigInt& v) {
    return v.str();
}

#else

/// Educational pure-C++26 arbitrary-precision signed integer fallback (base 10^9 limbs).
/// Used automatically when Boost.Multiprecision is not installed.
class BigInt {
public:
    static constexpr std::uint32_t kBase = 1'000'000'000U;

    BigInt() = default;
    template <std::signed_integral T>
    BigInt(T v) {
        std::int64_t sv = static_cast<std::int64_t>(v);
        if (sv < 0) {
            neg_ = true;
            std::uint64_t uv = static_cast<std::uint64_t>(-(sv + 1)) + 1ULL;
            from_u64(uv);
        } else {
            from_u64(static_cast<std::uint64_t>(sv));
        }
    }
    template <std::unsigned_integral T>
    BigInt(T v) { from_u64(static_cast<std::uint64_t>(v)); }

    [[nodiscard]] bool is_zero() const noexcept { return limbs_.empty(); }
    [[nodiscard]] bool is_negative() const noexcept { return neg_ && !limbs_.empty(); }
    [[nodiscard]] bool is_even() const noexcept { return limbs_.empty() || (limbs_[0] % 2 == 0); }

    [[nodiscard]] std::uint64_t to_u64() const noexcept {
        std::uint64_t res = 0;
        for (std::size_t i = limbs_.size(); i-- > 0;) {
            res = res * kBase + limbs_[i];
        }
        return res;
    }

    [[nodiscard]] bool fits_u64() const noexcept {
        if (neg_) return false;
        if (limbs_.size() > 3) return false;
        std::uint64_t val = 0;
        for (std::size_t i = limbs_.size(); i-- > 0;) {
            if (val > (UINT64_MAX - limbs_[i]) / kBase) return false;
            val = val * kBase + limbs_[i];
        }
        return true;
    }

    [[nodiscard]] std::string str() const {
        if (limbs_.empty()) return "0";
        std::string out;
        if (neg_) out.push_back('-');
        out += std::to_string(limbs_.back());
        for (std::size_t i = limbs_.size() - 1; i-- > 0;) {
            std::string part = std::to_string(limbs_[i]);
            out.append(9 - part.size(), '0');
            out += part;
        }
        return out;
    }

    friend bool operator==(const BigInt& a, const BigInt& b) = default;

    friend int cmp_abs(const BigInt& a, const BigInt& b) noexcept {
        if (a.limbs_.size() != b.limbs_.size()) return a.limbs_.size() < b.limbs_.size() ? -1 : 1;
        for (std::size_t i = a.limbs_.size(); i-- > 0;) {
            if (a.limbs_[i] != b.limbs_[i]) return a.limbs_[i] < b.limbs_[i] ? -1 : 1;
        }
        return 0;
    }

    friend auto operator<=>(const BigInt& a, const BigInt& b) noexcept {
        if (a.neg_ != b.neg_) return a.neg_ ? std::strong_ordering::less : std::strong_ordering::greater;
        int c = cmp_abs(a, b);
        if (a.neg_) c = -c;
        return c <=> 0;
    }

    BigInt operator-() const {
        BigInt r = *this;
        if (!r.limbs_.empty()) r.neg_ = !r.neg_;
        return r;
    }

    friend BigInt operator+(const BigInt& a, const BigInt& b) {
        if (a.neg_ == b.neg_) {
            BigInt r = add_abs(a, b);
            r.neg_ = a.neg_;
            r.trim();
            return r;
        }
        int c = cmp_abs(a, b);
        if (c == 0) return BigInt(0);
        if (c > 0) {
            BigInt r = sub_abs(a, b);
            r.neg_ = a.neg_;
            r.trim();
            return r;
        }
        BigInt r = sub_abs(b, a);
        r.neg_ = b.neg_;
        r.trim();
        return r;
    }

    friend BigInt operator-(const BigInt& a, const BigInt& b) { return a + (-b); }

    friend BigInt operator*(const BigInt& a, const BigInt& b) {
        if (a.is_zero() || b.is_zero()) return BigInt(0);
        BigInt r;
        r.limbs_.assign(a.limbs_.size() + b.limbs_.size(), 0);
        for (std::size_t i = 0; i < a.limbs_.size(); ++i) {
            std::uint64_t carry = 0;
            for (std::size_t j = 0; j < b.limbs_.size() || carry; ++j) {
                std::uint64_t cur = r.limbs_[i + j] + carry;
                if (j < b.limbs_.size()) {
                    cur += static_cast<std::uint64_t>(a.limbs_[i]) * b.limbs_[j];
                }
                r.limbs_[i + j] = static_cast<std::uint32_t>(cur % kBase);
                carry = cur / kBase;
            }
        }
        r.neg_ = a.neg_ != b.neg_;
        r.trim();
        return r;
    }

    static std::pair<BigInt, BigInt> divmod(const BigInt& a, const BigInt& b) {
        BigInt q, r;
        BigInt abs_b = b;
        abs_b.neg_ = false;
        q.limbs_.assign(a.limbs_.size(), 0);
        for (std::size_t i = a.limbs_.size(); i-- > 0;) {
            r = r * BigInt(static_cast<std::uint64_t>(kBase)) + BigInt(static_cast<std::uint64_t>(a.limbs_[i]));
            std::uint32_t lo = 0, hi = kBase - 1, best = 0;
            while (lo <= hi) {
                std::uint32_t mid = lo + (hi - lo) / 2;
                BigInt prod = abs_b * BigInt(static_cast<std::uint64_t>(mid));
                if (cmp_abs(prod, r) <= 0) {
                    best = mid;
                    lo = mid + 1;
                } else {
                    if (mid == 0) break;
                    hi = mid - 1;
                }
            }
            q.limbs_[i] = best;
            r = r - abs_b * BigInt(static_cast<std::uint64_t>(best));
        }
        q.neg_ = a.neg_ != b.neg_;
        q.trim();
        r.neg_ = a.neg_;
        r.trim();
        return {q, r};
    }

    friend BigInt operator/(const BigInt& a, const BigInt& b) { return divmod(a, b).first; }
    friend BigInt operator%(const BigInt& a, const BigInt& b) { return divmod(a, b).second; }
    BigInt& operator+=(const BigInt& o) { *this = *this + o; return *this; }
    BigInt& operator-=(const BigInt& o) { *this = *this - o; return *this; }
    BigInt& operator*=(const BigInt& o) { *this = *this * o; return *this; }
    BigInt& operator/=(const BigInt& o) { *this = *this / o; return *this; }
    BigInt& operator%=(const BigInt& o) { *this = *this % o; return *this; }

private:
    std::vector<std::uint32_t> limbs_;
    bool neg_ = false;

    void trim() noexcept {
        while (!limbs_.empty() && limbs_.back() == 0) limbs_.pop_back();
        if (limbs_.empty()) neg_ = false;
    }

    void from_u64(std::uint64_t v) {
        limbs_.clear();
        while (v > 0) {
            limbs_.push_back(static_cast<std::uint32_t>(v % kBase));
            v /= kBase;
        }
    }

    static BigInt add_abs(const BigInt& a, const BigInt& b) {
        BigInt r;
        const std::size_t n = std::max(a.limbs_.size(), b.limbs_.size());
        r.limbs_.resize(n);
        std::uint64_t carry = 0;
        for (std::size_t i = 0; i < n; ++i) {
            std::uint64_t s = carry;
            if (i < a.limbs_.size()) s += a.limbs_[i];
            if (i < b.limbs_.size()) s += b.limbs_[i];
            r.limbs_[i] = static_cast<std::uint32_t>(s % kBase);
            carry = s / kBase;
        }
        if (carry) r.limbs_.push_back(static_cast<std::uint32_t>(carry));
        return r;
    }

    static BigInt sub_abs(const BigInt& a, const BigInt& b) {
        BigInt r;
        r.limbs_.resize(a.limbs_.size());
        std::int64_t borrow = 0;
        for (std::size_t i = 0; i < a.limbs_.size(); ++i) {
            std::int64_t d = static_cast<std::int64_t>(a.limbs_[i]) - borrow -
                             (i < b.limbs_.size() ? static_cast<std::int64_t>(b.limbs_[i]) : 0);
            if (d < 0) {
                d += kBase;
                borrow = 1;
            } else {
                borrow = 0;
            }
            r.limbs_[i] = static_cast<std::uint32_t>(d);
        }
        r.trim();
        return r;
    }
};

[[nodiscard]] inline std::expected<BigInt, std::string> parse_bigint(std::string_view s) {
    if (s.empty()) return std::unexpected("empty integer");
    bool neg = false;
    std::size_t i = 0;
    if (s[0] == '+') i = 1;
    else if (s[0] == '-') { neg = true; i = 1; }
    if (i == s.size()) return std::unexpected("invalid integer");
    BigInt res(0);
    for (; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') return std::unexpected("invalid integer");
        res = res * BigInt(10) + BigInt(static_cast<std::int64_t>(s[i] - '0'));
    }
    return neg ? -res : res;
}

[[nodiscard]] inline std::string to_string(const BigInt& v) {
    return v.str();
}

#endif

} // namespace coreutils::math
