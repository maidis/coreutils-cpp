// base64 — RFC 4648 Base64 encode/decode.
// C++26 showcase: consteval decode LUT, constexpr std::string & std::expected self-tests, monadic error handling.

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

constexpr std::string_view kAlpha = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

consteval std::array<std::int8_t, 256> make_decode_lut() {
    std::array<std::int8_t, 256> lut{};
    lut.fill(-1);
    for (std::size_t i = 0; i < 64; ++i) {
        lut[static_cast<unsigned char>(kAlpha[i])] = static_cast<std::int8_t>(i);
    }
    return lut;
}

constexpr auto kDecodeLut = make_decode_lut();

constexpr std::string encode(std::string_view in, std::size_t wrap) {
    if (in.empty()) return {};
    const std::size_t raw_len = ((in.size() + 2) / 3) * 4;
    std::string out;
    out.reserve(raw_len + (wrap > 0 ? (raw_len / wrap + 2) : 0));
    std::size_t col = 0;
    auto push = [&](char c) {
        out.push_back(c);
        if (wrap > 0 && ++col == wrap) { out.push_back('\n'); col = 0; }
    };
    for (std::size_t i = 0; i < in.size(); i += 3) {
        const std::uint32_t b0 = static_cast<unsigned char>(in[i]);
        const std::uint32_t b1 = (i + 1 < in.size()) ? static_cast<unsigned char>(in[i + 1]) : 0;
        const std::uint32_t b2 = (i + 2 < in.size()) ? static_cast<unsigned char>(in[i + 2]) : 0;
        const std::uint32_t v = (b0 << 16) | (b1 << 8) | b2;
        push(kAlpha[(v >> 18) & 0x3FU]);
        push(kAlpha[(v >> 12) & 0x3FU]);
        push((i + 1 < in.size()) ? kAlpha[(v >> 6) & 0x3FU] : '=');
        push((i + 2 < in.size()) ? kAlpha[v & 0x3FU] : '=');
    }
    if (wrap > 0 && col > 0) out.push_back('\n');
    return out;
}

constexpr std::expected<std::string, std::string> decode(std::string_view in, bool ignore_garbage) {
    std::string out;
    out.reserve((in.size() / 4) * 3);
    std::uint32_t acc = 0;
    int bits = 0;
    for (unsigned char ch : in) {
        if (ch == '\n' || ch == '\r' || ch == '=') continue;
        const std::int8_t v = kDecodeLut[ch];
        if (v < 0) {
            if (ignore_garbage) continue;
            return std::unexpected("invalid input");
        }
        acc = (acc << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xFFU));
        }
    }
    return out;
}

// Compile-time RFC 4648 self-verification using constexpr std::string & std::expected.
static_assert(encode("", 0).empty());
static_assert(encode("foobar", 0) == "Zm9vYmFy");
static_assert(decode("Zm9vYmFy", false) == "foobar");
static_assert(!decode("!!!", false).has_value());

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
            std::println("Usage: base64 [-di] [-w COLS] [FILE]\nBase64 encode or decode FILE or standard input.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("base64 (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-d" || arg == "--decode")) { do_decode = true; continue; }
        if (!opts_done && (arg == "-i" || arg == "--ignore-garbage")) { ignore_garbage = true; continue; }
        if (!opts_done && (arg == "-w" || arg == "--wrap") && i + 1 < args.size()) {
            const std::string_view v(args[++i]);
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), wrap);
            if (ec != std::errc{} || ptr != v.data() + v.size()) {
                std::println(stderr, "base64: invalid wrap size '{}'", v);
                return 1;
            }
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'd') do_decode = true;
                else if (c == 'i') ignore_garbage = true;
                else { std::println(stderr, "base64: invalid option -- '{}'", c); return 1; }
            }
            continue;
        }
        file = arg;
    }

    std::ifstream fin;
    std::istream* in = &std::cin;
    if (file != "-") {
        fin.open(std::string(file), std::ios::binary);
        if (!fin) { std::println(stderr, "base64: {}: No such file", file); return 1; }
        in = &fin;
    }

    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::string data;
    std::array<char, 65536> buf{};
    while (in->read(buf.data(), static_cast<std::streamsize>(buf.size())) || in->gcount() > 0) {
        data.append(buf.data(), static_cast<std::size_t>(in->gcount()));
    }
    if (do_decode) {
        return decode(data, ignore_garbage)
            .transform([](const std::string& out) {
                std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
                return 0;
            })
            .or_else([](std::string_view err) -> std::expected<int, std::string> {
                std::println(stderr, "base64: {}", err);
                return 1;
            })
            .value();
    }
    const std::string out = encode(data, wrap);
    std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
    return 0;
}
