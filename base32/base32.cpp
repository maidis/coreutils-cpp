// base32 — RFC 4648 Base32 encode/decode with O(1)-memory streaming.
// C++26 showcase: consteval decode LUT, constexpr std::string & std::expected self-tests, streaming bit-packer.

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

class Base32Encoder {
public:
    constexpr explicit Base32Encoder(std::size_t wrap) noexcept : wrap_(wrap) {}

    constexpr void feed(std::string_view in, std::string& out) {
        for (unsigned char ch : in) {
            rem_[rem_len_++] = ch;
            if (rem_len_ == 5) {
                emit_block(5, out);
                rem_len_ = 0;
            }
        }
    }

    constexpr void finish(std::string& out) {
        if (rem_len_ > 0) {
            emit_block(rem_len_, out);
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
    std::array<std::uint8_t, 5> rem_{};
    std::size_t rem_len_ = 0;

    constexpr void push(char c, std::string& out) {
        out.push_back(c);
        if (wrap_ > 0 && ++col_ == wrap_) {
            out.push_back('\n');
            col_ = 0;
        }
    }

    constexpr void emit_block(std::size_t count, std::string& out) {
        std::uint64_t bits = 0;
        for (std::size_t k = 0; k < count; ++k) {
            bits |= static_cast<std::uint64_t>(rem_[k]) << (32 - k * 8);
        }
        const std::size_t chars = (count * 8 + 4) / 5;
        for (std::size_t k = 0; k < chars; ++k) push(kAlpha[(bits >> (35 - k * 5)) & 0x1FU], out);
        for (std::size_t k = chars; k < 8; ++k) push('=', out);
    }
};

class Base32Decoder {
public:
    constexpr explicit Base32Decoder(bool ignore_garbage) noexcept : ignore_garbage_(ignore_garbage) {}

    [[nodiscard]] constexpr std::expected<void, std::string> feed(std::string_view in, std::string& out) {
        for (unsigned char ch : in) {
            if (ch == '\n' || ch == '\r') continue;
            if (ch == '=') {
                seen_pad_ = true;
                ++pad_count_;
                if (pad_count_ > 6) return std::unexpected("invalid input");
                continue;
            }
            const std::int8_t v = kDecodeLut[ch];
            if (v < 0) {
                if (ignore_garbage_) continue;
                return std::unexpected("invalid input");
            }
            if (seen_pad_) return std::unexpected("invalid input");
            acc_ = (acc_ << 5) | static_cast<std::uint64_t>(v);
            bits_ += 5;
            ++data_chars_;
            if (bits_ >= 8) {
                bits_ -= 8;
                out.push_back(static_cast<char>((acc_ >> bits_) & 0xFFU));
            }
        }
        return {};
    }

    [[nodiscard]] constexpr std::expected<void, std::string> finish() const {
        const std::size_t rem = data_chars_ % 8;
        if (rem == 1 || rem == 3 || rem == 6) return std::unexpected("invalid input");
        if (seen_pad_ && ((data_chars_ + pad_count_) % 8) != 0) return std::unexpected("invalid input");
        return {};
    }

private:
    bool ignore_garbage_;
    std::uint64_t acc_ = 0;
    int bits_ = 0;
    std::size_t data_chars_ = 0;
    std::size_t pad_count_ = 0;
    bool seen_pad_ = false;
};

[[nodiscard]] constexpr std::string encode(std::string_view in, std::size_t wrap) {
    std::string out;
    Base32Encoder enc(wrap);
    enc.feed(in, out);
    enc.finish(out);
    return out;
}

[[nodiscard]] constexpr std::expected<std::string, std::string> decode(std::string_view in, bool ignore_garbage) {
    std::string out;
    Base32Decoder dec(ignore_garbage);
    if (auto r = dec.feed(in, out); !r) return std::unexpected(r.error());
    if (auto r = dec.finish(); !r) return std::unexpected(r.error());
    return out;
}

// Compile-time RFC 4648 self-verification (valid & invalid vectors).
static_assert(encode("", 0).empty());
static_assert(encode("foobar", 0) == "MZXW6YTBOI======");
static_assert(decode("MZXW6YTBOI======", false) == "foobar");
static_assert(!decode("1890", false).has_value());
static_assert(!decode("A", false).has_value());
static_assert(!decode("MY=", false).has_value());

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
            std::println("Usage: base32 [-di] [-w COLS] [FILE]\nBase32 encode or decode FILE or standard input.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("base32 (coreutils-cpp C++26)"); return 0; }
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
        if (!opts_done && arg.size() > 1 && arg[0] == '-' && arg[1] != '-') {
            for (char c : arg.substr(1)) {
                if (c == 'd') do_decode = true;
                else if (c == 'i') ignore_garbage = true;
                else { std::println(stderr, "base32: invalid option -- '{}'", c); return 1; }
            }
            continue;
        }
        if (!opts_done && arg.starts_with("--")) {
            std::println(stderr, "base32: unrecognized option '{}'", arg);
            return 1;
        }
        file = arg;
    }

    std::ifstream fin;
    std::istream* in = &std::cin;
    if (file != "-") {
        std::error_code ec;
        if (fs::is_directory(file, ec)) {
            std::println(stderr, "base32: {}: Is a directory", file);
            return 1;
        }
        fin.open(std::string(file), std::ios::binary);
        if (!fin) { std::println(stderr, "base32: {}: No such file", file); return 1; }
        in = &fin;
    }

    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    std::array<char, 40960> buf{}; // 40 KiB (exact multiple of 5 bytes for O(1)-memory streaming)
    std::string out;
    out.reserve(68000);

    if (do_decode) {
        Base32Decoder dec(ignore_garbage);
        while (in->read(buf.data(), static_cast<std::streamsize>(buf.size())) || in->gcount() > 0) {
            out.clear();
            if (auto r = dec.feed(std::string_view(buf.data(), static_cast<std::size_t>(in->gcount())), out); !r) {
                std::println(stderr, "base32: {}", r.error());
                return 1;
            }
            if (!out.empty()) std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
        }
        if (in->bad()) { std::println(stderr, "base32: read error"); return 1; }
        if (auto r = dec.finish(); !r) {
            std::println(stderr, "base32: {}", r.error());
            return 1;
        }
    } else {
        Base32Encoder enc(wrap);
        while (in->read(buf.data(), static_cast<std::streamsize>(buf.size())) || in->gcount() > 0) {
            out.clear();
            enc.feed(std::string_view(buf.data(), static_cast<std::size_t>(in->gcount())), out);
            if (!out.empty()) std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
        }
        if (in->bad()) { std::println(stderr, "base32: read error"); return 1; }
        out.clear();
        enc.finish(out);
        if (!out.empty()) std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
    }

    std::cout.flush();
    if (!std::cout) { std::println(stderr, "base32: write error"); return 1; }
    return 0;
}
