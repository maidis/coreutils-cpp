// md5sum — compute and check RFC 1321 MD5 message digests.
// C++26 showcase: constexpr MD5 + static_assert RFC 1321 vectors, std::as_bytes (zero reinterpret_cast!),
//                 <bit> (std::rotl, std::bit_cast, std::byteswap).

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::array<std::uint32_t, 64> kMd5K = {
    0xd76aa478U, 0xe8c7b756U, 0x242070dbU, 0xc1bdceeeU, 0xf57c0fafU, 0x4787c62aU, 0xa8304613U, 0xfd469501U,
    0x698098d8U, 0x8b44f7afU, 0xffff5bb1U, 0x895cd7beU, 0x6b901122U, 0xfd987193U, 0xa679438eU, 0x49b40821U,
    0xf61e2562U, 0xc040b340U, 0x265e5a51U, 0xe9b6c7aaU, 0xd62f105dU, 0x02441453U, 0xd8a1e681U, 0xe7d3fbc8U,
    0x21e1cde6U, 0xc33707d6U, 0xf4d50d87U, 0x455a14edU, 0xa9e3e905U, 0xfcefa3f8U, 0x676f02d9U, 0x8d2a4c8aU,
    0xfffa3942U, 0x8771f681U, 0x6d9d6122U, 0xfde5380cU, 0xa4beea44U, 0x4bdecfa9U, 0xf6bb4b60U, 0xbebfbc70U,
    0x289b7ec6U, 0xeaa127faU, 0xd4ef3085U, 0x04881d05U, 0xd9d4d039U, 0xe6db99e5U, 0x1fa27cf8U, 0xc4ac5665U,
    0xf4292244U, 0x432aff97U, 0xab9423a7U, 0xfc93a039U, 0x655b59c3U, 0x8f0ccc92U, 0xffeff47dU, 0x85845dd1U,
    0x6fa87e4fU, 0xfe2ce6e0U, 0xa3014314U, 0x4e0811a1U, 0xf7537e82U, 0xbd3af235U, 0x2ad7d2bbU, 0xeb86d391U,
};

constexpr std::array<int, 64> kShift = {
    7,12,17,22, 7,12,17,22, 7,12,17,22, 7,12,17,22,
    5, 9,14,20, 5, 9,14,20, 5, 9,14,20, 5, 9,14,20,
    4,11,16,23, 4,11,16,23, 4,11,16,23, 4,11,16,23,
    6,10,15,21, 6,10,15,21, 6,10,15,21, 6,10,15,21,
};

constexpr std::uint32_t load_le32(const std::byte* p) noexcept {
    const auto v = std::bit_cast<std::uint32_t>(std::array{p[0], p[1], p[2], p[3]});
    return (std::endian::native == std::endian::big) ? std::byteswap(v) : v;
}

class Md5 {
public:
    constexpr void update(std::span<const std::byte> data) noexcept {
        bits_ += static_cast<std::uint64_t>(data.size()) * 8ULL;
        std::size_t i = 0;
        if (len_ > 0) {
            const std::size_t take = std::min(64 - len_, data.size());
            std::copy_n(data.data(), take, buf_.data() + len_);
            len_ += take;
            i += take;
            if (len_ == 64) { compress(buf_.data()); len_ = 0; }
        }
        for (; i + 64 <= data.size(); i += 64) compress(data.data() + i);
        if (i < data.size()) {
            len_ = data.size() - i;
            std::copy_n(data.data() + i, len_, buf_.data());
        }
    }

    [[nodiscard]] constexpr std::string finalize_hex() {
        constexpr std::string_view kHex = "0123456789abcdef";
        const std::uint64_t total_bits = bits_;
        std::array<std::byte, 64> pad{};
        pad[0] = std::byte{0x80};
        const std::size_t pad_len = (len_ < 56) ? (56 - len_) : (120 - len_);
        update(std::span(pad).first(pad_len));

        std::array<std::byte, 8> tail{};
        for (int i = 0; i < 8; ++i) {
            tail[static_cast<std::size_t>(i)] = std::byte{static_cast<unsigned char>((total_bits >> (i * 8)) & 0xFFU)};
        }
        update(tail);

        std::string hex;
        hex.reserve(32);
        for (std::uint32_t w : state_) {
            for (int b = 0; b < 4; ++b) {
                const auto byte = static_cast<std::uint8_t>((w >> (b * 8)) & 0xFFU);
                hex.push_back(kHex[byte >> 4]);
                hex.push_back(kHex[byte & 0x0FU]);
            }
        }
        return hex;
    }

private:
    std::array<std::uint32_t, 4> state_{0x67452301U, 0xefcdab89U, 0x98badcfeU, 0x10325476U};
    std::array<std::byte, 64> buf_{};
    std::size_t len_ = 0;
    std::uint64_t bits_ = 0;

    constexpr void compress(const std::byte* block) noexcept {
        std::array<std::uint32_t, 16> m{};
        for (std::size_t i = 0; i < 16; ++i) m[i] = load_le32(block + i * 4);
        auto [a, b, c, d] = state_;
        for (std::size_t i = 0; i < 64; ++i) {
            std::uint32_t f = 0;
            std::size_t g = 0;
            if (i < 16)      { f = (b & c) | (~b & d); g = i; }
            else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) % 16; }
            else if (i < 48) { f = b ^ c ^ d;          g = (3 * i + 5) % 16; }
            else             { f = c ^ (b | ~d);       g = (7 * i) % 16; }
            const std::uint32_t next_b = b + std::rotl(a + f + kMd5K[i] + m[g], kShift[i]);
            a = d; d = c; c = b; b = next_b;
        }
        state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d;
    }
};

constexpr std::string md5_of(std::string_view sv) {
    Md5 md5;
    std::array<std::byte, 64> tmp{};
    std::size_t i = 0;
    while (i < sv.size()) {
        const std::size_t n = std::min(tmp.size(), sv.size() - i);
        for (std::size_t k = 0; k < n; ++k) tmp[k] = std::byte{static_cast<unsigned char>(sv[i + k])};
        md5.update(std::span(tmp).first(n));
        i += n;
    }
    return md5.finalize_hex();
}

// Compile-time RFC 1321 self-verification.
static_assert(md5_of("") == "d41d8cd98f00b204e9800998ecf8427e");
static_assert(md5_of("abc") == "900150983cd24fb0d6963f7d28e17f72");

std::string hash_stream(std::istream& in) {
    Md5 md5;
    std::array<char, 65536> buf{};
    while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
        md5.update(std::as_bytes(std::span(buf).first(static_cast<std::size_t>(in.gcount()))));
    }
    return md5.finalize_hex();
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool check_mode = false;
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: md5sum [-c] [FILE]...\nCompute or check RFC 1321 MD5 message digests.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("md5sum (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-c" || arg == "--check")) { check_mode = true; continue; }
        files.push_back(arg);
    }
    if (files.empty()) files.push_back("-");

    int status = 0;
    if (check_mode) {
        for (std::string_view list_path : files) {
            std::ifstream fin;
            std::istream* in = &std::cin;
            if (list_path != "-") {
                fin.open(std::string(list_path));
                if (!fin) { std::println(stderr, "md5sum: {}: No such file", list_path); return 1; }
                in = &fin;
            }
            std::string line;
            while (std::getline(*in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.size() < 35 || line[32] != ' ') continue;
                const std::string expected = line.substr(0, 32);
                const std::string target = line.substr(34);
                std::ifstream tf(target, std::ios::binary);
                if (!tf) { std::println("{}: FAILED open or read", target); status = 1; continue; }
                const bool ok = (hash_stream(tf) == expected);
                std::println("{}: {}", target, ok ? "OK" : "FAILED");
                if (!ok) status = 1;
            }
        }
        return status;
    }

    for (std::string_view path : files) {
        if (path == "-") {
            const auto h = hash_stream(std::cin);
            if (std::cin.bad()) { std::println(stderr, "md5sum: -: read error"); status = 1; continue; }
            std::println("{}  -", h);
        } else {
            std::error_code ec;
            if (std::filesystem::is_directory(path, ec)) {
                std::println(stderr, "md5sum: {}: Is a directory", path);
                status = 1;
                continue;
            }
            std::ifstream in(std::string(path), std::ios::binary);
            if (!in) { std::println(stderr, "md5sum: {}: No such file", path); status = 1; continue; }
            const auto h = hash_stream(in);
            if (in.bad()) { std::println(stderr, "md5sum: {}: read error", path); status = 1; continue; }
            std::println("{}  {}", h, path);
        }
    }
    return status;
}
