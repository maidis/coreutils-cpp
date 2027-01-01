// sum — checksum and count the blocks in a file (BSD -r and SysV -s).
// C++26 showcase: constexpr std::rotr (<bit>), compile-time static_assert verification, std::span.

#include <array>
#include <bit>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

class Checksum {
public:
    constexpr explicit Checksum(bool sysv) noexcept : sysv_(sysv) {}

    constexpr void update(std::span<const char> data) noexcept {
        bytes_ += data.size();
        for (char ch : data) {
            const auto b = static_cast<unsigned char>(ch);
            if (sysv_) {
                acc_ += b;
            } else {
                const auto r = std::rotr(static_cast<std::uint16_t>(acc_), 1);
                acc_ = static_cast<std::uint16_t>(r + b);
            }
        }
    }

    [[nodiscard]] constexpr std::pair<std::uint16_t, std::uint64_t> finish() const noexcept {
        if (sysv_) {
            std::uint32_t r = (acc_ & 0xFFFFU) + (acc_ >> 16);
            r = (r & 0xFFFFU) + (r >> 16);
            return {static_cast<std::uint16_t>(r), (bytes_ + 511ULL) / 512ULL};
        }
        return {static_cast<std::uint16_t>(acc_), (bytes_ + 1023ULL) / 1024ULL};
    }

private:
    bool sysv_;
    std::uint32_t acc_ = 0;
    std::uint64_t bytes_ = 0;
};

constexpr std::pair<std::uint16_t, std::uint64_t> checksum_of(std::string_view sv, bool sysv) noexcept {
    Checksum c(sysv);
    c.update(sv);
    return c.finish();
}

static_assert(checksum_of("", false) == std::pair<std::uint16_t, std::uint64_t>{0U, 0ULL});
static_assert(checksum_of("hello\n", true) == std::pair<std::uint16_t, std::uint64_t>{542U, 1ULL});

std::pair<std::uint16_t, std::uint64_t> checksum_stream(std::istream& in, bool sysv) {
    Checksum c(sysv);
    std::array<char, 65536> buf{};
    while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
        c.update(std::span(buf).first(static_cast<std::size_t>(in.gcount())));
    }
    return c.finish();
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    bool sysv = false;
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: sum [-r | -s] [FILE]...\nPrint BSD (-r) or SysV (-s) 16-bit checksum and block count.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("sum (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg == "-r") { sysv = false; continue; }
        if (!opts_done && (arg == "-s" || arg == "--sysv")) { sysv = true; continue; }
        files.push_back(arg);
    }

    const bool implicit_stdin = files.empty();
    if (implicit_stdin) files.push_back("-");

    int status = 0;
    for (std::string_view path : files) {
        std::ifstream fin;
        std::istream* in = &std::cin;
        if (path != "-") {
            std::error_code ec;
            if (std::filesystem::is_directory(path, ec)) {
                std::println(stderr, "sum: {}: Is a directory", path);
                status = 1;
                continue;
            }
            fin.open(std::string(path), std::ios::binary);
            if (!fin) { std::println(stderr, "sum: {}: No such file", path); status = 1; continue; }
            in = &fin;
        }
        const auto [sum, blocks] = checksum_stream(*in, sysv);
        if (in->bad()) { std::println(stderr, "sum: {}: read error", path); status = 1; continue; }
        const bool show_name = !implicit_stdin && (files.size() > 1 || sysv);
        if (sysv) {
            if (show_name) std::println("{} {} {}", sum, blocks, path);
            else std::println("{} {}", sum, blocks);
        } else {
            if (show_name) std::println("{:05} {:5} {}", sum, blocks, path);
            else std::println("{:05} {:5}", sum, blocks);
        }
    }
    return status;
}
