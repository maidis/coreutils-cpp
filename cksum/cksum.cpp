// cksum — print POSIX CRC-32 checksum and byte count of each file.
// C++26 showcase: consteval compile-time CRC-32 table generation, std::array, std::println.

#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>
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

std::pair<std::uint32_t, std::uint64_t> crc32_stream(std::istream& in) {
    std::uint32_t crc = 0;
    std::uint64_t bytes = 0;
    std::array<char, 65536> buf{};

    while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
        const auto n = static_cast<std::size_t>(in.gcount());
        bytes += n;
        for (std::size_t i = 0; i < n; ++i) {
            const auto b = static_cast<unsigned char>(buf[i]);
            crc = (crc << 8) ^ kCrcTable[((crc >> 24) ^ b) & 0xFFU];
        }
    }

    // POSIX appends the byte length in little-endian base-256 digits, then complements.
    for (std::uint64_t len = bytes; len > 0; len >>= 8) {
        crc = (crc << 8) ^ kCrcTable[((crc >> 24) ^ (len & 0xFFU)) & 0xFFU];
    }
    return {~crc, bytes};
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    if (argc == 2 && std::string_view(args[1]) == "--help") {
        std::println("Usage: cksum [FILE]...\nPrint POSIX CRC-32 checksum and byte count of each FILE.");
        return 0;
    }

    std::vector<std::string_view> files;
    for (std::size_t i = 1; i < args.size(); ++i) files.emplace_back(args[i]);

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
        std::ifstream in(std::string(path), std::ios::binary);
        if (!in) {
            std::println(stderr, "cksum: {}: No such file or directory", path);
            status = 1;
            continue;
        }
        const auto [crc, bytes] = crc32_stream(in);
        std::println("{} {} {}", crc, bytes, path);
    }
    return status;
}
