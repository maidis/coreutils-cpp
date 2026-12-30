#include "coreutils/hash.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

#if defined(__ARM_FEATURE_SHA2)
#  include <arm_neon.h>
#endif
#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
#  include <immintrin.h>
#  define COREUTILS_HAS_X86_SHANI_TARGET 1
#endif
#include <format>

namespace coreutils::hash {

namespace {

// RFC 1321 MD5 constants
constexpr std::uint32_t kMd5Shift[64] = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
};

constexpr std::uint32_t kMd5K[64] = {
    0xd76aa478U, 0xe8c7b756U, 0x242070dbU, 0xc1bdceeeU, 0xf57c0fafU, 0x4787c62aU, 0xa8304613U, 0xfd469501U,
    0x698098d8U, 0x8b44f7afU, 0xffff5bb1U, 0x895cd7beU, 0x6b901122U, 0xfd987193U, 0xa679438eU, 0x49b40821U,
    0xf61e2562U, 0xc040b340U, 0x265e5a51U, 0xe9b6c7aaU, 0xd62f105dU, 0x02441453U, 0xd8a1e681U, 0xe7d3fbc8U,
    0x21e1cde6U, 0xc33707d6U, 0xf4d50d87U, 0x455a14edU, 0xa9e3e905U, 0xfcefa3f8U, 0x676f02d9U, 0x8d2a4c8aU,
    0xfffa3942U, 0x8771f681U, 0x6d9d6122U, 0xfde5380cU, 0xa4beea44U, 0x4bdecfa9U, 0xf6bb4b60U, 0xbebfbc70U,
    0x289b7ec6U, 0xeaa127faU, 0xd4ef3085U, 0x04881d05U, 0xd9d4d039U, 0xe6db99e5U, 0x1fa27cf8U, 0xc4ac5665U,
    0xf4292244U, 0x432aff97U, 0xab9423a7U, 0xfc93a039U, 0x655b59c3U, 0x8f0ccc92U, 0xffeff47dU, 0x85845dd1U,
    0x6fa87e4fU, 0xfe2ce6e0U, 0xa3014314U, 0x4e0811a1U, 0xf7537e82U, 0xbd3af235U, 0x2ad7d2bbU, 0xeb86d391U,
};

// FIPS 180-4 SHA-256 round constants
constexpr std::uint32_t kSha256K[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U,
};

// FIPS 180-4 SHA-512 round constants
constexpr std::uint64_t kSha512K[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
    0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL,
};

// RFC 7693 BLAKE2b IV and message schedule sigma
constexpr std::uint64_t kBlake2bIV[8] = {
    0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
    0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL,
};

constexpr std::uint8_t kBlake2bSigma[12][16] = {
    { 0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15},
    {14, 10,  4,  8,  9, 15, 13,  6,  1, 12,  0,  2, 11,  7,  5,  3},
    {11,  8, 12,  0,  5,  2, 15, 13, 10, 14,  3,  6,  7,  1,  9,  4},
    { 7,  9,  3,  1, 13, 12, 11, 14,  2,  6,  5, 10,  4,  0, 15,  8},
    { 9,  0,  5,  7,  2,  4, 10, 15, 14,  1, 11, 12,  6,  8,  3, 13},
    { 2, 12,  6, 10,  0, 11,  8,  3,  4, 13,  7,  5, 15, 14,  1,  9},
    {12,  5,  1, 15, 14, 13,  4, 10,  0,  7,  6,  3,  9,  2,  8, 11},
    {13, 11,  7, 14, 12,  1,  3,  9,  5,  0, 15,  4,  8,  6,  2, 10},
    { 6, 15, 14,  9, 11,  3,  0,  8, 12,  2, 13,  7,  1,  4, 10,  5},
    {10,  2,  8,  4,  7,  6,  1,  5, 15, 11,  9, 14,  3, 12, 13,  0},
    { 0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15},
    {14, 10,  4,  8,  9, 15, 13,  6,  1, 12,  0,  2, 11,  7,  5,  3},
};

constexpr std::array<std::uint32_t, 256> make_posix_crc32_table() noexcept {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t c = i << 24;
        for (int bit = 0; bit < 8; ++bit) {
            c = (c & 0x80000000U) ? ((c << 1) ^ 0x04C11DB7U) : (c << 1);
        }
        table[i] = c;
    }
    return table;
}

constexpr auto kPosixCrcTable = make_posix_crc32_table();

[[nodiscard]] constexpr std::uint32_t load_be32(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8)  | static_cast<std::uint32_t>(p[3]);
}

[[nodiscard]] constexpr std::uint64_t load_be64(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint64_t>(load_be32(p)) << 32) | load_be32(p + 4);
}

[[nodiscard]] constexpr std::uint64_t load_le64(const std::uint8_t* p) noexcept {
    std::uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(p[i]) << (i * 8);
    return v;
}

} // namespace

std::string to_hex(std::span<const std::uint8_t> bytes) {
    std::string out;
    out.reserve(bytes.size() * 2);
    for (std::uint8_t b : bytes) {
        out += std::format("{:02x}", b);
    }
    return out;
}

// ============================================================================
// MD5 (RFC 1321)
// ============================================================================

Md5::Md5() noexcept
    : state_{0x67452301U, 0xefcdab89U, 0x98badcfeU, 0x10325476U} {}

void Md5::transform(const std::uint8_t block[64]) noexcept {
    std::uint32_t m[16];
    for (int i = 0; i < 16; ++i) {
        m[i] = static_cast<std::uint32_t>(block[i * 4]) |
               (static_cast<std::uint32_t>(block[i * 4 + 1]) << 8) |
               (static_cast<std::uint32_t>(block[i * 4 + 2]) << 16) |
               (static_cast<std::uint32_t>(block[i * 4 + 3]) << 24);
    }

    std::uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
    for (std::uint32_t i = 0; i < 64; ++i) {
        std::uint32_t f = 0, g = 0;
        if (i < 16)      { f = (b & c) | ((~b) & d); g = i; }
        else if (i < 32) { f = (d & b) | ((~d) & c); g = (5 * i + 1) % 16; }
        else if (i < 48) { f = b ^ c ^ d;            g = (3 * i + 5) % 16; }
        else             { f = c ^ (b | (~d));       g = (7 * i) % 16; }

        const std::uint32_t tmp = d;
        d = c;
        c = b;
        b = b + std::rotl(a + f + kMd5K[i] + m[g], static_cast<int>(kMd5Shift[i]));
        a = tmp;
    }

    state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d;
}

void Md5::update(std::span<const std::byte> data) noexcept {
    update(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(data.data()), data.size()));
}

void Md5::update(std::span<const std::uint8_t> data) noexcept {
    bit_count_ += static_cast<std::uint64_t>(data.size()) * 8ULL;
    std::size_t idx = 0;
    if (buffer_len_ > 0) {
        const std::size_t fill = std::min(64 - buffer_len_, data.size());
        std::memcpy(buffer_ + buffer_len_, data.data(), fill);
        buffer_len_ += fill;
        idx += fill;
        if (buffer_len_ == 64) { transform(buffer_); buffer_len_ = 0; }
    }
    while (idx + 64 <= data.size()) { transform(data.data() + idx); idx += 64; }
    if (idx < data.size()) {
        buffer_len_ = data.size() - idx;
        std::memcpy(buffer_, data.data() + idx, buffer_len_);
    }
}

std::array<std::uint8_t, 16> Md5::finalize() noexcept {
    const std::uint64_t total_bits = bit_count_;
    std::uint8_t pad[64]{};
    pad[0] = 0x80;
    const std::size_t pad_len = (buffer_len_ < 56) ? (56 - buffer_len_) : (120 - buffer_len_);
    update(std::span<const std::uint8_t>(pad, pad_len));
    std::uint8_t len_bytes[8];
    for (int i = 0; i < 8; ++i) len_bytes[i] = static_cast<std::uint8_t>((total_bits >> (i * 8)) & 0xFFU);
    update(std::span<const std::uint8_t>(len_bytes, 8));

    std::array<std::uint8_t, 16> digest{};
    for (int i = 0; i < 4; ++i) {
        digest[i * 4 + 0] = static_cast<std::uint8_t>((state_[i] >> 0) & 0xFFU);
        digest[i * 4 + 1] = static_cast<std::uint8_t>((state_[i] >> 8) & 0xFFU);
        digest[i * 4 + 2] = static_cast<std::uint8_t>((state_[i] >> 16) & 0xFFU);
        digest[i * 4 + 3] = static_cast<std::uint8_t>((state_[i] >> 24) & 0xFFU);
    }
    return digest;
}

std::string Md5::finalize_hex() noexcept {
    const auto d = finalize();
    return to_hex(d);
}

// ============================================================================
// SHA-1 (FIPS 180-4)
// ============================================================================

Sha1::Sha1() noexcept
    : state_{0x67452301U, 0xEFCDAB89U, 0x98BADCFEU, 0x10325476U, 0xC3D2E1F0U} {}

void Sha1::transform(const std::uint8_t block[64]) noexcept {
    std::uint32_t w[80];
    for (int i = 0; i < 16; ++i) w[i] = load_be32(block + i * 4);
    for (int i = 16; i < 80; ++i) w[i] = std::rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

    std::uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3], e = state_[4];
    for (int i = 0; i < 80; ++i) {
        std::uint32_t f = 0, k = 0;
        if (i < 20)      { f = (b & c) | ((~b) & d);           k = 0x5A827999U; }
        else if (i < 40) { f = b ^ c ^ d;                      k = 0x6ED9EBA1U; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d);    k = 0x8F1BBCDCU; }
        else             { f = b ^ c ^ d;                      k = 0xCA62C1D6U; }
        const std::uint32_t tmp = std::rotl(a, 5) + f + e + k + w[i];
        e = d; d = c; c = std::rotl(b, 30); b = a; a = tmp;
    }
    state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d; state_[4] += e;
}

void Sha1::update(std::span<const std::uint8_t> data) noexcept {
    bit_count_ += static_cast<std::uint64_t>(data.size()) * 8ULL;
    std::size_t idx = 0;
    if (buffer_len_ > 0) {
        const std::size_t fill = std::min(64 - buffer_len_, data.size());
        std::memcpy(buffer_ + buffer_len_, data.data(), fill);
        buffer_len_ += fill;
        idx += fill;
        if (buffer_len_ == 64) { transform(buffer_); buffer_len_ = 0; }
    }
    while (idx + 64 <= data.size()) { transform(data.data() + idx); idx += 64; }
    if (idx < data.size()) {
        buffer_len_ = data.size() - idx;
        std::memcpy(buffer_, data.data() + idx, buffer_len_);
    }
}

std::array<std::uint8_t, 20> Sha1::finalize() noexcept {
    const std::uint64_t total_bits = bit_count_;
    std::uint8_t pad[64]{};
    pad[0] = 0x80;
    const std::size_t pad_len = (buffer_len_ < 56) ? (56 - buffer_len_) : (120 - buffer_len_);
    update(std::span<const std::uint8_t>(pad, pad_len));
    std::uint8_t len_bytes[8];
    for (int i = 0; i < 8; ++i) len_bytes[i] = static_cast<std::uint8_t>((total_bits >> ((7 - i) * 8)) & 0xFFU);
    update(std::span<const std::uint8_t>(len_bytes, 8));

    std::array<std::uint8_t, 20> out{};
    for (int i = 0; i < 5; ++i) {
        out[i * 4 + 0] = static_cast<std::uint8_t>((state_[i] >> 24) & 0xFFU);
        out[i * 4 + 1] = static_cast<std::uint8_t>((state_[i] >> 16) & 0xFFU);
        out[i * 4 + 2] = static_cast<std::uint8_t>((state_[i] >> 8) & 0xFFU);
        out[i * 4 + 3] = static_cast<std::uint8_t>((state_[i] >> 0) & 0xFFU);
    }
    return out;
}

std::string Sha1::finalize_hex() noexcept {
    const auto d = finalize();
    return to_hex(d);
}

// ============================================================================
// SHA-256 / SHA-224 (FIPS 180-4)
// ============================================================================

Sha256::Sha256(bool is_224) noexcept : is_224_(is_224) {
    if (is_224) {
        state_[0] = 0xc1059ed8U; state_[1] = 0x367cd507U; state_[2] = 0x3070dd17U; state_[3] = 0xf70e5939U;
        state_[4] = 0xffc00b31U; state_[5] = 0x68581511U; state_[6] = 0x64f98fa7U; state_[7] = 0xbefa4fa4U;
    } else {
        state_[0] = 0x6a09e667U; state_[1] = 0xbb67ae85U; state_[2] = 0x3c6ef372U; state_[3] = 0xa54ff53aU;
        state_[4] = 0x510e527fU; state_[5] = 0x9b05688cU; state_[6] = 0x1f83d9abU; state_[7] = 0x5be0cd19U;
    }
}

#if defined(COREUTILS_HAS_X86_SHANI_TARGET)
namespace {
__attribute__((target("sha,sse4.1")))
void sha256_transform_x86_shani(std::uint32_t state[8], const std::uint8_t block[64]) noexcept {
    const __m128i shuf_mask = _mm_set_epi64x(0x0c0d0e0f08090a0bULL, 0x0405060700010203ULL);
    __m128i tmp = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&state[0]));
    __m128i state1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&state[4]));
    tmp = _mm_shuffle_epi32(tmp, 0xB1);        // [C, D, A, B]
    state1 = _mm_shuffle_epi32(state1, 0x1B);  // [E, F, G, H]
    __m128i state0 = _mm_alignr_epi8(tmp, state1, 8); // [A, B, E, F]
    state1 = _mm_blend_epi16(state1, tmp, 0xF0);      // [C, D, G, H]

    const __m128i abef_save = state0;
    const __m128i cdgh_save = state1;

    __m128i msg0 = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(block + 0)), shuf_mask);
    __m128i msg1 = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(block + 16)), shuf_mask);
    __m128i msg2 = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(block + 32)), shuf_mask);
    __m128i msg3 = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(block + 48)), shuf_mask);

#define COREUTILS_SHANI_DO4(msg, k_idx)                                                                 \
    do {                                                                                                \
        __m128i m_ = _mm_add_epi32((msg), _mm_loadu_si128(reinterpret_cast<const __m128i*>(&kSha256K[(k_idx)]))); \
        state1 = _mm_sha256rnds2_epu32(state1, state0, m_);                                             \
        m_ = _mm_shuffle_epi32(m_, 0x0E);                                                               \
        state0 = _mm_sha256rnds2_epu32(state0, state1, m_);                                             \
    } while (0)

#define COREUTILS_SHANI_SCHED(a, b, c, d)                                                               \
    do {                                                                                                \
        __m128i t_ = _mm_sha256msg1_epu32((a), (b));                                                    \
        t_ = _mm_add_epi32(t_, _mm_alignr_epi8((d), (c), 4));                                           \
        (a) = _mm_sha256msg2_epu32(t_, (d));                                                            \
    } while (0)

    COREUTILS_SHANI_DO4(msg0, 0);  COREUTILS_SHANI_SCHED(msg0, msg1, msg2, msg3);
    COREUTILS_SHANI_DO4(msg1, 4);  COREUTILS_SHANI_SCHED(msg1, msg2, msg3, msg0);
    COREUTILS_SHANI_DO4(msg2, 8);  COREUTILS_SHANI_SCHED(msg2, msg3, msg0, msg1);
    COREUTILS_SHANI_DO4(msg3, 12); COREUTILS_SHANI_SCHED(msg3, msg0, msg1, msg2);

    COREUTILS_SHANI_DO4(msg0, 16); COREUTILS_SHANI_SCHED(msg0, msg1, msg2, msg3);
    COREUTILS_SHANI_DO4(msg1, 20); COREUTILS_SHANI_SCHED(msg1, msg2, msg3, msg0);
    COREUTILS_SHANI_DO4(msg2, 24); COREUTILS_SHANI_SCHED(msg2, msg3, msg0, msg1);
    COREUTILS_SHANI_DO4(msg3, 28); COREUTILS_SHANI_SCHED(msg3, msg0, msg1, msg2);

    COREUTILS_SHANI_DO4(msg0, 32); COREUTILS_SHANI_SCHED(msg0, msg1, msg2, msg3);
    COREUTILS_SHANI_DO4(msg1, 36); COREUTILS_SHANI_SCHED(msg1, msg2, msg3, msg0);
    COREUTILS_SHANI_DO4(msg2, 40); COREUTILS_SHANI_SCHED(msg2, msg3, msg0, msg1);
    COREUTILS_SHANI_DO4(msg3, 44); COREUTILS_SHANI_SCHED(msg3, msg0, msg1, msg2);

    COREUTILS_SHANI_DO4(msg0, 48);
    COREUTILS_SHANI_DO4(msg1, 52);
    COREUTILS_SHANI_DO4(msg2, 56);
    COREUTILS_SHANI_DO4(msg3, 60);

#undef COREUTILS_SHANI_DO4
#undef COREUTILS_SHANI_SCHED

    state0 = _mm_add_epi32(state0, abef_save);
    state1 = _mm_add_epi32(state1, cdgh_save);

    tmp = _mm_shuffle_epi32(state0, 0x1B);       // [F, E, B, A]
    state1 = _mm_shuffle_epi32(state1, 0xB1);    // [D, C, H, G]
    state0 = _mm_blend_epi16(tmp, state1, 0xF0); // [D, C, B, A]
    state1 = _mm_alignr_epi8(state1, tmp, 8);    // [H, G, F, E]

    _mm_storeu_si128(reinterpret_cast<__m128i*>(&state[0]), state0);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(&state[4]), state1);
}

bool cpu_has_shani() noexcept {
    static const bool supported = []() noexcept {
        __builtin_cpu_init();
        return __builtin_cpu_supports("sha") && __builtin_cpu_supports("sse4.1");
    }();
    return supported;
}
} // namespace
#endif

void Sha256::transform(const std::uint8_t block[64]) noexcept {
#if defined(__ARM_FEATURE_SHA2)
    // Hardware-accelerated ARMv8 Crypto Extensions SHA-256 (Apple Silicon / ARM64)
    uint32x4_t abcd = vld1q_u32(&state_[0]);
    uint32x4_t efgh = vld1q_u32(&state_[4]);
    const uint32x4_t abcd_save = abcd;
    const uint32x4_t efgh_save = efgh;

    uint32x4_t m0 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(block + 0)));
    uint32x4_t m1 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(block + 16)));
    uint32x4_t m2 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(block + 32)));
    uint32x4_t m3 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(block + 48)));

    auto do4 = [&](uint32x4_t msg, int k_idx) noexcept {
        const uint32x4_t wk = vaddq_u32(msg, vld1q_u32(&kSha256K[k_idx]));
        const uint32x4_t tmp = abcd;
        abcd = vsha256hq_u32(abcd, efgh, wk);
        efgh = vsha256h2q_u32(efgh, tmp, wk);
    };
    auto sched = [](uint32x4_t a, uint32x4_t b, uint32x4_t c, uint32x4_t d) noexcept {
        return vsha256su1q_u32(vsha256su0q_u32(a, b), c, d);
    };

    do4(m0, 0);  m0 = sched(m0, m1, m2, m3);
    do4(m1, 4);  m1 = sched(m1, m2, m3, m0);
    do4(m2, 8);  m2 = sched(m2, m3, m0, m1);
    do4(m3, 12); m3 = sched(m3, m0, m1, m2);

    do4(m0, 16); m0 = sched(m0, m1, m2, m3);
    do4(m1, 20); m1 = sched(m1, m2, m3, m0);
    do4(m2, 24); m2 = sched(m2, m3, m0, m1);
    do4(m3, 28); m3 = sched(m3, m0, m1, m2);

    do4(m0, 32); m0 = sched(m0, m1, m2, m3);
    do4(m1, 36); m1 = sched(m1, m2, m3, m0);
    do4(m2, 40); m2 = sched(m2, m3, m0, m1);
    do4(m3, 44); m3 = sched(m3, m0, m1, m2);

    do4(m0, 48);
    do4(m1, 52);
    do4(m2, 56);
    do4(m3, 60);

    vst1q_u32(&state_[0], vaddq_u32(abcd, abcd_save));
    vst1q_u32(&state_[4], vaddq_u32(efgh, efgh_save));
    return;
#elif defined(COREUTILS_HAS_X86_SHANI_TARGET)
    if (cpu_has_shani()) {
        sha256_transform_x86_shani(state_, block);
        return;
    }
#endif
    std::uint32_t w[64];
    for (int i = 0; i < 16; ++i) w[i] = load_be32(block + i * 4);
    for (int i = 16; i < 64; ++i) {
        const std::uint32_t s0 = std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const std::uint32_t s1 = std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    std::uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
    std::uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
    for (int i = 0; i < 64; ++i) {
        const std::uint32_t S1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
        const std::uint32_t ch = (e & f) ^ ((~e) & g);
        const std::uint32_t t1 = h + S1 + ch + kSha256K[i] + w[i];
        const std::uint32_t S0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
        const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d;
    state_[4] += e; state_[5] += f; state_[6] += g; state_[7] += h;
}

void Sha256::update(std::span<const std::uint8_t> data) noexcept {
    bit_count_ += static_cast<std::uint64_t>(data.size()) * 8ULL;
    std::size_t idx = 0;
    if (buffer_len_ > 0) {
        const std::size_t fill = std::min(64 - buffer_len_, data.size());
        std::memcpy(buffer_ + buffer_len_, data.data(), fill);
        buffer_len_ += fill;
        idx += fill;
        if (buffer_len_ == 64) { transform(buffer_); buffer_len_ = 0; }
    }
    while (idx + 64 <= data.size()) { transform(data.data() + idx); idx += 64; }
    if (idx < data.size()) {
        buffer_len_ = data.size() - idx;
        std::memcpy(buffer_, data.data() + idx, buffer_len_);
    }
}

std::vector<std::uint8_t> Sha256::finalize() noexcept {
    const std::uint64_t total_bits = bit_count_;
    std::uint8_t pad[64]{};
    pad[0] = 0x80;
    const std::size_t pad_len = (buffer_len_ < 56) ? (56 - buffer_len_) : (120 - buffer_len_);
    update(std::span<const std::uint8_t>(pad, pad_len));
    std::uint8_t len_bytes[8];
    for (int i = 0; i < 8; ++i) len_bytes[i] = static_cast<std::uint8_t>((total_bits >> ((7 - i) * 8)) & 0xFFU);
    update(std::span<const std::uint8_t>(len_bytes, 8));

    const int words = is_224_ ? 7 : 8;
    std::vector<std::uint8_t> out(static_cast<std::size_t>(words * 4));
    for (int i = 0; i < words; ++i) {
        out[static_cast<std::size_t>(i * 4 + 0)] = static_cast<std::uint8_t>((state_[i] >> 24) & 0xFFU);
        out[static_cast<std::size_t>(i * 4 + 1)] = static_cast<std::uint8_t>((state_[i] >> 16) & 0xFFU);
        out[static_cast<std::size_t>(i * 4 + 2)] = static_cast<std::uint8_t>((state_[i] >> 8) & 0xFFU);
        out[static_cast<std::size_t>(i * 4 + 3)] = static_cast<std::uint8_t>((state_[i] >> 0) & 0xFFU);
    }
    return out;
}

std::string Sha256::finalize_hex() noexcept {
    const auto d = finalize();
    return to_hex(d);
}

// ============================================================================
// SHA-512 / SHA-384 (FIPS 180-4)
// ============================================================================

Sha512::Sha512(bool is_384) noexcept : is_384_(is_384) {
    if (is_384) {
        state_[0] = 0xcbbb9d5dc1059ed8ULL; state_[1] = 0x629a292a367cd507ULL;
        state_[2] = 0x9159015a3070dd17ULL; state_[3] = 0x152fecd8f70e5939ULL;
        state_[4] = 0x67332667ffc00b31ULL; state_[5] = 0x8eb44a8768581511ULL;
        state_[6] = 0xdb0c2e0d64f98fa7ULL; state_[7] = 0x47b5481dbefa4fa4ULL;
    } else {
        state_[0] = 0x6a09e667f3bcc908ULL; state_[1] = 0xbb67ae8584caa73bULL;
        state_[2] = 0x3c6ef372fe94f82bULL; state_[3] = 0xa54ff53a5f1d36f1ULL;
        state_[4] = 0x510e527fade682d1ULL; state_[5] = 0x9b05688c2b3e6c1fULL;
        state_[6] = 0x1f83d9abfb41bd6bULL; state_[7] = 0x5be0cd19137e2179ULL;
    }
}

void Sha512::transform(const std::uint8_t block[128]) noexcept {
    std::uint64_t w[80];
    for (int i = 0; i < 16; ++i) w[i] = load_be64(block + i * 8);
    for (int i = 16; i < 80; ++i) {
        const std::uint64_t s0 = std::rotr(w[i - 15], 1) ^ std::rotr(w[i - 15], 8) ^ (w[i - 15] >> 7);
        const std::uint64_t s1 = std::rotr(w[i - 2], 19) ^ std::rotr(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    std::uint64_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
    std::uint64_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
    for (int i = 0; i < 80; ++i) {
        const std::uint64_t S1 = std::rotr(e, 14) ^ std::rotr(e, 18) ^ std::rotr(e, 41);
        const std::uint64_t ch = (e & f) ^ ((~e) & g);
        const std::uint64_t t1 = h + S1 + ch + kSha512K[i] + w[i];
        const std::uint64_t S0 = std::rotr(a, 28) ^ std::rotr(a, 34) ^ std::rotr(a, 39);
        const std::uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
        const std::uint64_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d;
    state_[4] += e; state_[5] += f; state_[6] += g; state_[7] += h;
}

void Sha512::update(std::span<const std::uint8_t> data) noexcept {
    const std::uint64_t add = static_cast<std::uint64_t>(data.size());
    const std::uint64_t prev = bytes_lo_;
    bytes_lo_ += add;
    if (bytes_lo_ < prev) ++bytes_hi_;

    std::size_t idx = 0;
    if (buffer_len_ > 0) {
        const std::size_t fill = std::min(128 - buffer_len_, data.size());
        std::memcpy(buffer_ + buffer_len_, data.data(), fill);
        buffer_len_ += fill;
        idx += fill;
        if (buffer_len_ == 128) { transform(buffer_); buffer_len_ = 0; }
    }
    while (idx + 128 <= data.size()) { transform(data.data() + idx); idx += 128; }
    if (idx < data.size()) {
        buffer_len_ = data.size() - idx;
        std::memcpy(buffer_, data.data() + idx, buffer_len_);
    }
}

std::vector<std::uint8_t> Sha512::finalize() noexcept {
    const std::uint64_t bits_hi = (bytes_hi_ << 3) | (bytes_lo_ >> 61);
    const std::uint64_t bits_lo = bytes_lo_ << 3;

    std::uint8_t pad[128]{};
    pad[0] = 0x80;
    const std::size_t pad_len = (buffer_len_ < 112) ? (112 - buffer_len_) : (240 - buffer_len_);
    update(std::span<const std::uint8_t>(pad, pad_len));

    std::uint8_t len_bytes[16];
    for (int i = 0; i < 8; ++i) len_bytes[i] = static_cast<std::uint8_t>((bits_hi >> ((7 - i) * 8)) & 0xFFU);
    for (int i = 0; i < 8; ++i) len_bytes[8 + i] = static_cast<std::uint8_t>((bits_lo >> ((7 - i) * 8)) & 0xFFU);
    update(std::span<const std::uint8_t>(len_bytes, 16));

    const int words = is_384_ ? 6 : 8;
    std::vector<std::uint8_t> out(static_cast<std::size_t>(words * 8));
    for (int i = 0; i < words; ++i) {
        for (int b = 0; b < 8; ++b) {
            out[static_cast<std::size_t>(i * 8 + b)] = static_cast<std::uint8_t>((state_[i] >> ((7 - b) * 8)) & 0xFFU);
        }
    }
    return out;
}

std::string Sha512::finalize_hex() noexcept {
    const auto d = finalize();
    return to_hex(d);
}

// ============================================================================
// BLAKE2b (RFC 7693)
// ============================================================================

Blake2b::Blake2b(std::size_t out_bytes) noexcept
    : out_bytes_(std::clamp<std::size_t>(out_bytes, 1, 64)) {
    for (int i = 0; i < 8; ++i) h_[i] = kBlake2bIV[i];
    // Parameter block word 0: fanout=1, depth=1, digest_length=out_bytes
    h_[0] ^= 0x01010000ULL ^ static_cast<std::uint64_t>(out_bytes_);
}

void Blake2b::compress(const std::uint8_t block[128], bool last) noexcept {
    std::uint64_t m[16];
    for (int i = 0; i < 16; ++i) m[i] = load_le64(block + i * 8);

    std::uint64_t v[16];
    for (int i = 0; i < 8; ++i) {
        v[i] = h_[i];
        v[i + 8] = kBlake2bIV[i];
    }
    v[12] ^= t_[0];
    v[13] ^= t_[1];
    if (last) v[14] = ~v[14];

    auto G = [&](int a, int b, int c, int d, std::uint64_t x, std::uint64_t y) {
        v[a] = v[a] + v[b] + x;
        v[d] = std::rotr(v[d] ^ v[a], 32);
        v[c] = v[c] + v[d];
        v[b] = std::rotr(v[b] ^ v[c], 24);
        v[a] = v[a] + v[b] + y;
        v[d] = std::rotr(v[d] ^ v[a], 16);
        v[c] = v[c] + v[d];
        v[b] = std::rotr(v[b] ^ v[c], 63);
    };

    for (int r = 0; r < 12; ++r) {
        const auto& s = kBlake2bSigma[r];
        G(0, 4,  8, 12, m[s[0]],  m[s[1]]);
        G(1, 5,  9, 13, m[s[2]],  m[s[3]]);
        G(2, 6, 10, 14, m[s[4]],  m[s[5]]);
        G(3, 7, 11, 15, m[s[6]],  m[s[7]]);
        G(0, 5, 10, 15, m[s[8]],  m[s[9]]);
        G(1, 6, 11, 12, m[s[10]], m[s[11]]);
        G(2, 7,  8, 13, m[s[12]], m[s[13]]);
        G(3, 4,  9, 14, m[s[14]], m[s[15]]);
    }

    for (int i = 0; i < 8; ++i) {
        h_[i] ^= v[i] ^ v[i + 8];
    }
}

void Blake2b::update(std::span<const std::uint8_t> data) noexcept {
    std::size_t idx = 0;
    while (idx < data.size()) {
        if (buf_len_ == 128) {
            t_[0] += 128;
            if (t_[0] < 128) ++t_[1];
            compress(buf_, false);
            buf_len_ = 0;
        }
        const std::size_t take = std::min(128 - buf_len_, data.size() - idx);
        std::memcpy(buf_ + buf_len_, data.data() + idx, take);
        buf_len_ += take;
        idx += take;
    }
}

std::vector<std::uint8_t> Blake2b::finalize() noexcept {
    t_[0] += static_cast<std::uint64_t>(buf_len_);
    if (t_[0] < static_cast<std::uint64_t>(buf_len_)) ++t_[1];
    if (buf_len_ < 128) {
        std::memset(buf_ + buf_len_, 0, 128 - buf_len_);
    }
    compress(buf_, true);

    std::vector<std::uint8_t> out(out_bytes_);
    for (std::size_t i = 0; i < out_bytes_; ++i) {
        out[i] = static_cast<std::uint8_t>((h_[i / 8] >> ((i % 8) * 8)) & 0xFFU);
    }
    return out;
}

std::string Blake2b::finalize_hex() noexcept {
    const auto d = finalize();
    return to_hex(d);
}

// ============================================================================
// POSIX CRC-32, BSD 16-bit, SysV 16-bit
// ============================================================================

void PosixCrc32::update(std::span<const std::uint8_t> data) noexcept {
    std::uint32_t c = crc_;
    for (std::uint8_t b : data) {
        c = (c << 8) ^ kPosixCrcTable[((c >> 24) ^ b) & 0xFFU];
    }
    crc_ = c;
    count_ += data.size();
}

std::uint32_t PosixCrc32::finalize() const noexcept {
    std::uint32_t c = crc_;
    std::uint64_t len = count_;
    while (len != 0) {
        c = (c << 8) ^ kPosixCrcTable[((c >> 24) ^ (len & 0xFFU)) & 0xFFU];
        len >>= 8;
    }
    return ~c;
}

void BsdSum16::update(std::span<const std::uint8_t> data) noexcept {
    std::uint16_t s = sum_;
    for (std::uint8_t b : data) {
        s = static_cast<std::uint16_t>((s >> 1) + ((s & 1U) << 15));
        s = static_cast<std::uint16_t>((s + b) & 0xFFFFU);
    }
    sum_ = s;
    count_ += data.size();
}

void SysVSum16::update(std::span<const std::uint8_t> data) noexcept {
    for (std::uint8_t b : data) sum_ += b;
    count_ += data.size();
}

std::uint16_t SysVSum16::checksum() const noexcept {
    const std::uint64_t r = (sum_ & 0xFFFFULL) + ((sum_ & 0xFFFFFFFFULL) >> 16);
    return static_cast<std::uint16_t>((r & 0xFFFFULL) + (r >> 16));
}

} // namespace coreutils::hash
