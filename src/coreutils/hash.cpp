#include "coreutils/hash.hpp"

#include <bit>
#include <cstring>
#include <format>

namespace coreutils::hash {

namespace {

// RFC 1321 per-round shift amounts
constexpr std::uint32_t kMd5Shift[64] = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
};

// RFC 1321 sine-derived constants: floor(2^32 * abs(sin(i + 1)))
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

// Compile-time POSIX CRC-32 lookup table (polynomial 0x04C11DB7, MSB-first).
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

} // namespace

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

    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];

    for (std::uint32_t i = 0; i < 64; ++i) {
        std::uint32_t f = 0;
        std::uint32_t g = 0;
        if (i < 16) {
            f = (b & c) | ((~b) & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | ((~d) & c);
            g = (5 * i + 1) % 16;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3 * i + 5) % 16;
        } else {
            f = c ^ (b | (~d));
            g = (7 * i) % 16;
        }

        const std::uint32_t tmp = d;
        d = c;
        c = b;
        b = b + std::rotl(a + f + kMd5K[i] + m[g], static_cast<int>(kMd5Shift[i]));
        a = tmp;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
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
        if (buffer_len_ == 64) {
            transform(buffer_);
            buffer_len_ = 0;
        }
    }

    while (idx + 64 <= data.size()) {
        transform(data.data() + idx);
        idx += 64;
    }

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
    for (int i = 0; i < 8; ++i) {
        len_bytes[i] = static_cast<std::uint8_t>((total_bits >> (i * 8)) & 0xFFU);
    }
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
    std::string out;
    out.reserve(32);
    for (std::uint8_t b : d) {
        out += std::format("{:02x}", b);
    }
    return out;
}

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
    for (std::uint8_t b : data) {
        sum_ += b;
    }
    count_ += data.size();
}

std::uint16_t SysVSum16::checksum() const noexcept {
    const std::uint64_t r = (sum_ & 0xFFFFULL) + ((sum_ & 0xFFFFFFFFULL) >> 16);
    return static_cast<std::uint16_t>((r & 0xFFFFULL) + (r >> 16));
}

} // namespace coreutils::hash
