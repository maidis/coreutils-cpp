// b2sum — compute and check RFC 7693 BLAKE2b message digests.
// C++26 showcase: constexpr BLAKE2b + static_assert RFC 7693 vectors, std::as_bytes (zero reinterpret_cast!),
//                 <bit> (std::rotr, std::bit_cast, std::byteswap).

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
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

constexpr std::array<std::uint64_t, 8> kBlake2bIv = {
    0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
    0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL,
};

constexpr std::array<std::array<std::uint8_t, 16>, 12> kSigma = {{
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
    {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
    {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4},
    {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
    {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13},
    {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
    {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11},
    {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
    {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5},
    {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0},
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
    {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
}};

constexpr std::uint64_t load_le64(const std::byte* p) noexcept {
    const auto v = std::bit_cast<std::uint64_t>(std::array{p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]});
    return (std::endian::native == std::endian::big) ? std::byteswap(v) : v;
}

class Blake2b {
public:
    constexpr explicit Blake2b(std::size_t out_bytes = 64) noexcept : out_len_(out_bytes) {
        h_ = kBlake2bIv;
        h_[0] ^= 0x01010000ULL ^ static_cast<std::uint64_t>(out_len_);
    }

    constexpr void update(std::span<const std::byte> data) noexcept {
        std::size_t i = 0;
        while (i < data.size()) {
            if (buflen_ == 128) {
                add_counter(128);
                compress(false);
                buflen_ = 0;
            }
            const std::size_t take = std::min(128 - buflen_, data.size() - i);
            std::copy_n(data.data() + i, take, buf_.data() + buflen_);
            buflen_ += take;
            i += take;
        }
    }

    [[nodiscard]] constexpr std::string finalize_hex() {
        constexpr std::string_view kHex = "0123456789abcdef";
        add_counter(buflen_);
        std::fill(buf_.begin() + static_cast<std::ptrdiff_t>(buflen_), buf_.end(), std::byte{0});
        compress(true);

        std::string hex;
        hex.reserve(out_len_ * 2);
        for (std::size_t i = 0; i < out_len_; ++i) {
            const auto byte = static_cast<std::uint8_t>((h_[i / 8] >> ((i % 8) * 8)) & 0xFFU);
            hex.push_back(kHex[byte >> 4]);
            hex.push_back(kHex[byte & 0x0FU]);
        }
        return hex;
    }

private:
    std::array<std::uint64_t, 8> h_{};
    std::array<std::uint64_t, 2> t_{0, 0};
    std::array<std::byte, 128> buf_{};
    std::size_t buflen_ = 0;
    std::size_t out_len_ = 64;

    constexpr void add_counter(std::uint64_t inc) noexcept {
        t_[0] += inc;
        if (t_[0] < inc) ++t_[1];
    }

    static constexpr void mix(std::uint64_t& a, std::uint64_t& b, std::uint64_t& c, std::uint64_t& d,
                              std::uint64_t x, std::uint64_t y) noexcept {
        a = a + b + x; d = std::rotr(d ^ a, 32);
        c = c + d;     b = std::rotr(b ^ c, 24);
        a = a + b + y; d = std::rotr(d ^ a, 16);
        c = c + d;     b = std::rotr(b ^ c, 63);
    }

    constexpr void compress(bool last) noexcept {
        std::array<std::uint64_t, 16> m{};
        for (std::size_t i = 0; i < 16; ++i) m[i] = load_le64(buf_.data() + i * 8);

        std::array<std::uint64_t, 16> v{};
        for (std::size_t i = 0; i < 8; ++i) {
            v[i] = h_[i];
            v[i + 8] = kBlake2bIv[i];
        }
        v[12] ^= t_[0];
        v[13] ^= t_[1];
        if (last) v[14] = ~v[14];

        for (std::size_t r = 0; r < 12; ++r) {
            const auto& s = kSigma[r];
            mix(v[0], v[4], v[8],  v[12], m[s[0]],  m[s[1]]);
            mix(v[1], v[5], v[9],  v[13], m[s[2]],  m[s[3]]);
            mix(v[2], v[6], v[10], v[14], m[s[4]],  m[s[5]]);
            mix(v[3], v[7], v[11], v[15], m[s[6]],  m[s[7]]);
            mix(v[0], v[5], v[10], v[15], m[s[8]],  m[s[9]]);
            mix(v[1], v[6], v[11], v[12], m[s[10]], m[s[11]]);
            mix(v[2], v[7], v[8],  v[13], m[s[12]], m[s[13]]);
            mix(v[3], v[4], v[9],  v[14], m[s[14]], m[s[15]]);
        }
        for (std::size_t i = 0; i < 8; ++i) h_[i] ^= v[i] ^ v[i + 8];
    }
};

constexpr std::string blake2b_of(std::string_view sv, std::size_t out_bytes = 64) {
    Blake2b b2(out_bytes);
    std::array<std::byte, 128> tmp{};
    std::size_t i = 0;
    while (i < sv.size()) {
        const std::size_t n = std::min(tmp.size(), sv.size() - i);
        for (std::size_t k = 0; k < n; ++k) tmp[k] = std::byte{static_cast<unsigned char>(sv[i + k])};
        b2.update(std::span(tmp).first(n));
        i += n;
    }
    return b2.finalize_hex();
}

// Compile-time RFC 7693 BLAKE2b-512 self-verification.
static_assert(blake2b_of("") ==
              "786a02f742015903c6c6fd852552d272912f4740e15847618a86e217f71f5419"
              "d25e1031afee585313896444934eb04b903a685b1448b755d56f701afe9be2ce");
static_assert(blake2b_of("abc") ==
              "ba80a53f981c4d0d6a2797b69f12f6e94c212f14685ac4b74b12bb6fdbffa2d1"
              "7d87c5392aab792dc252d5de4533cc9518d38aa8dbf1925ab92386edd4009923");

std::string hash_stream(std::istream& in, std::size_t out_bytes) {
    Blake2b b2(out_bytes);
    std::array<char, 65536> buf{};
    while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
        b2.update(std::as_bytes(std::span(buf).first(static_cast<std::size_t>(in.gcount()))));
    }
    return b2.finalize_hex();
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool check_mode = false;
    std::size_t bits = 512;
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: b2sum [-c] [-l BITS] [FILE]...\nCompute or check RFC 7693 BLAKE2b digests.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("b2sum (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-c" || arg == "--check")) { check_mode = true; continue; }
        if (!opts_done && (arg == "-l" || arg == "--length") && i + 1 < args.size()) {
            const std::string_view v(args[++i]);
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), bits);
            if (ec != std::errc{} || ptr != v.data() + v.size() || bits == 0 || bits > 512 || (bits % 8) != 0) {
                std::println(stderr, "b2sum: invalid digest length '{}' (must be 8..512, multiple of 8)", v);
                return 1;
            }
            continue;
        }
        files.push_back(arg);
    }
    if (files.empty()) files.push_back("-");

    const std::size_t out_bytes = bits / 8;
    int status = 0;

    if (check_mode) {
        for (std::string_view list_path : files) {
            std::ifstream fin;
            std::istream* in = &std::cin;
            if (list_path != "-") {
                fin.open(std::string(list_path));
                if (!fin) { std::println(stderr, "b2sum: {}: No such file", list_path); return 1; }
                in = &fin;
            }
            std::string line;
            while (std::getline(*in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                const auto sep = line.find("  ");
                if (sep == std::string::npos || sep == 0 || (sep % 2) != 0 || sep > 128) continue;
                const std::string expected = line.substr(0, sep);
                const std::string target = line.substr(sep + 2);
                std::ifstream tf(target, std::ios::binary);
                if (!tf) { std::println("{}: FAILED open or read", target); status = 1; continue; }
                const bool ok = (hash_stream(tf, sep / 2) == expected);
                std::println("{}: {}", target, ok ? "OK" : "FAILED");
                if (!ok) status = 1;
            }
        }
        return status;
    }

    for (std::string_view path : files) {
        if (path == "-") {
            const auto h = hash_stream(std::cin, out_bytes);
            if (std::cin.bad()) { std::println(stderr, "b2sum: -: read error"); status = 1; continue; }
            std::println("{}  -", h);
        } else {
            std::error_code ec;
            if (std::filesystem::is_directory(path, ec)) {
                std::println(stderr, "b2sum: {}: Is a directory", path);
                status = 1;
                continue;
            }
            std::ifstream in(std::string(path), std::ios::binary);
            if (!in) { std::println(stderr, "b2sum: {}: No such file", path); status = 1; continue; }
            const auto h = hash_stream(in, out_bytes);
            if (in.bad()) { std::println(stderr, "b2sum: {}: read error", path); status = 1; continue; }
            std::println("{}  {}", h, path);
        }
    }
    return status;
}
