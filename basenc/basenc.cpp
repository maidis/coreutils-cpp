// basenc — encode/decode data using base64, base64url, base32, base32hex, base16, base2msbf, base2lsbf, or z85.
#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <format>
#include <print>
#include <string>
#include <string_view>

namespace {

enum class Mode { None, Base64, Base64Url, Base32, Base32Hex, Base16, Base2Msbf, Base2Lsbf, Z85 };

constexpr std::string_view kAlphaB64    = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr std::string_view kAlphaB64Url = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
constexpr std::string_view kAlphaB32    = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
constexpr std::string_view kAlphaB32Hex = "0123456789ABCDEFGHIJKLMNOPQRSTUV";
constexpr std::string_view kAlphaB16    = "0123456789ABCDEF";
constexpr std::string_view kAlphaZ85    = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-:+=^!/*?&<>()[]{}@%$#";

std::string wrap_string(std::string_view raw, std::size_t wrap_cols) {
    if (raw.empty()) return {};
    if (wrap_cols == 0) return std::string(raw);
    std::string out;
    out.reserve(raw.size() + raw.size() / wrap_cols + 2);
    for (std::size_t i = 0; i < raw.size(); i += wrap_cols) {
        const std::size_t len = std::min(wrap_cols, raw.size() - i);
        out.append(raw.data() + i, len);
        out.push_back('\n');
    }
    return out;
}

std::string encode_b64(std::string_view in, std::string_view alpha) {
    std::string out;
    out.reserve(((in.size() + 2) / 3) * 4);
    for (std::size_t i = 0; i < in.size(); i += 3) {
        const std::uint32_t b0 = static_cast<unsigned char>(in[i]);
        const std::uint32_t b1 = (i + 1 < in.size()) ? static_cast<unsigned char>(in[i + 1]) : 0;
        const std::uint32_t b2 = (i + 2 < in.size()) ? static_cast<unsigned char>(in[i + 2]) : 0;
        const std::uint32_t v = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(alpha[(v >> 18) & 0x3FU]);
        out.push_back(alpha[(v >> 12) & 0x3FU]);
        out.push_back((i + 1 < in.size()) ? alpha[(v >> 6) & 0x3FU] : '=');
        out.push_back((i + 2 < in.size()) ? alpha[v & 0x3FU] : '=');
    }
    return out;
}

std::expected<std::string, std::string> decode_b64(std::string_view in, std::string_view alpha, bool ignore_garbage) {
    std::array<std::int8_t, 256> lut{};
    lut.fill(-1);
    for (std::size_t i = 0; i < 64; ++i) lut[static_cast<unsigned char>(alpha[i])] = static_cast<std::int8_t>(i);
    std::string out;
    std::uint32_t acc = 0;
    int bits = 0;
    for (unsigned char ch : in) {
        if (ch == '\n' || ch == '\r' || ch == '=') continue;
        const std::int8_t v = lut[ch];
        if (v < 0) { if (ignore_garbage) continue; return std::unexpected("invalid input"); }
        acc = (acc << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back(static_cast<char>((acc >> bits) & 0xFFU)); }
    }
    return out;
}

std::string encode_b32(std::string_view in, std::string_view alpha) {
    std::string out;
    out.reserve(((in.size() + 4) / 5) * 8);
    for (std::size_t i = 0; i < in.size(); i += 5) {
        const std::size_t rem = std::min<std::size_t>(5, in.size() - i);
        std::uint64_t bits = 0;
        for (std::size_t k = 0; k < rem; ++k) {
            bits |= static_cast<std::uint64_t>(static_cast<unsigned char>(in[i + k])) << (32 - k * 8);
        }
        const std::size_t chars = (rem * 8 + 4) / 5;
        for (std::size_t k = 0; k < chars; ++k) out.push_back(alpha[(bits >> (35 - k * 5)) & 0x1FU]);
        for (std::size_t k = chars; k < 8; ++k) out.push_back('=');
    }
    return out;
}

std::expected<std::string, std::string> decode_b32(std::string_view in, std::string_view alpha, bool ignore_garbage) {
    std::array<std::int8_t, 256> lut{};
    lut.fill(-1);
    for (std::size_t i = 0; i < 32; ++i) lut[static_cast<unsigned char>(alpha[i])] = static_cast<std::int8_t>(i);
    std::string out;
    std::uint64_t acc = 0;
    int bits = 0;
    for (unsigned char ch : in) {
        if (ch == '\n' || ch == '\r' || ch == '=') continue;
        const std::int8_t v = lut[ch];
        if (v < 0) { if (ignore_garbage) continue; return std::unexpected("invalid input"); }
        acc = (acc << 5) | static_cast<std::uint64_t>(v);
        bits += 5;
        if (bits >= 8) { bits -= 8; out.push_back(static_cast<char>((acc >> bits) & 0xFFU)); }
    }
    return out;
}

std::string encode_b16(std::string_view in) {
    std::string out;
    out.reserve(in.size() * 2);
    for (unsigned char b : in) {
        out.push_back(kAlphaB16[b >> 4]);
        out.push_back(kAlphaB16[b & 0x0FU]);
    }
    return out;
}

std::expected<std::string, std::string> decode_b16(std::string_view in, bool ignore_garbage) {
    auto hval = [](unsigned char c) noexcept -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    std::string out;
    int hi = -1;
    for (unsigned char ch : in) {
        if (ch == '\n' || ch == '\r') continue;
        const int v = hval(ch);
        if (v < 0) { if (ignore_garbage) continue; return std::unexpected("invalid input"); }
        if (hi < 0) hi = v;
        else { out.push_back(static_cast<char>((hi << 4) | v)); hi = -1; }
    }
    if (hi >= 0) return std::unexpected("invalid input");
    return out;
}

std::string encode_b2(std::string_view in, bool msbf) {
    std::string out;
    out.reserve(in.size() * 8);
    for (unsigned char b : in) {
        for (int k = 0; k < 8; ++k) {
            const int bit = msbf ? ((b >> (7 - k)) & 1U) : ((b >> k) & 1U);
            out.push_back(bit ? '1' : '0');
        }
    }
    return out;
}

std::expected<std::string, std::string> decode_b2(std::string_view in, bool msbf, bool ignore_garbage) {
    std::string out;
    unsigned char byte = 0;
    int cnt = 0;
    for (unsigned char ch : in) {
        if (ch == '\n' || ch == '\r') continue;
        if (ch != '0' && ch != '1') { if (ignore_garbage) continue; return std::unexpected("invalid input"); }
        const unsigned char bit = static_cast<unsigned char>(ch - '0');
        if (msbf) byte = static_cast<unsigned char>((byte << 1) | bit);
        else byte = static_cast<unsigned char>(byte | (bit << cnt));
        if (++cnt == 8) { out.push_back(static_cast<char>(byte)); byte = 0; cnt = 0; }
    }
    if (cnt != 0) return std::unexpected("invalid input");
    return out;
}

std::expected<std::string, std::string> encode_z85(std::string_view in) {
    if (in.size() % 4 != 0) return std::unexpected("invalid input (length must be multiple of 4 characters)");
    std::string out;
    out.reserve((in.size() / 4) * 5);
    for (std::size_t i = 0; i < in.size(); i += 4) {
        std::uint32_t v = (static_cast<std::uint32_t>(static_cast<unsigned char>(in[i])) << 24) |
                          (static_cast<std::uint32_t>(static_cast<unsigned char>(in[i + 1])) << 16) |
                          (static_cast<std::uint32_t>(static_cast<unsigned char>(in[i + 2])) << 8) |
                          static_cast<std::uint32_t>(static_cast<unsigned char>(in[i + 3]));
        char chunk[5];
        for (int k = 4; k >= 0; --k) { chunk[k] = kAlphaZ85[v % 85]; v /= 85; }
        out.append(chunk, 5);
    }
    return out;
}

std::expected<std::string, std::string> decode_z85(std::string_view in, bool ignore_garbage) {
    std::array<std::int8_t, 256> lut{};
    lut.fill(-1);
    for (std::size_t i = 0; i < 85; ++i) lut[static_cast<unsigned char>(kAlphaZ85[i])] = static_cast<std::int8_t>(i);
    std::string out;
    std::uint64_t v = 0;
    int cnt = 0;
    for (unsigned char ch : in) {
        if (ch == '\n' || ch == '\r') continue;
        const std::int8_t d = lut[ch];
        if (d < 0) { if (ignore_garbage) continue; return std::unexpected("invalid input"); }
        v = v * 85 + static_cast<std::uint64_t>(d);
        if (++cnt == 5) {
            if (v > 0xFFFFFFFFULL) return std::unexpected("invalid input");
            out.push_back(static_cast<char>((v >> 24) & 0xFFU));
            out.push_back(static_cast<char>((v >> 16) & 0xFFU));
            out.push_back(static_cast<char>((v >> 8) & 0xFFU));
            out.push_back(static_cast<char>(v & 0xFFU));
            v = 0; cnt = 0;
        }
    }
    if (cnt != 0) return std::unexpected("invalid input");
    return out;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, "basenc");

    enum OptId : int {
        kB64 = 1000, kB64Url, kB32, kB32Hex, kB16, kB2Msbf, kB2Lsbf, kZ85, kHelp, kVersion
    };
    constexpr std::array<coreutils::args::OptionSpec, 13> kOpts = {{
        {'\0', "base64",    coreutils::args::ArgRequirement::None, kB64},
        {'\0', "base64url", coreutils::args::ArgRequirement::None, kB64Url},
        {'\0', "base32",    coreutils::args::ArgRequirement::None, kB32},
        {'\0', "base32hex", coreutils::args::ArgRequirement::None, kB32Hex},
        {'\0', "base16",    coreutils::args::ArgRequirement::None, kB16},
        {'\0', "base2msbf", coreutils::args::ArgRequirement::None, kB2Msbf},
        {'\0', "base2lsbf", coreutils::args::ArgRequirement::None, kB2Lsbf},
        {'\0', "z85",       coreutils::args::ArgRequirement::None, kZ85},
        {'d',  "decode",    coreutils::args::ArgRequirement::None, 'd'},
        {'i',  "ignore-garbage", coreutils::args::ArgRequirement::None, 'i'},
        {'w',  "wrap",      coreutils::args::ArgRequirement::Required, 'w'},
        {'\0', "help",      coreutils::args::ArgRequirement::None, kHelp},
        {'\0', "version",   coreutils::args::ArgRequirement::None, kVersion},
    }};
    auto parsed = coreutils::args::parse(argc, argv, kOpts);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (parsed->has_id(kHelp)) {
        std::println("Usage: {} [OPTION]... [FILE]", prog);
        std::println("basenc encode or decode FILE, or standard input, to standard output.\n");
        std::println("      --base64          same as 'base64' program (RFC4648 section 4)");
        std::println("      --base64url       file- and url-safe base64 (RFC4648 section 5)");
        std::println("      --base32          same as 'base32' program (RFC4648 section 6)");
        std::println("      --base32hex       extended hex alphabet base32 (RFC4648 section 7)");
        std::println("      --base16          hex encoding (RFC4648 section 8)");
        std::println("      --base2msbf       bit string with most significant bit (msb) first");
        std::println("      --base2lsbf       bit string with least significant bit (lsb) first");
        std::println("      --z85             ascii85-like encoding (ZeroMQ spec:32/Z85)");
        std::println("  -d, --decode          decode data");
        std::println("  -i, --ignore-garbage  when decoding, ignore non-alphabet characters");
        std::println("  -w, --wrap=COLS       wrap encoded lines after COLS character (default 76)");
        std::println("      --help            display this help and exit");
        std::println("      --version         output version information and exit");
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kVersion)) {
        coreutils::print_version("basenc");
        return coreutils::exit_code::kSuccess;
    }

    Mode mode = Mode::None;
    for (const auto& o : parsed->options) {
        switch (o.id) {
            case kB64:    mode = Mode::Base64; break;
            case kB64Url: mode = Mode::Base64Url; break;
            case kB32:    mode = Mode::Base32; break;
            case kB32Hex: mode = Mode::Base32Hex; break;
            case kB16:    mode = Mode::Base16; break;
            case kB2Msbf: mode = Mode::Base2Msbf; break;
            case kB2Lsbf: mode = Mode::Base2Lsbf; break;
            case kZ85:    mode = Mode::Z85; break;
            default: break;
        }
    }
    if (mode == Mode::None) {
        coreutils::error_msg(prog, "missing encoding type");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const bool decode = parsed->has('d');
    const bool ignore_garbage = parsed->has('i');
    std::size_t wrap = 76;
    if (auto wv = parsed->last_value('w')) {
        auto n = coreutils::parse::parse_uint64(*wv);
        if (!n) { coreutils::error_msg(prog, "invalid wrap size: '{}'", *wv); return coreutils::exit_code::kFailure; }
        wrap = static_cast<std::size_t>(*n);
    }

    const std::string_view input_path = parsed->operands.empty() ? "-" : std::string_view(parsed->operands[0]);
    auto data = coreutils::io::read_all_file(input_path, true);
    if (!data) { coreutils::error_msg(prog, "{}", data.error()); return coreutils::exit_code::kFailure; }

    std::expected<std::string, std::string> result;
    if (decode) {
        switch (mode) {
            case Mode::Base64:    result = decode_b64(*data, kAlphaB64, ignore_garbage); break;
            case Mode::Base64Url: result = decode_b64(*data, kAlphaB64Url, ignore_garbage); break;
            case Mode::Base32:    result = decode_b32(*data, kAlphaB32, ignore_garbage); break;
            case Mode::Base32Hex: result = decode_b32(*data, kAlphaB32Hex, ignore_garbage); break;
            case Mode::Base16:    result = decode_b16(*data, ignore_garbage); break;
            case Mode::Base2Msbf: result = decode_b2(*data, true, ignore_garbage); break;
            case Mode::Base2Lsbf: result = decode_b2(*data, false, ignore_garbage); break;
            case Mode::Z85:       result = decode_z85(*data, ignore_garbage); break;
            default: break;
        }
    } else {
        switch (mode) {
            case Mode::Base64:    result = wrap_string(encode_b64(*data, kAlphaB64), wrap); break;
            case Mode::Base64Url: result = wrap_string(encode_b64(*data, kAlphaB64Url), wrap); break;
            case Mode::Base32:    result = wrap_string(encode_b32(*data, kAlphaB32), wrap); break;
            case Mode::Base32Hex: result = wrap_string(encode_b32(*data, kAlphaB32Hex), wrap); break;
            case Mode::Base16:    result = wrap_string(encode_b16(*data), wrap); break;
            case Mode::Base2Msbf: result = wrap_string(encode_b2(*data, true), wrap); break;
            case Mode::Base2Lsbf: result = wrap_string(encode_b2(*data, false), wrap); break;
            case Mode::Z85: {
                auto z = encode_z85(*data);
                if (!z) result = std::unexpected(z.error());
                else result = wrap_string(*z, wrap);
                break;
            }
            default: break;
        }
    }

    if (!result) {
        coreutils::error_msg(prog, "{}", result.error());
        return coreutils::exit_code::kFailure;
    }
    if (auto w = coreutils::io::write_all(stdout, *result); !w) {
        coreutils::error_msg(prog, "write error: {}", w.error());
        return coreutils::exit_code::kFailure;
    }
    std::fflush(stdout);
    return coreutils::exit_code::kSuccess;
}
