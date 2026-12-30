// cksum — compute and verify file checksums (POSIX CRC-32 by default).
//
// Key C++26 & design highlights:
// - Uses `coreutils::hash::PosixCrc32` for default POSIX CRC-32 (polynomial
//   0x04C11DB7, MSB-first, length-appended), plus `Md5`, `BsdSum16`, and
//   `SysVSum16` via GNU `-a/--algorithm=TYPE`.
// - Supports `--raw`, `--tag`, `--untagged`, and `-z/--zero`.
// - Streams files in 64 KiB binary chunks (`coreutils::io::kBufferSize`) with
//   cross-platform binary stdio and exact POSIX/GNU filename display rules.

#include "coreutils/args.hpp"
#include "coreutils/hash.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kUtilName = "cksum";

enum OptId : int {
    kHelp = 1000,
    kVersion,
    kRaw,
    kTag,
    kUntagged,
};

enum class Algorithm {
    Crc,
    Bsd,
    SysV,
    Md5,
};

struct CksumOptions {
    Algorithm algo = Algorithm::Crc;
    bool raw = false;
    bool tag = true;       // GNU cksum -a md5 defaults to BSD-style --tag
    bool explicit_tag = false;
    bool zero = false;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Print or verify checksums.");
    std::println("By default use the 32 bit POSIX CRC algorithm.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -a, --algorithm=TYPE  select the digest type to use: crc, bsd, sysv, md5");
    std::println("      --raw             emit a raw binary digest, not hexadecimal");
    std::println("      --tag             create a BSD-style checksum (default for md5)");
    std::println("      --untagged        create a reversed style checksum, without digest type");
    std::println("  -z, --zero            end each output line with NUL, not newline");
    std::println("      --help            display this help and exit");
    std::println("      --version         output version information and exit");
}

template <typename Hasher>
bool hash_stream(std::FILE* fp, Hasher& hasher, std::string_view prog, std::string_view path) {
    std::array<std::uint8_t, coreutils::io::kBufferSize> buf{};
    while (true) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), fp);
        if (n > 0) {
            hasher.update(std::span<const std::uint8_t>(buf.data(), n));
        }
        if (n < buf.size()) {
            if (std::ferror(fp)) {
                coreutils::error_msg(prog, "{}: {}", path, coreutils::io::errno_message(errno));
                return false;
            }
            break;
        }
    }
    return true;
}

bool process_file(std::FILE* fp,
                  std::string_view prog,
                  std::string_view path,
                  bool show_filename,
                  const CksumOptions& opts) {
    const char line_end = opts.zero ? '\0' : '\n';

    switch (opts.algo) {
        case Algorithm::Crc: {
            coreutils::hash::PosixCrc32 crc;
            if (!hash_stream(fp, crc, prog, path)) return false;
            const std::uint32_t sum = crc.finalize();
            if (opts.raw) {
                const std::array<std::byte, 4> bytes = {
                    static_cast<std::byte>((sum >> 24) & 0xFFU),
                    static_cast<std::byte>((sum >> 16) & 0xFFU),
                    static_cast<std::byte>((sum >> 8) & 0xFFU),
                    static_cast<std::byte>(sum & 0xFFU),
                };
                auto w = coreutils::io::write_all(stdout, bytes);
                if (!w) {
                    coreutils::error_msg(prog, "write error: {}", w.error());
                    return false;
                }
                return true;
            }
            const std::string line = show_filename
                                         ? std::format("{} {} {}{}", sum, crc.byte_count(), path, line_end)
                                         : std::format("{} {}{}", sum, crc.byte_count(), line_end);
            auto w = coreutils::io::write_all(stdout, line);
            if (!w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return false;
            }
            return true;
        }
        case Algorithm::Bsd: {
            coreutils::hash::BsdSum16 bsd;
            if (!hash_stream(fp, bsd, prog, path)) return false;
            const std::uint16_t sum = bsd.checksum();
            if (opts.raw) {
                const std::array<std::byte, 2> bytes = {
                    static_cast<std::byte>((sum >> 8) & 0xFFU),
                    static_cast<std::byte>(sum & 0xFFU),
                };
                auto w = coreutils::io::write_all(stdout, bytes);
                if (!w) {
                    coreutils::error_msg(prog, "write error: {}", w.error());
                    return false;
                }
                return true;
            }
            const std::string line = show_filename
                                         ? std::format("{:05d} {:5d} {}{}", sum, bsd.blocks_1024(), path, line_end)
                                         : std::format("{:05d} {:5d}{}", sum, bsd.blocks_1024(), line_end);
            auto w = coreutils::io::write_all(stdout, line);
            if (!w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return false;
            }
            return true;
        }
        case Algorithm::SysV: {
            coreutils::hash::SysVSum16 sysv;
            if (!hash_stream(fp, sysv, prog, path)) return false;
            const std::uint16_t sum = sysv.checksum();
            if (opts.raw) {
                const std::array<std::byte, 2> bytes = {
                    static_cast<std::byte>((sum >> 8) & 0xFFU),
                    static_cast<std::byte>(sum & 0xFFU),
                };
                auto w = coreutils::io::write_all(stdout, bytes);
                if (!w) {
                    coreutils::error_msg(prog, "write error: {}", w.error());
                    return false;
                }
                return true;
            }
            const std::string line = show_filename
                                         ? std::format("{} {} {}{}", sum, sysv.blocks_512(), path, line_end)
                                         : std::format("{} {}{}", sum, sysv.blocks_512(), line_end);
            auto w = coreutils::io::write_all(stdout, line);
            if (!w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return false;
            }
            return true;
        }
        case Algorithm::Md5: {
            coreutils::hash::Md5 md5;
            if (!hash_stream(fp, md5, prog, path)) return false;
            if (opts.raw) {
                const auto digest = md5.finalize();
                auto w = coreutils::io::write_all(stdout, std::as_bytes(std::span(digest)));
                if (!w) {
                    coreutils::error_msg(prog, "write error: {}", w.error());
                    return false;
                }
                return true;
            }
            const std::string hex = md5.finalize_hex();
            const std::string line = opts.tag
                                         ? std::format("MD5 ({}) = {}{}", path, hex, line_end)
                                         : std::format("{}  {}{}", hex, path, line_end);
            auto w = coreutils::io::write_all(stdout, line);
            if (!w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return false;
            }
            return true;
        }
    }
    return false;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kUtilName);

    constexpr std::array specs = {
        coreutils::args::OptionSpec{'a', "algorithm", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'\0', "raw", coreutils::args::ArgRequirement::None, kRaw},
        coreutils::args::OptionSpec{'\0', "tag", coreutils::args::ArgRequirement::None, kTag},
        coreutils::args::OptionSpec{'\0', "untagged", coreutils::args::ArgRequirement::None, kUntagged},
        coreutils::args::OptionSpec{'z', "zero", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        coreutils::args::OptionSpec{'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, specs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    CksumOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kVersion:
                coreutils::print_version(kUtilName);
                return coreutils::exit_code::kSuccess;
            case 'a':
                if (*opt.value == "crc") opts.algo = Algorithm::Crc;
                else if (*opt.value == "bsd") opts.algo = Algorithm::Bsd;
                else if (*opt.value == "sysv") opts.algo = Algorithm::SysV;
                else if (*opt.value == "md5") opts.algo = Algorithm::Md5;
                else {
                    coreutils::error_msg(prog, "invalid argument '{}' for '--algorithm'", *opt.value);
                    coreutils::print_try_help(prog);
                    return coreutils::exit_code::kFailure;
                }
                break;
            case kRaw:
                opts.raw = true;
                break;
            case kTag:
                opts.tag = true;
                opts.explicit_tag = true;
                break;
            case kUntagged:
                opts.tag = false;
                opts.explicit_tag = true;
                break;
            case 'z':
                opts.zero = true;
                break;
            default:
                break;
        }
    }

    const bool had_explicit_operands = !parsed->operands.empty();
    std::vector<std::string> files = std::move(parsed->operands);
    if (files.empty()) {
        files.emplace_back("-");
    }

    if (opts.raw && files.size() > 1) {
        coreutils::error_msg(prog, "the --raw option is not supported with multiple files");
        return coreutils::exit_code::kFailure;
    }

    int status = coreutils::exit_code::kSuccess;
    for (const auto& file : files) {
        if (file != "-" && coreutils::io::is_directory_path(file)) {
            coreutils::error_msg(prog, "{}: Is a directory", file);
            status = coreutils::exit_code::kFailure;
            continue;
        }

        auto fp = coreutils::io::open_input(file, true);
        if (!fp) {
            coreutils::error_msg(prog, "{}", fp.error());
            status = coreutils::exit_code::kFailure;
            continue;
        }

        const bool show_name = (opts.algo == Algorithm::Md5) ? true : had_explicit_operands;
        if (!process_file(fp->get(), prog, file, show_name, opts)) {
            status = coreutils::exit_code::kFailure;
        }
    }

    if (std::fflush(stdout) != 0) {
        coreutils::error_msg(prog, "write error: {}", coreutils::io::errno_message(errno));
        return coreutils::exit_code::kFailure;
    }

    return status;
}
