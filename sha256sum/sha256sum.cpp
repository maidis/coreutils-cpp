// sha256sum — compute and check FIPS 180-4 SHA-256 message digests.
// C++26 showcase: constexpr SHA-256 + static_assert FIPS 180-4 vectors, std::as_bytes (zero reinterpret_cast!),
//                 <bit> (std::rotr, std::bit_cast, std::byteswap).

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

constexpr std::array<std::uint32_t, 64> kSha256K = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U,
};

constexpr std::uint32_t load_be32(const std::byte* p) noexcept {
    const auto v = std::bit_cast<std::uint32_t>(std::array{p[0], p[1], p[2], p[3]});
    return (std::endian::native == std::endian::little) ? std::byteswap(v) : v;
}

class Sha256 {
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
            tail[static_cast<std::size_t>(i)] = std::byte{static_cast<unsigned char>((total_bits >> ((7 - i) * 8)) & 0xFFU)};
        }
        update(tail);

        std::string hex;
        hex.reserve(64);
        for (std::uint32_t w : state_) {
            for (int shift = 28; shift >= 0; shift -= 4) hex.push_back(kHex[(w >> shift) & 0x0FU]);
        }
        return hex;
    }

private:
    std::array<std::uint32_t, 8> state_{
        0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U,
    };
    std::array<std::byte, 64> buf_{};
    std::size_t len_ = 0;
    std::uint64_t bits_ = 0;

    constexpr void compress(const std::byte* block) noexcept {
        std::array<std::uint32_t, 64> w{};
        for (std::size_t i = 0; i < 16; ++i) w[i] = load_be32(block + i * 4);
        for (std::size_t i = 16; i < 64; ++i) {
            const std::uint32_t s0 = std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        auto [a, b, c, d, e, f, g, h] = state_;
        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint32_t S1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ (~e & g);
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
};

constexpr std::string sha256_of(std::string_view sv) {
    Sha256 sha;
    std::array<std::byte, 64> tmp{};
    std::size_t i = 0;
    while (i < sv.size()) {
        const std::size_t n = std::min(tmp.size(), sv.size() - i);
        for (std::size_t k = 0; k < n; ++k) tmp[k] = std::byte{static_cast<unsigned char>(sv[i + k])};
        sha.update(std::span(tmp).first(n));
        i += n;
    }
    return sha.finalize_hex();
}

// Compile-time FIPS 180-4 self-verification.
static_assert(sha256_of("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
static_assert(sha256_of("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

std::string hash_stream(std::istream& in) {
    Sha256 sha;
    std::array<char, 65536> buf{};
    while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
        sha.update(std::as_bytes(std::span(buf).first(static_cast<std::size_t>(in.gcount()))));
    }
    return sha.finalize_hex();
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
            std::println("Usage: sha256sum [-c] [FILE]...\nCompute or check FIPS 180-4 SHA-256 digests.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("sha256sum (coreutils-cpp C++26)"); return 0; }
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
                if (!fin) { std::println(stderr, "sha256sum: {}: No such file", list_path); return 1; }
                in = &fin;
            }
            std::string line;
            while (std::getline(*in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.size() < 67 || line[64] != ' ') continue;
                const std::string expected = line.substr(0, 64);
                const std::string target = line.substr(66);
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
            if (std::cin.bad()) { std::println(stderr, "sha256sum: -: read error"); status = 1; continue; }
            std::println("{}  -", h);
        } else {
            std::error_code ec;
            if (std::filesystem::is_directory(path, ec)) {
                std::println(stderr, "sha256sum: {}: Is a directory", path);
                status = 1;
                continue;
            }
            std::ifstream in(std::string(path), std::ios::binary);
            if (!in) { std::println(stderr, "sha256sum: {}: No such file", path); status = 1; continue; }
            const auto h = hash_stream(in);
            if (in.bad()) { std::println(stderr, "sha256sum: {}: read error", path); status = 1; continue; }
            std::println("{}  {}", h, path);
        }
    }
    return status;
}
