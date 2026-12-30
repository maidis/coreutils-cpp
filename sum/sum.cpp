// sum — checksum and count the blocks in a file.
//
// Key C++26 & design highlights:
// - Uses `coreutils::hash::BsdSum16` (`-r`, default: 16-bit rotating checksum
//   with 1024-byte blocks formatted as `{:05d} {:5d}`) and
//   `coreutils::hash::SysVSum16` (`-s/--sysv`: 16-bit folded sum with 512-byte
//   blocks formatted as `{} {}`).
// - High-throughput 64 KiB binary streaming via `coreutils::io` with exact
//   GNU filename printing semantics (BSD prints filename when >1 files given;
//   SysV prints filename whenever any file operand is given).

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

constexpr std::string_view kUtilName = "sum";

enum OptId : int {
    kHelp = 1000,
    kVersion,
};

enum class SumAlgorithm {
    Bsd,   // -r (default)
    SysV,  // -s, --sysv
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Print checksum and block counts for each FILE.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -r              use BSD sum algorithm (the default), use 1K blocks");
    std::println("  -s, --sysv      use System V sum algorithm, use 512 bytes blocks");
    std::println("      --help      display this help and exit");
    std::println("      --version   output version information and exit");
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

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kUtilName);

    constexpr std::array specs = {
        coreutils::args::OptionSpec{'r', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'s', "sysv", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        coreutils::args::OptionSpec{'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, specs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    SumAlgorithm algo = SumAlgorithm::Bsd;
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kVersion:
                coreutils::print_version(kUtilName);
                return coreutils::exit_code::kSuccess;
            case 'r':
                algo = SumAlgorithm::Bsd;
                break;
            case 's':
                algo = SumAlgorithm::SysV;
                break;
            default:
                break;
        }
    }

    const std::size_t explicit_count = parsed->operands.size();
    std::vector<std::string> files = std::move(parsed->operands);
    if (files.empty()) {
        files.emplace_back("-");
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

        std::string line;
        if (algo == SumAlgorithm::Bsd) {
            coreutils::hash::BsdSum16 bsd;
            if (!hash_stream(fp->get(), bsd, prog, file)) {
                status = coreutils::exit_code::kFailure;
                continue;
            }
            if (explicit_count > 1) {
                line = std::format("{:05d} {:5d} {}\n", bsd.checksum(), bsd.blocks_1024(), file);
            } else {
                line = std::format("{:05d} {:5d}\n", bsd.checksum(), bsd.blocks_1024());
            }
        } else {
            coreutils::hash::SysVSum16 sysv;
            if (!hash_stream(fp->get(), sysv, prog, file)) {
                status = coreutils::exit_code::kFailure;
                continue;
            }
            if (explicit_count > 0) {
                line = std::format("{} {} {}\n", sysv.checksum(), sysv.blocks_512(), file);
            } else {
                line = std::format("{} {}\n", sysv.checksum(), sysv.blocks_512());
            }
        }

        auto w = coreutils::io::write_all(stdout, line);
        if (!w) {
            coreutils::error_msg(prog, "write error: {}", w.error());
            return coreutils::exit_code::kFailure;
        }
    }

    if (std::fflush(stdout) != 0) {
        coreutils::error_msg(prog, "write error: {}", coreutils::io::errno_message(errno));
        return coreutils::exit_code::kFailure;
    }

    return status;
}
