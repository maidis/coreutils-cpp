// cksum — print POSIX CRC-32 checksum and byte count of each file.
// C++26 showcase: consteval CRC-32 LUT, constexpr streaming engine, compile-time static_assert verification.

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

consteval std::array<std::uint32_t, 256> make_posix_crc32_table() {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t crc = i << 24;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x80000000U) ? ((crc << 1) ^ 0x04C11DB7U) : (crc << 1);
        }
        table[i] = crc;
    }
    return table;
}

constexpr auto kCrcTable = make_posix_crc32_table();

class PosixCrc32 {
public:
    constexpr void update(std::span<const char> data) noexcept {
        bytes_ += data.size();
        for (char ch : data) {
            const auto b = static_cast<unsigned char>(ch);
            crc_ = (crc_ << 8) ^ kCrcTable[((crc_ >> 24) ^ b) & 0xFFU];
        }
    }

    [[nodiscard]] constexpr std::pair<std::uint32_t, std::uint64_t> finish() const noexcept {
        // POSIX appends the byte length in little-endian base-256 digits, then complements.
        std::uint32_t crc = crc_;
        for (std::uint64_t len = bytes_; len > 0; len >>= 8) {
            crc = (crc << 8) ^ kCrcTable[((crc >> 24) ^ (len & 0xFFU)) & 0xFFU];
        }
        return {~crc, bytes_};
    }

private:
    std::uint32_t crc_ = 0;
    std::uint64_t bytes_ = 0;
};

constexpr std::pair<std::uint32_t, std::uint64_t> crc32_of(std::string_view sv) noexcept {
    PosixCrc32 c;
    c.update(sv);
    return c.finish();
}

// Compile-time self-verification against standard POSIX cksum test vectors.
static_assert(crc32_of("") == std::pair<std::uint32_t, std::uint64_t>{4294967295U, 0ULL});
static_assert(crc32_of("hello\n") == std::pair<std::uint32_t, std::uint64_t>{3015617425U, 6ULL});

std::pair<std::uint32_t, std::uint64_t> crc32_stream(std::istream& in) {
    PosixCrc32 c;
    std::array<char, 65536> buf{};
    while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
        c.update(std::span(buf).first(static_cast<std::size_t>(in.gcount())));
    }
    return c.finish();
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    if (argc == 2 && std::string_view(args[1]) == "--help") {
        std::println("Usage: cksum [FILE]...\nPrint POSIX CRC-32 checksum and byte count of each FILE.");
        return 0;
    }
    if (argc == 2 && std::string_view(args[1]) == "--version") { std::println("cksum (coreutils-cpp C++26)"); return 0; }

    std::vector<std::string_view> files;
    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        files.push_back(arg);
    }

    if (files.empty()) {
        const auto [crc, bytes] = crc32_stream(std::cin);
        std::println("{} {}", crc, bytes);
        return 0;
    }

    int status = 0;
    for (std::string_view path : files) {
        if (path == "-") {
            const auto [crc, bytes] = crc32_stream(std::cin);
            std::println("{} {} -", crc, bytes);
            continue;
        }
        std::error_code ec;
        if (std::filesystem::is_directory(path, ec)) {
            std::println(stderr, "cksum: {}: Is a directory", path);
            status = 1;
            continue;
        }
        std::ifstream in(std::string(path), std::ios::binary);
        if (!in) {
            std::println(stderr, "cksum: {}: No such file or directory", path);
            status = 1;
            continue;
        }
        const auto [crc, bytes] = crc32_stream(in);
        if (in.bad()) { std::println(stderr, "cksum: {}: read error", path); status = 1; continue; }
        std::println("{} {} {}", crc, bytes, path);
    }
    return status;
}
