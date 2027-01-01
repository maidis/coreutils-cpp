// base64 — RFC 4648 Base64 encode/decode with O(1)-memory streaming.
// C++26 showcase: consteval decode LUT, constexpr std::string & std::expected self-tests, streaming encoder/decoder.

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iostream>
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

class Base64Encoder {
public:
    constexpr explicit Base64Encoder(std::size_t wrap) noexcept : wrap_(wrap) {}

    constexpr void feed(std::string_view in, std::string& out) {
        for (unsigned char ch : in) {
            rem_[rem_len_++] = ch;
            if (rem_len_ == 3) {
                emit_triple(rem_[0], rem_[1], rem_[2], 3, out);
                rem_len_ = 0;
            }
        }
    }

    constexpr void finish(std::string& out) {
        if (rem_len_ > 0) {
            emit_triple(rem_[0], rem_len_ > 1 ? rem_[1] : 0, 0, rem_len_, out);
            rem_len_ = 0;
        }
        if (wrap_ > 0 && col_ > 0) {
            out.push_back('\n');
            col_ = 0;
        }
    }

private:
    std::size_t wrap_;
    std::size_t col_ = 0;
    std::array<std::uint8_t, 3> rem_{};
    std::size_t rem_len_ = 0;

    constexpr void push(char c, std::string& out) {
        out.push_back(c);
        if (wrap_ > 0 && ++col_ == wrap_) {
            out.push_back('\n');
            col_ = 0;
        }
    }

    constexpr void emit_triple(std::uint32_t b0, std::uint32_t b1, std::uint32_t b2, std::size_t count, std::string& out) {
        const std::uint32_t v = (b0 << 16) | (b1 << 8) | b2;
        push(kAlpha[(v >> 18) & 0x3FU], out);
        push(kAlpha[(v >> 12) & 0x3FU], out);
        push((count > 1) ? kAlpha[(v >> 6) & 0x3FU] : '=', out);
        push((count > 2) ? kAlpha[v & 0x3FU] : '=', out);
    }
};

class Base64Decoder {
public:
    constexpr explicit Base64Decoder(bool ignore_garbage) noexcept : ignore_garbage_(ignore_garbage) {}

    [[nodiscard]] constexpr std::expected<void, std::string> feed(std::string_view in, std::string& out) {
        for (unsigned char ch : in) {
            if (ch == '\n' || ch == '\r') continue;
            if (ch == '=') {
                seen_pad_ = true;
                ++pad_count_;
                if (pad_count_ > 2) return std::unexpected("invalid input");
                continue;
            }
            const std::int8_t v = kDecodeLut[ch];
            if (v < 0) {
                if (ignore_garbage_) continue;
                return std::unexpected("invalid input");
            }
            if (seen_pad_) return std::unexpected("invalid input");
            acc_ = (acc_ << 6) | static_cast<std::uint32_t>(v);
            bits_ += 6;
            ++data_chars_;
            if (bits_ >= 8) {
                bits_ -= 8;
                out.push_back(static_cast<char>((acc_ >> bits_) & 0xFFU));
            }
        }
        return {};
    }

    [[nodiscard]] constexpr std::expected<void, std::string> finish() const {
        if ((data_chars_ % 4) == 1) return std::unexpected("invalid input");
        if (seen_pad_ && ((data_chars_ + pad_count_) % 4) != 0) return std::unexpected("invalid input");
        return {};
    }

private:
    bool ignore_garbage_;
    std::uint32_t acc_ = 0;
    int bits_ = 0;
    std::size_t data_chars_ = 0;
    std::size_t pad_count_ = 0;
    bool seen_pad_ = false;
};

[[nodiscard]] constexpr std::string encode(std::string_view in, std::size_t wrap) {
    std::string out;
    Base64Encoder enc(wrap);
    enc.feed(in, out);
    enc.finish(out);
    return out;
}

[[nodiscard]] constexpr std::expected<std::string, std::string> decode(std::string_view in, bool ignore_garbage) {
    std::string out;
    Base64Decoder dec(ignore_garbage);
    if (auto r = dec.feed(in, out); !r) return std::unexpected(r.error());
    if (auto r = dec.finish(); !r) return std::unexpected(r.error());
    return out;
}

// Compile-time RFC 4648 self-verification (valid & invalid vectors).
static_assert(encode("", 0).empty());
static_assert(encode("foobar", 0) == "Zm9vYmFy");
static_assert(decode("Zm9vYmFy", false) == "foobar");
static_assert(!decode("!!!", false).has_value());
static_assert(!decode("A", false).has_value());
static_assert(!decode("Zg=", false).has_value());

} // namespace

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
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
        if (!opts_done && arg.starts_with("--")) {
            std::println(stderr, "base64: unrecognized option '{}'", arg);
            return 1;
        }
        file = arg;
    }

    std::ifstream fin;
    std::istream* in = &std::cin;
    if (file != "-") {
        std::error_code ec;
        if (fs::is_directory(file, ec)) {
            std::println(stderr, "base64: {}: Is a directory", file);
            return 1;
        }
        fin.open(std::string(file), std::ios::binary);
        if (!fin) { std::println(stderr, "base64: {}: No such file", file); return 1; }
        in = &fin;
    }

    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    std::array<char, 49152> buf{}; // 48 KiB (exact multiple of 3 bytes for O(1)-memory streaming)
    std::string out;
    out.reserve(68000);

    if (do_decode) {
        Base64Decoder dec(ignore_garbage);
        while (in->read(buf.data(), static_cast<std::streamsize>(buf.size())) || in->gcount() > 0) {
            out.clear();
            if (auto r = dec.feed(std::string_view(buf.data(), static_cast<std::size_t>(in->gcount())), out); !r) {
                std::println(stderr, "base64: {}", r.error());
                return 1;
            }
            if (!out.empty()) std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
        }
        if (in->bad()) { std::println(stderr, "base64: read error"); return 1; }
        if (auto r = dec.finish(); !r) {
            std::println(stderr, "base64: {}", r.error());
            return 1;
        }
    } else {
        Base64Encoder enc(wrap);
        while (in->read(buf.data(), static_cast<std::streamsize>(buf.size())) || in->gcount() > 0) {
            out.clear();
            enc.feed(std::string_view(buf.data(), static_cast<std::size_t>(in->gcount())), out);
            if (!out.empty()) std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
        }
        if (in->bad()) { std::println(stderr, "base64: read error"); return 1; }
        out.clear();
        enc.finish(out);
        if (!out.empty()) std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
    }

    std::cout.flush();
    if (!std::cout) { std::println(stderr, "base64: write error"); return 1; }
    return 0;
}
