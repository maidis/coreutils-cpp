// od — dump files in octal and other formats.
//
// Key C++26 & design highlights:
// - Supports `-A/--address-radix=d|o|x|n`, `-j/--skip-bytes`, `-N/--read-bytes`,
//   `-S/--strings[=BYTES]`, `-t/--format=TYPE` (a, c, d/o/u/x[1|2|4|8|C|S|I|L],
//   f[F|D|L], optional trailing `z`), `-v/--output-duplicates`, `-w/--width[=BYTES]`,
//   and all traditional short format flags (`-a -b -c -d -f -i -l -o -s -x`).
// - Seamless multi-file byte stream (`ConcatReader`) with seek-accelerated
//   `-j` skipping on regular files and strict `-N` byte limiting.
// - Type-safe decoding via `std::memcpy` (strict-aliasing safe across all
//   platforms) and `std::numeric::lcm` column alignment for multi-format dumps.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <expected>
#include <format>
#include <limits>
#include <numeric>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kUtilName = "od";

enum OptId : int {
    kHelp = 1000,
    kVersion,
};

enum class AddressRadix {
    Octal,
    Decimal,
    Hex,
    None,
};

enum class FormatKind {
    NamedChar,     // a
    PrintableChar, // c
    SignedDec,     // d
    Octal,         // o
    UnsignedDec,   // u
    Hex,           // x
    Float,         // f
};

struct FormatSpec {
    FormatKind kind = FormatKind::Octal;
    std::size_t size = 2;          // bytes per item
    bool show_printable = false;   // 'z' suffix
    std::size_t base_width = 6;    // printed width without leading space
    std::size_t slot_width = 7;    // aligned width per item (including leading space)
};

struct OdOptions {
    AddressRadix addr_radix = AddressRadix::Octal;
    std::uint64_t skip_bytes = 0;
    std::optional<std::uint64_t> read_bytes = std::nullopt;
    std::optional<std::uint64_t> strings_min_len = std::nullopt;
    bool output_duplicates = false;
    std::optional<std::size_t> width = std::nullopt;
    std::vector<FormatSpec> formats;
};

constexpr std::array<std::string_view, 33> kNamedAsciiLow = {
    "nul", "soh", "stx", "etx", "eot", "enq", "ack", "bel",
    "bs",  "ht",  "nl",  "vt",  "ff",  "cr",  "so",  "si",
    "dle", "dc1", "dc2", "dc3", "dc4", "nak", "syn", "etb",
    "can", "em",  "sub", "esc", "fs",  "gs",  "rs",  "us",
    "sp",
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Write an unambiguous representation, octal bytes by default,");
    std::println("of FILE to standard output.  With more than one FILE argument,");
    std::println("concatenate them in the listed order to form the input.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -A, --address-radix=RADIX   output format for file offsets; RADIX is one");
    std::println("                                of [doxn], for Decimal, Octal, Hex or None");
    std::println("  -j, --skip-bytes=BYTES      skip BYTES input bytes first");
    std::println("  -N, --read-bytes=BYTES      limit dump to BYTES input bytes");
    std::println("  -S, --strings[=BYTES]       output strings of at least BYTES graphic chars;");
    std::println("                                3 is implied when BYTES is not specified");
    std::println("  -t, --format=TYPE           select output format or formats");
    std::println("  -v, --output-duplicates     do not use * to mark line suppression");
    std::println("  -w, --width[=BYTES]         output BYTES bytes per output line;");
    std::println("                                32 is implied when BYTES is not specified");
    std::println("  -a                          same as -t a");
    std::println("  -b                          same as -t o1");
    std::println("  -c                          same as -t c");
    std::println("  -d                          same as -t u2");
    std::println("  -f                          same as -t fF");
    std::println("  -i                          same as -t dI");
    std::println("  -l                          same as -t dL");
    std::println("  -o                          same as -t o2");
    std::println("  -s                          same as -t d2");
    std::println("  -x                          same as -t x2");
    std::println("      --help                  display this help and exit");
    std::println("      --version               output version information and exit");
}

// Parse an od byte count supporting 0x hex, 0 octal, decimal, and GNU suffixes.
std::expected<std::uint64_t, std::string> parse_od_bytes(std::string_view s) {
    if (s.empty()) return std::unexpected("empty byte count");

    int base = 10;
    std::string_view body = s;
    if (body.size() >= 2 && body[0] == '0' && (body[1] == 'x' || body[1] == 'X')) {
        base = 16;
        body.remove_prefix(2);
    } else if (body.size() >= 2 && body[0] == '0' && std::isdigit(static_cast<unsigned char>(body[1]))) {
        base = 8;
    }

    auto is_digit_in_base = [base](char c) -> bool {
        if (base == 8) return c >= '0' && c <= '7';
        if (base == 10) return c >= '0' && c <= '9';
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    };

    std::size_t idx = 0;
    while (idx < body.size() && is_digit_in_base(body[idx])) {
        ++idx;
    }
    if (idx == 0) {
        return std::unexpected(std::format("invalid byte count: '{}'", s));
    }

    auto num = coreutils::parse::parse_uint64(body.substr(0, idx), base);
    if (!num) {
        return std::unexpected(std::format("invalid byte count: '{}'", s));
    }

    const std::string_view suffix = body.substr(idx);
    if (suffix.empty()) return *num;

    // Reuse parse_size multiplier logic via "1" + suffix
    std::string unit_str = "1";
    unit_str.append(suffix);
    auto mult = coreutils::parse::parse_size(unit_str);
    if (!mult) {
        return std::unexpected(std::format("invalid suffix in byte count: '{}'", s));
    }
    if (*num > std::numeric_limits<std::uint64_t>::max() / *mult) {
        return std::unexpected(std::format("byte count overflow: '{}'", s));
    }
    return *num * *mult;
}

std::size_t default_base_width(FormatKind kind, std::size_t size) noexcept {
    switch (kind) {
        case FormatKind::NamedChar:
        case FormatKind::PrintableChar:
            return 3;
        case FormatKind::SignedDec:
            if (size == 1) return 4;
            if (size == 2) return 6;
            if (size == 4) return 11;
            return 20;
        case FormatKind::UnsignedDec:
            if (size == 1) return 3;
            if (size == 2) return 5;
            if (size == 4) return 10;
            return 20;
        case FormatKind::Octal:
            if (size == 1) return 3;
            if (size == 2) return 6;
            if (size == 4) return 11;
            return 22;
        case FormatKind::Hex:
            return size * 2;
        case FormatKind::Float:
            if (size == sizeof(float)) return 15;
            if (size == sizeof(double)) return 24;
            return 30;
    }
    return 4;
}

std::expected<void, std::string> parse_format_string(std::string_view spec_str, std::vector<FormatSpec>& out) {
    if (spec_str.empty()) {
        return std::unexpected("invalid type string ''");
    }

    std::size_t i = 0;
    while (i < spec_str.size()) {
        const char ch = spec_str[i++];
        FormatSpec fs{};

        switch (ch) {
            case 'a':
                fs.kind = FormatKind::NamedChar;
                fs.size = 1;
                break;
            case 'c':
                fs.kind = FormatKind::PrintableChar;
                fs.size = 1;
                break;
            case 'd':
            case 'o':
            case 'u':
            case 'x': {
                if (ch == 'd') fs.kind = FormatKind::SignedDec;
                else if (ch == 'o') fs.kind = FormatKind::Octal;
                else if (ch == 'u') fs.kind = FormatKind::UnsignedDec;
                else fs.kind = FormatKind::Hex;

                fs.size = sizeof(int);
                if (i < spec_str.size()) {
                    const char sz_c = spec_str[i];
                    if (sz_c == 'C') { fs.size = sizeof(char); ++i; }
                    else if (sz_c == 'S') { fs.size = sizeof(short); ++i; }
                    else if (sz_c == 'I') { fs.size = sizeof(int); ++i; }
                    else if (sz_c == 'L') { fs.size = sizeof(long); ++i; }
                    else if (std::isdigit(static_cast<unsigned char>(sz_c))) {
                        std::size_t end = i;
                        while (end < spec_str.size() && std::isdigit(static_cast<unsigned char>(spec_str[end]))) {
                            ++end;
                        }
                        auto parsed_sz = coreutils::parse::parse_uint64(spec_str.substr(i, end - i));
                        if (!parsed_sz || (*parsed_sz != 1 && *parsed_sz != 2 && *parsed_sz != 4 && *parsed_sz != 8)) {
                            return std::unexpected(std::format("invalid type string '{}': unsupported integer size", spec_str));
                        }
                        fs.size = static_cast<std::size_t>(*parsed_sz);
                        i = end;
                    }
                }
                break;
            }
            case 'f': {
                fs.kind = FormatKind::Float;
                fs.size = sizeof(double);
                if (i < spec_str.size()) {
                    const char sz_c = spec_str[i];
                    if (sz_c == 'F') { fs.size = sizeof(float); ++i; }
                    else if (sz_c == 'D') { fs.size = sizeof(double); ++i; }
                    else if (sz_c == 'L') { fs.size = sizeof(long double); ++i; }
                    else if (std::isdigit(static_cast<unsigned char>(sz_c))) {
                        std::size_t end = i;
                        while (end < spec_str.size() && std::isdigit(static_cast<unsigned char>(spec_str[end]))) {
                            ++end;
                        }
                        auto parsed_sz = coreutils::parse::parse_uint64(spec_str.substr(i, end - i));
                        if (!parsed_sz || (*parsed_sz != sizeof(float) && *parsed_sz != sizeof(double) && *parsed_sz != sizeof(long double))) {
                            return std::unexpected(std::format("invalid type string '{}': unsupported float size", spec_str));
                        }
                        fs.size = static_cast<std::size_t>(*parsed_sz);
                        i = end;
                    }
                }
                break;
            }
            default:
                return std::unexpected(std::format("invalid type string '{}'", spec_str));
        }

        if (i < spec_str.size() && spec_str[i] == 'z') {
            fs.show_printable = true;
            ++i;
        }

        fs.base_width = default_base_width(fs.kind, fs.size);
        fs.slot_width = fs.base_width + 1;
        out.push_back(fs);
    }

    return {};
}

class ConcatReader {
public:
    ConcatReader(std::vector<std::string> files,
                 std::optional<std::uint64_t> limit,
                 std::string_view prog)
        : files_(std::move(files)), limit_(limit), prog_(prog) {}

    [[nodiscard]] bool had_error() const noexcept { return had_error_; }

    bool skip(std::uint64_t bytes) {
        std::uint64_t rem = bytes;
        std::array<std::uint8_t, coreutils::io::kBufferSize> scratch{};

        while (rem > 0) {
            if (!ensure_open()) {
                return false; // Reached EOF before skipping all requested bytes
            }

            // Try seeking forward on regular files
            if (auto file_rem = try_remaining_seekable(cur_fp_.get())) {
                if (rem >= *file_rem) {
                    rem -= *file_rem;
                    close_current();
                    continue;
                }
                if (seek_rel(cur_fp_.get(), rem)) {
                    return true;
                }
            }

            const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(rem, scratch.size()));
            const std::size_t got = std::fread(scratch.data(), 1, want, cur_fp_.get());
            rem -= got;
            if (got < want) {
                if (std::ferror(cur_fp_.get())) {
                    coreutils::error_msg(prog_, "{}: {}", cur_path_, coreutils::io::errno_message(errno));
                    had_error_ = true;
                }
                close_current();
            }
        }
        return true;
    }

    std::size_t read(std::uint8_t* dst, std::size_t max_bytes) {
        if (limit_) {
            if (total_read_ >= *limit_) return 0;
            const std::uint64_t allowed = *limit_ - total_read_;
            if (max_bytes > allowed) max_bytes = static_cast<std::size_t>(allowed);
        }

        std::size_t filled = 0;
        while (filled < max_bytes) {
            if (!ensure_open()) break;
            const std::size_t got = std::fread(dst + filled, 1, max_bytes - filled, cur_fp_.get());
            filled += got;
            total_read_ += got;
            if (filled < max_bytes) {
                if (std::ferror(cur_fp_.get())) {
                    coreutils::error_msg(prog_, "{}: {}", cur_path_, coreutils::io::errno_message(errno));
                    had_error_ = true;
                }
                close_current();
            }
        }
        return filled;
    }

private:
    static std::optional<std::uint64_t> try_remaining_seekable(std::FILE* fp) noexcept {
#if defined(_WIN32)
        const __int64 cur = _ftelli64(fp);
        if (cur < 0) return std::nullopt;
        if (_fseeki64(fp, 0, SEEK_END) != 0) return std::nullopt;
        const __int64 end = _ftelli64(fp);
        if (end < 0 || _fseeki64(fp, cur, SEEK_SET) != 0) return std::nullopt;
        return end >= cur ? static_cast<std::uint64_t>(end - cur) : 0ULL;
#else
        const off_t cur = ftello(fp);
        if (cur < 0) return std::nullopt;
        if (fseeko(fp, 0, SEEK_END) != 0) return std::nullopt;
        const off_t end = ftello(fp);
        if (end < 0 || fseeko(fp, cur, SEEK_SET) != 0) return std::nullopt;
        return end >= cur ? static_cast<std::uint64_t>(end - cur) : 0ULL;
#endif
    }

    static bool seek_rel(std::FILE* fp, std::uint64_t delta) noexcept {
#if defined(_WIN32)
        return _fseeki64(fp, static_cast<__int64>(delta), SEEK_CUR) == 0;
#else
        return fseeko(fp, static_cast<off_t>(delta), SEEK_CUR) == 0;
#endif
    }

    void close_current() noexcept {
        cur_fp_.reset();
    }

    bool ensure_open() {
        while (!cur_fp_ && next_index_ < files_.size()) {
            const std::string& path = files_[next_index_++];
            if (path != "-" && coreutils::io::is_directory_path(path)) {
                coreutils::error_msg(prog_, "{}: read error: Is a directory", path);
                had_error_ = true;
                continue;
            }
            auto fp = coreutils::io::open_input(path, true);
            if (!fp) {
                coreutils::error_msg(prog_, "{}", fp.error());
                had_error_ = true;
                continue;
            }
            cur_fp_ = std::move(*fp);
            cur_path_ = path;
            return true;
        }
        return static_cast<bool>(cur_fp_);
    }

    std::vector<std::string> files_;
    std::size_t next_index_ = 0;
    coreutils::io::UniqueFile cur_fp_{nullptr, coreutils::io::FileCloser{false}};
    std::string cur_path_;
    std::optional<std::uint64_t> limit_;
    std::uint64_t total_read_ = 0;
    std::string_view prog_;
    bool had_error_ = false;
};

std::string format_address(std::uint64_t addr, AddressRadix radix) {
    switch (radix) {
        case AddressRadix::Octal:
            return std::format("{:07o}", addr);
        case AddressRadix::Decimal:
            return std::format("{:07d}", addr);
        case AddressRadix::Hex:
            return std::format("{:06x}", addr);
        case AddressRadix::None:
            return {};
    }
    return {};
}

std::string format_item(const FormatSpec& spec, const std::uint8_t* ptr) {
    switch (spec.kind) {
        case FormatKind::NamedChar: {
            const std::uint8_t v = static_cast<std::uint8_t>(ptr[0] & 0x7FU);
            if (v <= 32) return std::string(kNamedAsciiLow[v]);
            if (v == 127) return "del";
            return std::string(1, static_cast<char>(v));
        }
        case FormatKind::PrintableChar: {
            const std::uint8_t v = ptr[0];
            switch (v) {
                case '\0': return "\\0";
                case '\a': return "\\a";
                case '\b': return "\\b";
                case '\f': return "\\f";
                case '\n': return "\\n";
                case '\r': return "\\r";
                case '\t': return "\\t";
                case '\v': return "\\v";
                default:
                    if (v >= 0x20 && v <= 0x7E) {
                        return std::string(1, static_cast<char>(v));
                    }
                    return std::format("{:03o}", v);
            }
        }
        case FormatKind::SignedDec: {
            std::int64_t v = 0;
            if (spec.size == 1) { std::int8_t t{}; std::memcpy(&t, ptr, 1); v = t; }
            else if (spec.size == 2) { std::int16_t t{}; std::memcpy(&t, ptr, 2); v = t; }
            else if (spec.size == 4) { std::int32_t t{}; std::memcpy(&t, ptr, 4); v = t; }
            else { std::memcpy(&v, ptr, 8); }
            return std::format("{}", v);
        }
        case FormatKind::UnsignedDec:
        case FormatKind::Octal:
        case FormatKind::Hex: {
            std::uint64_t v = 0;
            if (spec.size == 1) { std::uint8_t t{}; std::memcpy(&t, ptr, 1); v = t; }
            else if (spec.size == 2) { std::uint16_t t{}; std::memcpy(&t, ptr, 2); v = t; }
            else if (spec.size == 4) { std::uint32_t t{}; std::memcpy(&t, ptr, 4); v = t; }
            else { std::memcpy(&v, ptr, 8); }

            if (spec.kind == FormatKind::UnsignedDec) {
                return std::format("{}", v);
            }
            if (spec.kind == FormatKind::Octal) {
                return std::format("{:0{}o}", v, spec.base_width);
            }
            return std::format("{:0{}x}", v, spec.base_width);
        }
        case FormatKind::Float: {
            if (spec.size == sizeof(float)) {
                float v = 0.0f;
                std::memcpy(&v, ptr, sizeof(float));
                return std::format("{:.7g}", v);
            }
            if (spec.size == sizeof(double)) {
                double v = 0.0;
                std::memcpy(&v, ptr, sizeof(double));
                return std::format("{:.15g}", v);
            }
            long double v = 0.0L;
            std::memcpy(&v, ptr, sizeof(long double));
            return std::format("{:.19Lg}", v);
        }
    }
    return {};
}

bool run_strings_mode(ConcatReader& reader, const OdOptions& opts, std::string_view prog) {
    const std::uint64_t min_len = *opts.strings_min_len;
    std::array<std::uint8_t, coreutils::io::kBufferSize> buf{};
    std::string current;
    std::uint64_t offset = opts.skip_bytes;
    std::uint64_t str_start = offset;
    std::string out_buf;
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

    while (true) {
        const std::size_t n = reader.read(buf.data(), buf.size());
        if (n == 0) break;
        for (std::size_t i = 0; i < n; ++i) {
            const std::uint8_t b = buf[i];
            if (b >= 0x20 && b <= 0x7E) {
                if (current.empty()) str_start = offset;
                current.push_back(static_cast<char>(b));
            } else if (b == 0) {
                if (current.size() >= min_len) {
                    if (opts.addr_radix != AddressRadix::None) {
                        out_buf.append(format_address(str_start, opts.addr_radix));
                        out_buf.push_back(' ');
                    }
                    out_buf.append(current);
                    out_buf.push_back('\n');
                    if (out_buf.size() >= coreutils::io::kBufferSize) {
                        if (!flush_out()) return false;
                    }
                }
                current.clear();
            } else {
                current.clear();
            }
            ++offset;
        }
    }

    return flush_out();
}

bool run_dump_mode(ConcatReader& reader, OdOptions& opts, std::string_view prog) {
    if (opts.formats.empty()) {
        (void)parse_format_string("o2", opts.formats);
    }

    // Compute LCM of item sizes and align column widths across multiple formats
    std::size_t lcm_size = 1;
    for (const auto& fs : opts.formats) {
        lcm_size = std::lcm(lcm_size, fs.size);
    }

    std::size_t bytes_per_line = opts.width.value_or(16);
    if (bytes_per_line == 0) bytes_per_line = 16;
    if (bytes_per_line % lcm_size != 0) {
        bytes_per_line = ((bytes_per_line + lcm_size - 1) / lcm_size) * lcm_size;
    }

    if (opts.formats.size() > 1) {
        std::size_t max_lcm_width = 0;
        for (const auto& fs : opts.formats) {
            const std::size_t items_per_lcm = lcm_size / fs.size;
            const std::size_t w = items_per_lcm * (fs.base_width + 1);
            max_lcm_width = std::max(max_lcm_width, w);
        }
        for (auto& fs : opts.formats) {
            const std::size_t items_per_lcm = lcm_size / fs.size;
            fs.slot_width = (max_lcm_width + items_per_lcm - 1) / items_per_lcm;
        }
    }

    std::vector<std::uint8_t> cur_block(bytes_per_line, 0);
    std::vector<std::uint8_t> prev_block;
    bool have_prev = false;
    bool suppressed_dup = false;

    std::uint64_t offset = opts.skip_bytes;
    std::string out_buf;
    out_buf.reserve(coreutils::io::kBufferSize + 1024);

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

    while (true) {
        std::fill(cur_block.begin(), cur_block.end(), std::uint8_t{0});
        const std::size_t n = reader.read(cur_block.data(), bytes_per_line);
        if (n == 0) break;

        if (!opts.output_duplicates && have_prev && n == prev_block.size() &&
            std::memcmp(cur_block.data(), prev_block.data(), n) == 0) {
            if (!suppressed_dup) {
                out_buf.append("*\n");
                suppressed_dup = true;
            }
            offset += n;
            continue;
        }

        suppressed_dup = false;
        prev_block.assign(cur_block.begin(), cur_block.begin() + static_cast<std::ptrdiff_t>(n));
        have_prev = true;

        const std::string addr_str = format_address(offset, opts.addr_radix);
        const std::string blank_addr(addr_str.size(), ' ');

        for (std::size_t f_idx = 0; f_idx < opts.formats.size(); ++f_idx) {
            const auto& spec = opts.formats[f_idx];
            if (opts.addr_radix != AddressRadix::None) {
                out_buf.append(f_idx == 0 ? addr_str : blank_addr);
            }

            const std::size_t total_slots = bytes_per_line / spec.size;
            const std::size_t active_slots = (n + spec.size - 1) / spec.size;

            for (std::size_t s = 0; s < active_slots; ++s) {
                const std::string item = format_item(spec, cur_block.data() + s * spec.size);
                if (item.size() < spec.slot_width) {
                    out_buf.append(spec.slot_width - item.size(), ' ');
                } else {
                    out_buf.push_back(' ');
                }
                out_buf.append(item);
            }

            if (spec.show_printable) {
                if (active_slots < total_slots) {
                    out_buf.append((total_slots - active_slots) * spec.slot_width, ' ');
                }
                out_buf.append("  >");
                for (std::size_t i = 0; i < n; ++i) {
                    const std::uint8_t b = cur_block[i];
                    out_buf.push_back((b >= 0x20 && b <= 0x7E) ? static_cast<char>(b) : '.');
                }
                out_buf.push_back('<');
            }

            out_buf.push_back('\n');
        }

        offset += n;
        if (out_buf.size() >= coreutils::io::kBufferSize) {
            if (!flush_out()) return false;
        }
    }

    if (opts.addr_radix != AddressRadix::None) {
        out_buf.append(format_address(offset, opts.addr_radix));
        out_buf.push_back('\n');
    }

    return flush_out();
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kUtilName);

    constexpr std::array specs = {
        coreutils::args::OptionSpec{'A', "address-radix", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'j', "skip-bytes", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'N', "read-bytes", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'S', {}, coreutils::args::ArgRequirement::Required, 'S'},
        coreutils::args::OptionSpec{'\0', "strings", coreutils::args::ArgRequirement::Optional, 'S'},
        coreutils::args::OptionSpec{'t', "format", coreutils::args::ArgRequirement::Required},
        coreutils::args::OptionSpec{'v', "output-duplicates", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'w', "width", coreutils::args::ArgRequirement::Optional},
        coreutils::args::OptionSpec{'a', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'b', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'c', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'d', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'f', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'i', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'l', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'o', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'s', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'x', {}, coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        coreutils::args::OptionSpec{'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, specs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    OdOptions opts{};
    auto add_fmt = [&](std::string_view spec_str) -> bool {
        auto r = parse_format_string(spec_str, opts.formats);
        if (!r) {
            coreutils::error_msg(prog, "{}", r.error());
            return false;
        }
        return true;
    };

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kVersion:
                coreutils::print_version(kUtilName);
                return coreutils::exit_code::kSuccess;
            case 'A':
                if (*opt.value == "o") opts.addr_radix = AddressRadix::Octal;
                else if (*opt.value == "d") opts.addr_radix = AddressRadix::Decimal;
                else if (*opt.value == "x") opts.addr_radix = AddressRadix::Hex;
                else if (*opt.value == "n") opts.addr_radix = AddressRadix::None;
                else {
                    coreutils::error_msg(prog, "invalid output address radix '{}'; it must be one character from [doxn]", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                break;
            case 'j': {
                auto v = parse_od_bytes(*opt.value);
                if (!v) {
                    coreutils::error_msg(prog, "{}", v.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.skip_bytes = *v;
                break;
            }
            case 'N': {
                auto v = parse_od_bytes(*opt.value);
                if (!v) {
                    coreutils::error_msg(prog, "{}", v.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.read_bytes = *v;
                break;
            }
            case 'S':
                if (!opt.value) {
                    opts.strings_min_len = 3;
                } else {
                    auto v = parse_od_bytes(*opt.value);
                    if (!v) {
                        coreutils::error_msg(prog, "{}", v.error());
                        return coreutils::exit_code::kFailure;
                    }
                    opts.strings_min_len = *v;
                }
                break;
            case 't':
                if (!add_fmt(*opt.value)) return coreutils::exit_code::kFailure;
                break;
            case 'v':
                opts.output_duplicates = true;
                break;
            case 'w':
                if (!opt.value) {
                    opts.width = 32;
                } else {
                    auto v = parse_od_bytes(*opt.value);
                    if (!v || *v == 0 || *v > 1024 * 1024) {
                        coreutils::error_msg(prog, "invalid width specification '{}'", *opt.value);
                        return coreutils::exit_code::kFailure;
                    }
                    opts.width = static_cast<std::size_t>(*v);
                }
                break;
            case 'a': if (!add_fmt("a")) return coreutils::exit_code::kFailure; break;
            case 'b': if (!add_fmt("o1")) return coreutils::exit_code::kFailure; break;
            case 'c': if (!add_fmt("c")) return coreutils::exit_code::kFailure; break;
            case 'd': if (!add_fmt("u2")) return coreutils::exit_code::kFailure; break;
            case 'f': if (!add_fmt("fF")) return coreutils::exit_code::kFailure; break;
            case 'i': if (!add_fmt("dI")) return coreutils::exit_code::kFailure; break;
            case 'l': if (!add_fmt("dL")) return coreutils::exit_code::kFailure; break;
            case 'o': if (!add_fmt("o2")) return coreutils::exit_code::kFailure; break;
            case 's': if (!add_fmt("d2")) return coreutils::exit_code::kFailure; break;
            case 'x': if (!add_fmt("x2")) return coreutils::exit_code::kFailure; break;
            default:
                break;
        }
    }

    std::vector<std::string> files = std::move(parsed->operands);
    if (files.empty()) {
        files.emplace_back("-");
    }

    ConcatReader reader(std::move(files), opts.read_bytes, prog);
    if (opts.skip_bytes > 0) {
        if (!reader.skip(opts.skip_bytes)) {
            coreutils::error_msg(prog, "cannot skip past end of combined input");
            return coreutils::exit_code::kFailure;
        }
    }

    const bool ok = opts.strings_min_len
                        ? run_strings_mode(reader, opts, prog)
                        : run_dump_mode(reader, opts, prog);

    if (std::fflush(stdout) != 0) {
        coreutils::error_msg(prog, "write error: {}", coreutils::io::errno_message(errno));
        return coreutils::exit_code::kFailure;
    }

    return (ok && !reader.had_error()) ? coreutils::exit_code::kSuccess : coreutils::exit_code::kFailure;
}
