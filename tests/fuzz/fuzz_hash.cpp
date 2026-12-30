// LibFuzzer target for coreutils::hash (MD5, SHA-1, SHA-256, SHA-512, BLAKE2b, CRC-32)
#include "coreutils/hash.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::span<const std::uint8_t> sp(data, size);

    // Split input into 2 chunks to exercise streaming boundary buffering
    const std::size_t mid = size / 2;
    const auto part1 = sp.subspan(0, mid);
    const auto part2 = sp.subspan(mid);

    {
        coreutils::hash::Md5 h;
        h.update(part1);
        h.update(part2);
        (void)h.finalize();
    }
    {
        coreutils::hash::Sha1 h;
        h.update(part1);
        h.update(part2);
        (void)h.finalize();
    }
    {
        coreutils::hash::Sha256 h;
        h.update(part1);
        h.update(part2);
        (void)h.finalize();
    }
    {
        coreutils::hash::Sha512 h;
        h.update(part1);
        h.update(part2);
        (void)h.finalize();
    }
    {
        const std::size_t out_len = (size > 0) ? ((data[0] % 64) + 1) : 64;
        coreutils::hash::Blake2b h(out_len);
        h.update(part1);
        h.update(part2);
        (void)h.finalize();
    }
    {
        coreutils::hash::PosixCrc32 crc;
        crc.update(part1);
        crc.update(part2);
        (void)crc.finalize();
    }
    return 0;
}
