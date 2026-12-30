#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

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

} // namespace coreutils::hash
