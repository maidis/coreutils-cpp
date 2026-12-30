// sha512sum — compute and check SHA512 (512-bit) message digests (FIPS 180-4).
#include "coreutils/digest_cli.hpp"
#include "coreutils/hash.hpp"
#include "coreutils/io.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>

int main(int argc, char* argv[]) {
    const coreutils::digest_cli::AlgorithmSpec spec{
        .util_name = "sha512sum",
        .algo_tag = "SHA512",
        .default_bits = 512,
        .variable_length = false,
        .hash_stream = [](std::FILE* fp, std::size_t) -> std::expected<std::string, std::string> {
            coreutils::hash::Sha512 hasher(/*is_384=*/false);
            std::array<std::uint8_t, coreutils::io::kBufferSize> buf{};
            while (true) {
                const std::size_t n = std::fread(buf.data(), 1, buf.size(), fp);
                if (n > 0) hasher.update(std::span<const std::uint8_t>(buf.data(), n));
                if (n < buf.size()) {
                    if (std::ferror(fp)) return std::unexpected(coreutils::io::errno_message(errno));
                    break;
                }
            }
            return hasher.finalize_hex();
        },
    };
    return coreutils::digest_cli::run_digest_utility(argc, argv, spec);
}
