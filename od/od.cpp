// od — dump files in octal, hexadecimal, decimal, or character formats.
// C++26 showcase: std::format, std::from_chars, std::span, binary streaming.

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <format>
#include <fstream>
#include <iostream>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum class AddrBase { Octal, Hex, Dec, None };
enum class DataFmt { Octal, Hex, Dec, Unsigned, Char };

void print_addr(std::uint64_t offset, AddrBase base) {
    switch (base) {
        case AddrBase::Octal: std::print("{:07o}", offset); break;
        case AddrBase::Hex:   std::print("{:06x}", offset); break;
        case AddrBase::Dec:   std::print("{:07d}", offset); break;
        case AddrBase::None:  break;
    }
}

std::string format_byte(unsigned char b, DataFmt fmt) {
    switch (fmt) {
        case DataFmt::Octal:    return std::format(" {:03o}", b);
        case DataFmt::Hex:      return std::format(" {:02x}", b);
        case DataFmt::Dec:      return std::format(" {:4d}", static_cast<int>(static_cast<signed char>(b)));
        case DataFmt::Unsigned: return std::format(" {:3d}", b);
        case DataFmt::Char:
            if (b == '\n') return "  \\n";
            if (b == '\t') return "  \\t";
            if (b == '\r') return "  \\r";
            if (b == '\0') return "  \\0";
            if (b >= 0x20 && b < 0x7F) return std::format("   {}", static_cast<char>(b));
            return std::format(" {:03o}", b);
    }
    return {};
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    AddrBase addr_base = AddrBase::Octal;
    DataFmt data_fmt = DataFmt::Hex;
    std::uint64_t skip = 0;
    std::optional<std::uint64_t> max_bytes;
    std::size_t width = 16;
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: od [-A d|o|x|n] [-t x1|o1|d1|u1|c] [-j SKIP] [-N BYTES] [FILE]...");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("od (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg.starts_with("-A")) {
            const std::string_view v = (arg.size() > 2) ? arg.substr(2) : (i + 1 < args.size() ? std::string_view(args[++i]) : "");
            if (v == "o") addr_base = AddrBase::Octal;
            else if (v == "x") addr_base = AddrBase::Hex;
            else if (v == "d") addr_base = AddrBase::Dec;
            else if (v == "n") addr_base = AddrBase::None;
            else { std::println(stderr, "od: invalid address radix '{}'", v); return 1; }
            continue;
        }
        if (!opts_done && arg.starts_with("-t")) {
            const std::string_view v = (arg.size() > 2) ? arg.substr(2) : (i + 1 < args.size() ? std::string_view(args[++i]) : "");
            if (v.starts_with('x')) data_fmt = DataFmt::Hex;
            else if (v.starts_with('o')) data_fmt = DataFmt::Octal;
            else if (v.starts_with('d')) data_fmt = DataFmt::Dec;
            else if (v.starts_with('u')) data_fmt = DataFmt::Unsigned;
            else if (v.starts_with('c')) data_fmt = DataFmt::Char;
            else { std::println(stderr, "od: invalid type '{}'", v); return 1; }
            continue;
        }
        if (!opts_done && (arg == "-j" || arg == "-N") && i + 1 < args.size()) {
            const std::string_view v(args[++i]);
            std::uint64_t n = 0;
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), n);
            if (ec != std::errc{} || ptr != v.data() + v.size()) { std::println(stderr, "od: invalid count '{}'", v); return 1; }
            if (arg == "-j") skip = n;
            else max_bytes = n;
            continue;
        }
        if (!opts_done && arg.size() > 1 && arg[0] == '-') { std::println(stderr, "od: unrecognized option '{}'", arg); return 1; }
        files.push_back(arg);
    }
    if (files.empty()) files.push_back("-");

    std::vector<unsigned char> data;
    for (std::string_view path : files) {
        std::ifstream fin;
        std::istream* in = &std::cin;
        if (path != "-") {
            fin.open(std::string(path), std::ios::binary);
            if (!fin) { std::println(stderr, "od: {}: No such file", path); return 1; }
            in = &fin;
        }
        char buf[4096];
        while (in->read(buf, sizeof(buf)) || in->gcount() > 0) {
            const auto n = static_cast<std::size_t>(in->gcount());
            for (std::size_t k = 0; k < n; ++k) data.push_back(static_cast<unsigned char>(buf[k]));
        }
    }

    const std::size_t begin = static_cast<std::size_t>(std::min<std::uint64_t>(skip, data.size()));
    const std::size_t end = max_bytes
        ? static_cast<std::size_t>(std::min<std::uint64_t>(begin + *max_bytes, data.size()))
        : data.size();

    for (std::size_t off = begin; off < end; off += width) {
        print_addr(off, addr_base);
        const std::size_t row_end = std::min(off + width, end);
        for (std::size_t k = off; k < row_end; ++k) std::print("{}", format_byte(data[k], data_fmt));
        std::println("");
    }
    if (addr_base != AddrBase::None) {
        print_addr(end, addr_base);
        std::println("");
    }
    return 0;
}
