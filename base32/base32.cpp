// base32 — RFC 4648 Base32 encode/decode.
// C++26 showcase: consteval decode lookup table, std::expected, bit-stream packing.

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <expected>
#include <fstream>
#include <iostream>
#include <iterator>
#include <print>
#include <span>
#include <string>
#include <string_view>

namespace {

constexpr std::string_view kAlpha = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

consteval std::array<std::int8_t, 256> make_decode_lut() {
    std::array<std::int8_t, 256> lut{};
    lut.fill(-1);
    for (std::size_t i = 0; i < 32; ++i) {
        lut[static_cast<unsigned char>(kAlpha[i])] = static_cast<std::int8_t>(i);
    }
    return lut;
}

constexpr auto kDecodeLut = make_decode_lut();

std::string encode(std::string_view in, std::size_t wrap) {
    std::string raw;
    raw.reserve(((in.size() + 4) / 5) * 8);
    for (std::size_t i = 0; i < in.size(); i += 5) {
        const std::size_t rem = std::min<std::size_t>(5, in.size() - i);
        std::uint64_t bits = 0;
        for (std::size_t k = 0; k < rem; ++k) {
            bits |= static_cast<std::uint64_t>(static_cast<unsigned char>(in[i + k])) << (32 - k * 8);
        }
        const std::size_t chars = (rem * 8 + 4) / 5;
        for (std::size_t k = 0; k < chars; ++k) raw.push_back(kAlpha[(bits >> (35 - k * 5)) & 0x1FU]);
        for (std::size_t k = chars; k < 8; ++k) raw.push_back('=');
    }
    if (raw.empty() || wrap == 0) return raw;

    std::string wrapped;
    for (std::size_t i = 0; i < raw.size(); i += wrap) {
        wrapped.append(raw, i, std::min(wrap, raw.size() - i));
        wrapped.push_back('\n');
    }
    return wrapped;
}

std::expected<std::string, std::string> decode(std::string_view in, bool ignore_garbage) {
    std::string out;
    std::uint64_t acc = 0;
    int bits = 0;
    for (unsigned char ch : in) {
        if (ch == '\n' || ch == '\r' || ch == '=') continue;
        const std::int8_t v = kDecodeLut[ch];
        if (v < 0) {
            if (ignore_garbage) continue;
            return std::unexpected("invalid input");
        }
        acc = (acc << 5) | static_cast<std::uint64_t>(v);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xFFU));
        }
    }
    return out;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool do_decode = false;
    bool ignore_garbage = false;
    std::size_t wrap = 76;
    std::string_view file = "-";

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: base32 [-di] [-w COLS] [FILE]\nBase32 encode or decode FILE or standard input.");
            return 0;
        }
        if (!opts_done && (arg == "-d" || arg == "--decode")) { do_decode = true; continue; }
        if (!opts_done && (arg == "-i" || arg == "--ignore-garbage")) { ignore_garbage = true; continue; }
        if (!opts_done && (arg == "-w" || arg == "--wrap") && i + 1 < args.size()) {
            const std::string_view v(args[++i]);
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), wrap);
            if (ec != std::errc{} || ptr != v.data() + v.size()) {
                std::println(stderr, "base32: invalid wrap size '{}'", v);
                return 1;
            }
            continue;
        }
        file = arg;
    }

    std::ifstream fin;
    std::istream* in = &std::cin;
    if (file != "-") {
        fin.open(std::string(file), std::ios::binary);
        if (!fin) { std::println(stderr, "base32: {}: No such file", file); return 1; }
        in = &fin;
    }

    const std::string data((std::istreambuf_iterator<char>(*in)), std::istreambuf_iterator<char>());
    if (do_decode) {
        auto out = decode(data, ignore_garbage);
        if (!out) { std::println(stderr, "base32: {}", out.error()); return 1; }
        std::cout.write(out->data(), static_cast<std::streamsize>(out->size()));
    } else {
        const std::string out = encode(data, wrap);
        std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
    }
    return 0;
}
