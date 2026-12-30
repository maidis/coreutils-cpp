#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace coreutils::hash {

/// Pure C++26 incremental MD5 implementation (RFC 1321) for md5sum.
class Md5 {
public:
    Md5() noexcept;
    void update(std::span<const std::byte> data) noexcept;
    void update(std::span<const std::uint8_t> data) noexcept;
    [[nodiscard]] std::array<std::uint8_t, 16> finalize() noexcept;
    [[nodiscard]] std::string finalize_hex() noexcept;

private:
    void transform(const std::uint8_t block[64]) noexcept;

    std::uint32_t state_[4];
    std::uint64_t bit_count_ = 0;
    std::uint8_t buffer_[64]{};
    std::size_t buffer_len_ = 0;
};

/// Pure C++26 incremental SHA-1 implementation (FIPS 180-4) for sha1sum.
class Sha1 {
public:
    Sha1() noexcept;
    void update(std::span<const std::uint8_t> data) noexcept;
    [[nodiscard]] std::array<std::uint8_t, 20> finalize() noexcept;
    [[nodiscard]] std::string finalize_hex() noexcept;

private:
    void transform(const std::uint8_t block[64]) noexcept;

    std::uint32_t state_[5];
    std::uint64_t bit_count_ = 0;
    std::uint8_t buffer_[64]{};
    std::size_t buffer_len_ = 0;
};

/// Pure C++26 incremental SHA-256 / SHA-224 implementation (FIPS 180-4).
class Sha256 {
public:
    explicit Sha256(bool is_224 = false) noexcept;
    void update(std::span<const std::uint8_t> data) noexcept;
    [[nodiscard]] std::vector<std::uint8_t> finalize() noexcept;
    [[nodiscard]] std::string finalize_hex() noexcept;

private:
    void transform(const std::uint8_t block[64]) noexcept;

    std::uint32_t state_[8];
    std::uint64_t bit_count_ = 0;
    std::uint8_t buffer_[64]{};
    std::size_t buffer_len_ = 0;
    bool is_224_ = false;
};

/// Pure C++26 incremental SHA-512 / SHA-384 implementation (FIPS 180-4).
class Sha512 {
public:
    explicit Sha512(bool is_384 = false) noexcept;
    void update(std::span<const std::uint8_t> data) noexcept;
    [[nodiscard]] std::vector<std::uint8_t> finalize() noexcept;
    [[nodiscard]] std::string finalize_hex() noexcept;

private:
    void transform(const std::uint8_t block[128]) noexcept;

    std::uint64_t state_[8];
    std::uint64_t bytes_lo_ = 0;
    std::uint64_t bytes_hi_ = 0;
    std::uint8_t buffer_[128]{};
    std::size_t buffer_len_ = 0;
    bool is_384_ = false;
};

/// Pure C++26 incremental BLAKE2b implementation (RFC 7693) for b2sum (1..64 byte digest).
class Blake2b {
public:
    explicit Blake2b(std::size_t out_bytes = 64) noexcept;
    void update(std::span<const std::uint8_t> data) noexcept;
    [[nodiscard]] std::vector<std::uint8_t> finalize() noexcept;
    [[nodiscard]] std::string finalize_hex() noexcept;

private:
    void compress(const std::uint8_t block[128], bool last) noexcept;

    std::uint64_t h_[8]{};
    std::uint64_t t_[2]{0, 0};
    std::uint8_t buf_[128]{};
    std::size_t buf_len_ = 0;
    std::size_t out_bytes_ = 64;
};

/// POSIX CRC-32 checksum used by `cksum` (polynomial 0x04C11DB7, MSB-first, appends byte length).
class PosixCrc32 {
public:
    PosixCrc32() noexcept = default;
    void update(std::span<const std::uint8_t> data) noexcept;
    [[nodiscard]] std::uint32_t finalize() const noexcept;
    [[nodiscard]] std::uint64_t byte_count() const noexcept { return count_; }

private:
    std::uint32_t crc_ = 0;
    std::uint64_t count_ = 0;
};

/// BSD 16-bit rotating checksum used by `sum -r` (default).
class BsdSum16 {
public:
    void update(std::span<const std::uint8_t> data) noexcept;
    [[nodiscard]] std::uint16_t checksum() const noexcept { return sum_; }
    [[nodiscard]] std::uint64_t blocks_1024() const noexcept { return (count_ + 1023) / 1024; }
    [[nodiscard]] std::uint64_t byte_count() const noexcept { return count_; }

private:
    std::uint16_t sum_ = 0;
    std::uint64_t count_ = 0;
};

/// System V 16-bit checksum used by `sum -s`.
class SysVSum16 {
public:
    void update(std::span<const std::uint8_t> data) noexcept;
    [[nodiscard]] std::uint16_t checksum() const noexcept;
    [[nodiscard]] std::uint64_t blocks_512() const noexcept { return (count_ + 511) / 512; }
    [[nodiscard]] std::uint64_t byte_count() const noexcept { return count_; }

private:
    std::uint64_t sum_ = 0;
    std::uint64_t count_ = 0;
};

/// Hex-encode a span of bytes as lowercase hex string.
[[nodiscard]] std::string to_hex(std::span<const std::uint8_t> bytes);

} // namespace coreutils::hash
