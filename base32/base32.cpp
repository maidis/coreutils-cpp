// base32 — RFC 4648 base32 encode or decode data (GNU Coreutils drop-in).
#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

constexpr std::array<std::int8_t, 256> make_decode_table() noexcept {
    std::array<std::int8_t, 256> t{};
    t.fill(-1);
    for (std::size_t i = 0; i < 32; ++i) {
        t[static_cast<unsigned char>(kAlphabet[i])] = static_cast<std::int8_t>(i);
    }
    return t;
}

constexpr auto kDecodeTable = make_decode_table();

std::string encode_base32(std::string_view input, std::size_t wrap_cols) {
    std::string out;
    out.reserve(((input.size() + 4) / 5) * 8 + (wrap_cols ? input.size() / 40 + 4 : 0));
    std::size_t col = 0;
    auto emit = [&](char c) {
        out.push_back(c);
        if (wrap_cols > 0 && ++col == wrap_cols) {
            out.push_back('\n');
            col = 0;
        }
    };

    std::size_t i = 0;
    while (i + 5 <= input.size()) {
        const std::uint64_t b0 = static_cast<unsigned char>(input[i + 0]);
        const std::uint64_t b1 = static_cast<unsigned char>(input[i + 1]);
        const std::uint64_t b2 = static_cast<unsigned char>(input[i + 2]);
        const std::uint64_t b3 = static_cast<unsigned char>(input[i + 3]);
        const std::uint64_t b4 = static_cast<unsigned char>(input[i + 4]);
        const std::uint64_t bits = (b0 << 32) | (b1 << 24) | (b2 << 16) | (b3 << 8) | b4;
        for (int s = 35; s >= 0; s -= 5) emit(kAlphabet[(bits >> s) & 0x1FU]);
        i += 5;
    }

    const std::size_t rem = input.size() - i;
    if (rem > 0) {
        std::uint64_t bits = 0;
        for (std::size_t k = 0; k < rem; ++k) {
            bits |= static_cast<std::uint64_t>(static_cast<unsigned char>(input[i + k])) << (32 - k * 8);
        }
        const std::size_t chars = (rem * 8 + 4) / 5;
        for (std::size_t k = 0; k < chars; ++k) emit(kAlphabet[(bits >> (35 - k * 5)) & 0x1FU]);
        for (std::size_t k = chars; k < 8; ++k) emit('=');
    }
    if (wrap_cols > 0 && col > 0) out.push_back('\n');
    return out;
}

std::expected<std::string, std::string> decode_base32(std::string_view input, bool ignore_garbage) {
    std::string out;
    out.reserve((input.size() * 5) / 8);

    std::uint64_t acc = 0;
    int bits = 0;
    bool saw_pad = false;
    int group_chars = 0;

    for (unsigned char ch : input) {
        if (ch == '\n' || ch == '\r') continue;
        if (ch == '=') {
            saw_pad = true;
            ++group_chars;
            if (group_chars == 8) { group_chars = 0; acc = 0; bits = 0; saw_pad = false; }
            continue;
        }
        const std::int8_t val = kDecodeTable[ch];
        if (val < 0) {
            if (ignore_garbage) continue;
            return std::unexpected("invalid input");
        }
        if (saw_pad) {
            if (ignore_garbage) continue;
            return std::unexpected("invalid input");
        }
        acc = (acc << 5) | static_cast<std::uint64_t>(val);
        bits += 5;
        ++group_chars;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xFFU));
        }
        if (group_chars == 8) { group_chars = 0; acc = 0; bits = 0; }
    }
    if (group_chars != 0 && !saw_pad && group_chars != 2 && group_chars != 4 && group_chars != 5 && group_chars != 7) {
        return std::unexpected("invalid input");
    }
    return out;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, "base32");

    constexpr std::array<coreutils::args::OptionSpec, 5> kOpts = {{
        {'d', "decode", coreutils::args::ArgRequirement::None, 'd'},
        {'i', "ignore-garbage", coreutils::args::ArgRequirement::None, 'i'},
        {'w', "wrap", coreutils::args::ArgRequirement::Required, 'w'},
        {'\0', "help", coreutils::args::ArgRequirement::None, 1000},
        {'\0', "version", coreutils::args::ArgRequirement::None, 1001},
    }};
    auto parsed = coreutils::args::parse(argc, argv, kOpts);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (parsed->has_id(1000)) {
        std::println("Usage: {} [OPTION]... [FILE]", prog);
        std::println("Base32 encode or decode FILE, or standard input, to standard output.\n");
        std::println("  -d, --decode          decode data");
        std::println("  -i, --ignore-garbage  when decoding, ignore non-alphabet characters");
        std::println("  -w, --wrap=COLS       wrap encoded lines after COLS character (default 76).");
        std::println("                          Use 0 to disable line wrapping");
        std::println("      --help            display this help and exit");
        std::println("      --version         output version information and exit");
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(1001)) {
        coreutils::print_version("base32");
        return coreutils::exit_code::kSuccess;
    }

    const bool decode = parsed->has('d');
    const bool ignore_garbage = parsed->has('i');
    std::size_t wrap = 76;
    if (auto wv = parsed->last_value('w')) {
        auto n = coreutils::parse::parse_uint64(*wv);
        if (!n) {
            coreutils::error_msg(prog, "invalid wrap size: '{}'", *wv);
            return coreutils::exit_code::kFailure;
        }
        wrap = static_cast<std::size_t>(*n);
    }
    if (parsed->operands.size() > 1) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[1]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const std::string_view input_path = parsed->operands.empty() ? "-" : std::string_view(parsed->operands[0]);
    auto data = coreutils::io::read_all_file(input_path, true);
    if (!data) {
        coreutils::error_msg(prog, "{}", data.error());
        return coreutils::exit_code::kFailure;
    }

    if (decode) {
        auto res = decode_base32(*data, ignore_garbage);
        if (!res) {
            coreutils::error_msg(prog, "{}", res.error());
            return coreutils::exit_code::kFailure;
        }
        if (auto w = coreutils::io::write_all(stdout, *res); !w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return coreutils::exit_code::kFailure;
        }
    } else {
        const std::string enc = encode_base32(*data, wrap);
        if (auto w = coreutils::io::write_all(stdout, enc); !w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return coreutils::exit_code::kFailure;
        }
    }
    std::fflush(stdout);
    return coreutils::exit_code::kSuccess;
}
