// base64 — base64 encode/decode data and print to standard output.
//
// Key C++26 & design highlights:
// - Compile-time (`consteval`) RFC 4648 encoding alphabet and 256-entry decoding
//   lookup table for branch-minimal, high-throughput streaming.
// - Supports `-d/--decode`, `-i/--ignore-garbage`, and `-w/--wrap=COLS`
//   (default 76; 0 disables wrapping) matching GNU Coreutils behavior.
// - Processes 3-byte-aligned ~64 KiB binary chunks so no inter-chunk carry
//   bytes are required during encoding, and strictly validates padding/quanta
//   during decoding.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <print>
#include <span>
#include <string>
#include <string_view>

namespace {

constexpr std::string_view kUtilName = "base64";

enum OptId : int {
    kHelp = 1000,
    kVersion,
};

constexpr std::array<char, 64> kEncodeTable = {
    'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P',
    'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', 'a', 'b', 'c', 'd', 'e', 'f',
    'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v',
    'w', 'x', 'y', 'z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '+', '/',
};

constexpr std::int8_t kDecInvalid = -1;
constexpr std::int8_t kDecPad = -2;
constexpr std::int8_t kDecNewline = -3;

consteval std::array<std::int8_t, 256> make_decode_table() noexcept {
    std::array<std::int8_t, 256> t{};
    t.fill(kDecInvalid);
    for (std::size_t i = 0; i < kEncodeTable.size(); ++i) {
        t[static_cast<unsigned char>(kEncodeTable[i])] = static_cast<std::int8_t>(i);
    }
    t[static_cast<unsigned char>('=')] = kDecPad;
    t[static_cast<unsigned char>('\n')] = kDecNewline;
    t[static_cast<unsigned char>('\r')] = kDecNewline;
    return t;
}

constexpr auto kDecodeTable = make_decode_table();

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]", prog);
    std::println("Base64 encode or decode FILE, or standard input, to standard output.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -d, --decode          decode data");
    std::println("  -i, --ignore-garbage  when decoding, ignore non-alphabet characters");
    std::println("  -w, --wrap=COLS       wrap encoded lines after COLS character (default 76).");
    std::println("                          Use 0 to disable line wrapping");
    std::println("      --help            display this help and exit");
    std::println("      --version         output version information and exit");
}

bool encode_stream(std::FILE* fp, std::size_t wrap_cols, std::string_view prog, std::string_view path) {
    // Multiple of 3 close to 64 KiB so full reads align cleanly to 3-byte quanta
    constexpr std::size_t kInChunk = (coreutils::io::kBufferSize / 3) * 3;
    std::array<std::uint8_t, kInChunk> in_buf{};
    std::string out_buf;
    out_buf.reserve((kInChunk / 3) * 4 + 2048);

    std::size_t col = 0;
    auto emit_char = [&](char c) {
        out_buf.push_back(c);
        if (wrap_cols > 0 && ++col == wrap_cols) {
            out_buf.push_back('\n');
            col = 0;
        }
    };

    auto flush_out = [&]() -> bool {
        if (out_buf.empty()) return true;
        auto w = coreutils::io::write_all(stdout, out_buf);
        out_buf.clear();
        if (!w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return false;
        }
        return true;
    };

    std::array<std::uint8_t, 3> carry{};
    std::size_t carry_len = 0;

    while (true) {
        const std::size_t n = std::fread(in_buf.data(), 1, in_buf.size(), fp);
        std::size_t idx = 0;

        // Finish any carry bytes from a short (non-EOF) pipe read
        if (carry_len > 0 && n > 0) {
            while (carry_len < 3 && idx < n) {
                carry[carry_len++] = in_buf[idx++];
            }
            if (carry_len == 3) {
                const std::uint32_t v = (static_cast<std::uint32_t>(carry[0]) << 16) |
                                        (static_cast<std::uint32_t>(carry[1]) << 8) |
                                        static_cast<std::uint32_t>(carry[2]);
                emit_char(kEncodeTable[(v >> 18) & 0x3FU]);
                emit_char(kEncodeTable[(v >> 12) & 0x3FU]);
                emit_char(kEncodeTable[(v >> 6) & 0x3FU]);
                emit_char(kEncodeTable[v & 0x3FU]);
                carry_len = 0;
            }
        }

        while (idx + 3 <= n) {
            const std::uint32_t v = (static_cast<std::uint32_t>(in_buf[idx]) << 16) |
                                    (static_cast<std::uint32_t>(in_buf[idx + 1]) << 8) |
                                    static_cast<std::uint32_t>(in_buf[idx + 2]);
            emit_char(kEncodeTable[(v >> 18) & 0x3FU]);
            emit_char(kEncodeTable[(v >> 12) & 0x3FU]);
            emit_char(kEncodeTable[(v >> 6) & 0x3FU]);
            emit_char(kEncodeTable[v & 0x3FU]);
            idx += 3;
        }

        while (idx < n) {
            carry[carry_len++] = in_buf[idx++];
        }

        if (out_buf.size() >= coreutils::io::kBufferSize) {
            if (!flush_out()) return false;
        }

        if (n < in_buf.size()) {
            if (std::ferror(fp)) {
                (void)flush_out();
                coreutils::error_msg(prog, "{}: {}", path, coreutils::io::errno_message(errno));
                return false;
            }
            break;
        }
    }

    if (carry_len == 1) {
        const std::uint32_t v = static_cast<std::uint32_t>(carry[0]) << 16;
        emit_char(kEncodeTable[(v >> 18) & 0x3FU]);
        emit_char(kEncodeTable[(v >> 12) & 0x3FU]);
        emit_char('=');
        emit_char('=');
    } else if (carry_len == 2) {
        const std::uint32_t v = (static_cast<std::uint32_t>(carry[0]) << 16) |
                                (static_cast<std::uint32_t>(carry[1]) << 8);
        emit_char(kEncodeTable[(v >> 18) & 0x3FU]);
        emit_char(kEncodeTable[(v >> 12) & 0x3FU]);
        emit_char(kEncodeTable[(v >> 6) & 0x3FU]);
        emit_char('=');
    }

    if (wrap_cols > 0 && col > 0) {
        out_buf.push_back('\n');
    }

    return flush_out();
}

bool decode_stream(std::FILE* fp, bool ignore_garbage, std::string_view prog, std::string_view path) {
    std::array<std::uint8_t, coreutils::io::kBufferSize> in_buf{};
    std::vector<std::byte> out_buf;
    out_buf.reserve(coreutils::io::kBufferSize);

    auto flush_out = [&]() -> bool {
        if (out_buf.empty()) return true;
        auto w = coreutils::io::write_all(stdout, out_buf);
        out_buf.clear();
        if (!w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return false;
        }
        return true;
    };

    std::array<std::int8_t, 4> quad{};
    std::size_t qlen = 0;

    auto emit_quad = [&]() -> bool {
        if (quad[0] < 0 || quad[1] < 0) {
            return false; // Cannot have '=' in positions 0 or 1
        }
        if (quad[2] == kDecPad) {
            if (quad[3] != kDecPad) return false;
            const std::uint32_t v = (static_cast<std::uint32_t>(quad[0]) << 18) |
                                    (static_cast<std::uint32_t>(quad[1]) << 12);
            out_buf.push_back(static_cast<std::byte>((v >> 16) & 0xFFU));
            return true;
        }
        if (quad[3] == kDecPad) {
            const std::uint32_t v = (static_cast<std::uint32_t>(quad[0]) << 18) |
                                    (static_cast<std::uint32_t>(quad[1]) << 12) |
                                    (static_cast<std::uint32_t>(quad[2]) << 6);
            out_buf.push_back(static_cast<std::byte>((v >> 16) & 0xFFU));
            out_buf.push_back(static_cast<std::byte>((v >> 8) & 0xFFU));
            return true;
        }
        const std::uint32_t v = (static_cast<std::uint32_t>(quad[0]) << 18) |
                                (static_cast<std::uint32_t>(quad[1]) << 12) |
                                (static_cast<std::uint32_t>(quad[2]) << 6) |
                                static_cast<std::uint32_t>(quad[3]);
        out_buf.push_back(static_cast<std::byte>((v >> 16) & 0xFFU));
        out_buf.push_back(static_cast<std::byte>((v >> 8) & 0xFFU));
        out_buf.push_back(static_cast<std::byte>(v & 0xFFU));
        return true;
    };

    while (true) {
        const std::size_t n = std::fread(in_buf.data(), 1, in_buf.size(), fp);
        for (std::size_t i = 0; i < n; ++i) {
            const std::int8_t val = kDecodeTable[in_buf[i]];
            if (val == kDecNewline) {
                continue;
            }
            if (val == kDecInvalid) {
                if (ignore_garbage) continue;
                (void)flush_out();
                coreutils::error_msg(prog, "invalid input");
                return false;
            }

            quad[qlen++] = val;
            if (qlen == 4) {
                if (!emit_quad()) {
                    (void)flush_out();
                    coreutils::error_msg(prog, "invalid input");
                    return false;
                }
                qlen = 0;
                if (out_buf.size() >= coreutils::io::kBufferSize) {
                    if (!flush_out()) return false;
                }
            }
        }

        if (n < in_buf.size()) {
            if (std::ferror(fp)) {
                (void)flush_out();
                coreutils::error_msg(prog, "{}: {}", path, coreutils::io::errno_message(errno));
                return false;
            }
            break;
        }
    }

    if (qlen != 0) {
        if (qlen == 1) {
            (void)flush_out();
            coreutils::error_msg(prog, "invalid input");
            return false;
        }
        // Unpadded trailing 2 or 3 base64 characters are rejected by GNU base64
        // after flushing decoded prefix bytes (matching GNU coreutils behavior).
        if (quad[0] >= 0 && quad[1] >= 0) {
            if (qlen == 2) {
                const std::uint32_t v = (static_cast<std::uint32_t>(quad[0]) << 18) |
                                        (static_cast<std::uint32_t>(quad[1]) << 12);
                out_buf.push_back(static_cast<std::byte>((v >> 16) & 0xFFU));
            } else if (qlen == 3 && quad[2] >= 0) {
                const std::uint32_t v = (static_cast<std::uint32_t>(quad[0]) << 18) |
                                        (static_cast<std::uint32_t>(quad[1]) << 12) |
                                        (static_cast<std::uint32_t>(quad[2]) << 6);
                out_buf.push_back(static_cast<std::byte>((v >> 16) & 0xFFU));
                out_buf.push_back(static_cast<std::byte>((v >> 8) & 0xFFU));
            }
        }
        (void)flush_out();
        coreutils::error_msg(prog, "invalid input");
        return false;
    }

    return flush_out();
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kUtilName);

    constexpr std::array specs = {
        coreutils::args::OptionSpec{'d', "decode", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'i', "ignore-garbage", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'w', "wrap", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        coreutils::args::OptionSpec{'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, specs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    bool decode = false;
    bool ignore_garbage = false;
    std::size_t wrap_cols = 76;

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kVersion:
                coreutils::print_version(kUtilName);
                return coreutils::exit_code::kSuccess;
            case 'd':
                decode = true;
                break;
            case 'i':
                ignore_garbage = true;
                break;
            case 'w': {
                auto v = coreutils::parse::parse_uint64(*opt.value);
                if (!v) {
                    coreutils::error_msg(prog, "invalid wrap size: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                wrap_cols = static_cast<std::size_t>(*v);
                break;
            }
            default:
                break;
        }
    }

    if (parsed->operands.size() > 1) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[1]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const std::string file = parsed->operands.empty() ? "-" : parsed->operands[0];
    if (file != "-" && coreutils::io::is_directory_path(file)) {
        coreutils::error_msg(prog, "{}: read error: Is a directory", file);
        return coreutils::exit_code::kFailure;
    }

    auto fp = coreutils::io::open_input(file, true);
    if (!fp) {
        coreutils::error_msg(prog, "{}", fp.error());
        return coreutils::exit_code::kFailure;
    }

    const bool ok = decode ? decode_stream(fp->get(), ignore_garbage, prog, file)
                           : encode_stream(fp->get(), wrap_cols, prog, file);

    if (std::fflush(stdout) != 0) {
        coreutils::error_msg(prog, "write error: {}", coreutils::io::errno_message(errno));
        return coreutils::exit_code::kFailure;
    }

    return ok ? coreutils::exit_code::kSuccess : coreutils::exit_code::kFailure;
}
