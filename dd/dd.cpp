// ============================================================================
// dd - convert and copy a file
// ============================================================================
//
// Utility overview:
//   Low-level block-oriented file copier and converter using GNU KEY=VALUE
//   operand syntax. Supports independent input/output block sizes, byte or
//   block skipping/seeking, exact transfer counts, case/endian/EBCDIC/ASCII
//   conversions, sync padding, noerror recovery, file creation flags
//   (notrunc, excl, nocreat, append, fsync, fdatasync), and detailed transfer
//   statistics on stderr.
//
// Key C++26 concepts & design:
//   - Raw unbuffered file-descriptor I/O (POSIX open/read/write/lseek with
//     Windows _open/_read/_write/_lseeki64 equivalents) to preserve exact
//     full vs. partial block accounting and iflag=fullblock semantics.
//   - constexpr 256-byte POSIX ASCII<->EBCDIC translation tables.
//   - std::chrono::steady_clock for high-precision throughput reporting.
//   - RAII UniqueFd wrapper ensuring leak-free descriptor cleanup on all paths.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/human.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <expected>
#include <fcntl.h>
#include <format>
#include <limits>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#include <sys/stat.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

// Standard POSIX/GNU EBCDIC -> ASCII translation table.
constexpr std::array<std::uint8_t, 256> kEbcdicToAscii = {
    0x00, 0x01, 0x02, 0x03, 0x9C, 0x09, 0x86, 0x7F, 0x97, 0x8D, 0x8E, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
    0x10, 0x11, 0x12, 0x13, 0x9D, 0x85, 0x08, 0x87, 0x18, 0x19, 0x92, 0x8F, 0x1C, 0x1D, 0x1E, 0x1F,
    0x80, 0x81, 0x82, 0x83, 0x84, 0x0A, 0x17, 0x1B, 0x88, 0x89, 0x8A, 0x8B, 0x8C, 0x05, 0x06, 0x07,
    0x90, 0x91, 0x16, 0x93, 0x94, 0x95, 0x96, 0x04, 0x98, 0x99, 0x9A, 0x9B, 0x14, 0x15, 0x9E, 0x1A,
    0x20, 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xD5, 0x2E, 0x3C, 0x28, 0x2B, 0x7C,
    0x26, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF, 0xB0, 0xB1, 0x21, 0x24, 0x2A, 0x29, 0x3B, 0x7E,
    0x2D, 0x2F, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xCB, 0x2C, 0x25, 0x5F, 0x3E, 0x3F,
    0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF, 0xC0, 0xC1, 0xC2, 0x60, 0x3A, 0x23, 0x40, 0x27, 0x3D, 0x22,
    0xC3, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9,
    0xCA, 0x6A, 0x6B, 0x6C, 0x6D, 0x6E, 0x6F, 0x70, 0x71, 0x72, 0x5E, 0xCC, 0xCD, 0xCE, 0xCF, 0xD0,
    0xD1, 0xE5, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0xD2, 0xD3, 0xD4, 0x5B, 0xD6, 0xD7,
    0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF, 0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0x5D, 0xE6, 0xE7,
    0x7B, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0xE8, 0xE9, 0xEA, 0xEB, 0xEC, 0xED,
    0x7D, 0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x4F, 0x50, 0x51, 0x52, 0xEE, 0xEF, 0xF0, 0xF1, 0xF2, 0xF3,
    0x5C, 0x9F, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9,
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF
};

// Standard POSIX/GNU ASCII -> EBCDIC translation table.
constexpr std::array<std::uint8_t, 256> kAsciiToEbcdic = {
    0x00, 0x01, 0x02, 0x03, 0x37, 0x2D, 0x2E, 0x2F, 0x16, 0x05, 0x25, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
    0x10, 0x11, 0x12, 0x13, 0x3C, 0x3D, 0x32, 0x26, 0x18, 0x19, 0x3F, 0x27, 0x1C, 0x1D, 0x1E, 0x1F,
    0x40, 0x5A, 0x7F, 0x7B, 0x5B, 0x6C, 0x50, 0x7D, 0x4D, 0x5D, 0x5C, 0x4E, 0x6B, 0x60, 0x4B, 0x61,
    0xF0, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0x7A, 0x5E, 0x4C, 0x7E, 0x6E, 0x6F,
    0x7C, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6,
    0xD7, 0xD8, 0xD9, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xAD, 0xE0, 0xBD, 0x9A, 0x6D,
    0x79, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96,
    0x97, 0x98, 0x99, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xC0, 0x4F, 0xD0, 0x5F, 0x07,
    0x20, 0x21, 0x22, 0x23, 0x24, 0x15, 0x06, 0x17, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x09, 0x0A, 0x1B,
    0x30, 0x31, 0x1A, 0x33, 0x34, 0x35, 0x36, 0x08, 0x38, 0x39, 0x3A, 0x3B, 0x04, 0x14, 0x3E, 0xE1,
    0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57,
    0x58, 0x59, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x70, 0x71, 0x72, 0x73, 0x74, 0x75,
    0x76, 0x77, 0x78, 0x80, 0x8A, 0x8B, 0x8C, 0x8D, 0x8E, 0x8F, 0x90, 0x6A, 0x9B, 0x9C, 0x9D, 0x9E,
    0x9F, 0xA0, 0xAA, 0xAB, 0xAC, 0x4A, 0xAE, 0xAF, 0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7,
    0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xA1, 0xBE, 0xBF, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF, 0xDA, 0xDB,
    0xDC, 0xDD, 0xDE, 0xDF, 0xEA, 0xEB, 0xEC, 0xED, 0xEE, 0xEF, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF
};

struct UniqueFd {
    int fd = -1;
    bool owned = false;

    UniqueFd() = default;
    UniqueFd(int f, bool own) : fd(f), owned(own) {}
    ~UniqueFd() { close(); }
    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;
    UniqueFd(UniqueFd&& o) noexcept : fd(o.fd), owned(o.owned) {
        o.fd = -1;
        o.owned = false;
    }
    UniqueFd& operator=(UniqueFd&& o) noexcept {
        if (this != &o) {
            close();
            fd = o.fd;
            owned = o.owned;
            o.fd = -1;
            o.owned = false;
        }
        return *this;
    }
    void close() noexcept {
        if (owned && fd >= 0) {
#if defined(_WIN32)
            _close(fd);
#else
            ::close(fd);
#endif
        }
        fd = -1;
        owned = false;
    }
};

std::int64_t fd_read(int fd, std::uint8_t* buf, std::size_t n) {
#if defined(_WIN32)
    const unsigned int chunk = static_cast<unsigned int>(std::min<std::size_t>(n, 0x7FFF0000U));
    return static_cast<std::int64_t>(_read(fd, buf, chunk));
#else
    for (;;) {
        const ssize_t r = ::read(fd, buf, n);
        if (r < 0 && errno == EINTR) continue;
        return static_cast<std::int64_t>(r);
    }
#endif
}

std::int64_t fd_write(int fd, const std::uint8_t* buf, std::size_t n) {
#if defined(_WIN32)
    const unsigned int chunk = static_cast<unsigned int>(std::min<std::size_t>(n, 0x7FFF0000U));
    return static_cast<std::int64_t>(_write(fd, buf, chunk));
#else
    for (;;) {
        const ssize_t w = ::write(fd, buf, n);
        if (w < 0 && errno == EINTR) continue;
        return static_cast<std::int64_t>(w);
    }
#endif
}

std::int64_t fd_lseek(int fd, std::int64_t offset, int whence) {
#if defined(_WIN32)
    return _lseeki64(fd, offset, whence);
#else
    return static_cast<std::int64_t>(::lseek(fd, static_cast<off_t>(offset), whence));
#endif
}

bool fd_sync(int fd, bool data_only) {
#if defined(_WIN32)
    (void)data_only;
    return _commit(fd) == 0;
#elif defined(__linux__)
    return (data_only ? ::fdatasync(fd) : ::fsync(fd)) == 0;
#else
    (void)data_only;
    return ::fsync(fd) == 0;
#endif
}

bool fd_truncate(int fd, std::int64_t size) {
#if defined(_WIN32)
    return _chsize_s(fd, size) == 0;
#else
    return ::ftruncate(fd, static_cast<off_t>(size)) == 0;
#endif
}

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPERAND]...", prog);
    std::println("  or:  {} OPTION", prog);
    std::println("Copy a file, converting and formatting according to the operands.");
    std::println("");
    std::println("  bs=BYTES        read and write up to BYTES bytes at a time (overrides ibs, obs)");
    std::println("  cbs=BYTES       convert BYTES bytes at a time");
    std::println("  conv=CONVS      convert the file as per the comma separated symbol list");
    std::println("  count=N         copy only N input blocks");
    std::println("  ibs=BYTES       read up to BYTES bytes at a time (default: 512)");
    std::println("  if=FILE         read from FILE instead of stdin");
    std::println("  iflag=FLAGS     read as per the comma separated symbol list");
    std::println("  obs=BYTES       write BYTES bytes at a time (default: 512)");
    std::println("  of=FILE         write to FILE instead of stdout");
    std::println("  oflag=FLAGS     write as per the comma separated symbol list");
    std::println("  seek=N          (or oseek=N) skip N obs-sized output blocks");
    std::println("  skip=N          (or iseek=N) skip N ibs-sized input blocks");
    std::println("  status=LEVEL    'none' suppresses all but errors; 'noxfer' suppresses stats;");
    std::println("                  'progress' shows periodic transfer statistics");
    std::println("      --help      display this help and exit");
    std::println("      --version   output version information and exit");
    std::println("");
    std::println("CONVS: ascii, ebcdic, lcase, ucase, swab, sync, noerror, notrunc, excl,");
    std::println("       nocreat, fsync, fdatasync");
    std::println("IFLAGS: fullblock, count_bytes, skip_bytes");
    std::println("OFLAGS: append, seek_bytes");
}

enum class StatusLevel {
    Default,
    None,
    NoXfer,
    Progress,
};

struct DdConfig {
    std::optional<std::string> if_path;
    std::optional<std::string> of_path;
    std::uint64_t ibs = 512;
    std::uint64_t obs = 512;
    bool has_bs = false;
    std::uint64_t cbs = 0;
    std::uint64_t skip = 0;
    std::uint64_t seek = 0;
    std::optional<std::uint64_t> count;

    // conv flags
    bool conv_lcase = false;
    bool conv_ucase = false;
    bool conv_swab = false;
    bool conv_sync = false;
    bool conv_noerror = false;
    bool conv_notrunc = false;
    bool conv_excl = false;
    bool conv_nocreat = false;
    bool conv_fsync = false;
    bool conv_fdatasync = false;
    bool conv_ascii = false;
    bool conv_ebcdic = false;

    // iflag / oflag
    bool iflag_fullblock = false;
    bool iflag_count_bytes = false;
    bool iflag_skip_bytes = false;
    bool oflag_append = false;
    bool oflag_seek_bytes = false;

    StatusLevel status = StatusLevel::Default;
};

// Parse GNU dd numbers supporting suffixes and 'x' multiplication (e.g. 4x1K).
std::expected<std::uint64_t, std::string> parse_dd_number(std::string_view s) {
    if (s.empty()) return std::unexpected("invalid number: ''");
    std::uint64_t product = 1;
    std::size_t pos = 0;
    while (pos <= s.size()) {
        std::size_t x_pos = s.find('x', pos);
        if (x_pos == std::string_view::npos) x_pos = s.size();
        const std::string_view part = s.substr(pos, x_pos - pos);
        auto v = coreutils::parse::parse_size(part);
        if (!v) return std::unexpected(std::format("invalid number: '{}'", s));
        if (*v != 0 && product > std::numeric_limits<std::uint64_t>::max() / *v) {
            return std::unexpected(std::format("number overflow: '{}'", s));
        }
        product *= *v;
        if (x_pos == s.size()) break;
        pos = x_pos + 1;
    }
    return product;
}

template <typename Fn>
std::expected<void, std::string> parse_csv_flags(std::string_view list, std::string_view kind, Fn&& apply) {
    if (list.empty()) return std::unexpected(std::format("invalid {}: ''", kind));
    std::size_t pos = 0;
    while (pos <= list.size()) {
        std::size_t comma = list.find(',', pos);
        if (comma == std::string_view::npos) comma = list.size();
        const std::string_view tok = list.substr(pos, comma - pos);
        if (!apply(tok)) {
            return std::unexpected(std::format("invalid {}: '{}'", kind, tok));
        }
        if (comma == list.size()) break;
        pos = comma + 1;
    }
    return {};
}

struct TransferStats {
    std::uint64_t in_full = 0;
    std::uint64_t in_partial = 0;
    std::uint64_t out_full = 0;
    std::uint64_t out_partial = 0;
    std::uint64_t bytes_copied = 0;
    std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();
};

std::string format_transfer_line(const TransferStats& st, double elapsed_sec) {
    const double safe_sec = elapsed_sec > 1e-9 ? elapsed_sec : 1e-9;
    const double rate = static_cast<double>(st.bytes_copied) / safe_sec;
    const auto rate_u64 = static_cast<std::uint64_t>(rate);
    const std::string rate_str =
        coreutils::human::format_size(rate_u64, {.si = true, .round_up = false, .space_before_unit = true, .suffix_B = true});

    if (st.bytes_copied == 1) {
        return std::format("1 byte copied, {:.6g} s, {}/s", elapsed_sec, rate_str);
    }
    const std::string si_str =
        coreutils::human::format_size(st.bytes_copied, {.si = true, .round_up = false, .space_before_unit = true, .suffix_B = true});
    const std::string bin_str =
        coreutils::human::format_size(st.bytes_copied, {.si = false, .round_up = false, .space_before_unit = true, .suffix_i = true, .suffix_B = true});
    if (st.bytes_copied >= 1000) {
        return std::format("{} bytes ({}, {}) copied, {:.6g} s, {}/s",
                           st.bytes_copied, si_str, bin_str, elapsed_sec, rate_str);
    }
    return std::format("{} bytes copied, {:.6g} s, {}/s", st.bytes_copied, elapsed_sec, rate_str);
}

void print_final_stats(const TransferStats& st, StatusLevel level) {
    if (level == StatusLevel::None) return;
    std::println(stderr, "{}+{} records in", st.in_full, st.in_partial);
    std::println(stderr, "{}+{} records out", st.out_full, st.out_partial);
    if (level == StatusLevel::NoXfer) return;
    const auto now = std::chrono::steady_clock::now();
    const double elapsed = std::chrono::duration<double>(now - st.start_time).count();
    std::println(stderr, "{}", format_transfer_line(st, elapsed));
}

void apply_conversions(std::vector<std::uint8_t>& buf,
                       std::optional<std::uint8_t>& swab_carry,
                       const DdConfig& cfg) {
    if (cfg.conv_ascii) {
        for (auto& b : buf) b = kEbcdicToAscii[b];
    }
    if (cfg.conv_lcase) {
        for (auto& b : buf) b = static_cast<std::uint8_t>(std::tolower(static_cast<unsigned char>(b)));
    }
    if (cfg.conv_ucase) {
        for (auto& b : buf) b = static_cast<std::uint8_t>(std::toupper(static_cast<unsigned char>(b)));
    }
    if (cfg.conv_ebcdic) {
        for (auto& b : buf) b = kAsciiToEbcdic[b];
    }
    if (cfg.conv_swab) {
        std::vector<std::uint8_t> out;
        out.reserve(buf.size() + 1);
        std::size_t idx = 0;
        if (swab_carry.has_value() && !buf.empty()) {
            out.push_back(buf[0]);
            out.push_back(*swab_carry);
            swab_carry.reset();
            idx = 1;
        }
        while (idx + 1 < buf.size()) {
            out.push_back(buf[idx + 1]);
            out.push_back(buf[idx]);
            idx += 2;
        }
        if (idx < buf.size()) {
            swab_carry = buf[idx];
        }
        buf = std::move(out);
    }
}

bool write_block_exact(int fd, const std::uint8_t* data, std::size_t len,
                       std::uint64_t obs, TransferStats& stats, std::string_view prog) {
    std::size_t written = 0;
    while (written < len) {
        const std::int64_t w = fd_write(fd, data + written, len - written);
        if (w < 0) {
            coreutils::error_msg(prog, "error writing output: {}", coreutils::io::errno_message(errno));
            return false;
        }
        if (w == 0) {
            coreutils::error_msg(prog, "error writing output: no space left");
            return false;
        }
        written += static_cast<std::size_t>(w);
    }
    stats.bytes_copied += len;
    if (len == obs) {
        ++stats.out_full;
    } else if (len > 0) {
        ++stats.out_partial;
    }
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, "dd");

    DdConfig cfg;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--help") {
            print_help(prog);
            return coreutils::exit_code::kSuccess;
        }
        if (arg == "--version") {
            coreutils::print_version("dd");
            return coreutils::exit_code::kSuccess;
        }

        const std::size_t eq = arg.find('=');
        if (eq == std::string_view::npos) {
            coreutils::error_msg(prog, "unrecognized operand '{}'", arg);
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }

        const std::string_view key = arg.substr(0, eq);
        const std::string_view val = arg.substr(eq + 1);

        if (key == "if") {
            cfg.if_path = std::string(val);
        } else if (key == "of") {
            cfg.of_path = std::string(val);
        } else if (key == "ibs") {
            auto n = parse_dd_number(val);
            if (!n || *n == 0) {
                coreutils::error_msg(prog, "invalid ibs: '{}'", val);
                return coreutils::exit_code::kFailure;
            }
            cfg.ibs = *n;
        } else if (key == "obs") {
            auto n = parse_dd_number(val);
            if (!n || *n == 0) {
                coreutils::error_msg(prog, "invalid obs: '{}'", val);
                return coreutils::exit_code::kFailure;
            }
            cfg.obs = *n;
        } else if (key == "bs") {
            auto n = parse_dd_number(val);
            if (!n || *n == 0) {
                coreutils::error_msg(prog, "invalid bs: '{}'", val);
                return coreutils::exit_code::kFailure;
            }
            cfg.ibs = *n;
            cfg.obs = *n;
            cfg.has_bs = true;
        } else if (key == "cbs") {
            auto n = parse_dd_number(val);
            if (!n || *n == 0) {
                coreutils::error_msg(prog, "invalid cbs: '{}'", val);
                return coreutils::exit_code::kFailure;
            }
            cfg.cbs = *n;
        } else if (key == "skip" || key == "iseek") {
            auto n = parse_dd_number(val);
            if (!n) {
                coreutils::error_msg(prog, "{}", n.error());
                return coreutils::exit_code::kFailure;
            }
            cfg.skip = *n;
        } else if (key == "seek" || key == "oseek") {
            auto n = parse_dd_number(val);
            if (!n) {
                coreutils::error_msg(prog, "{}", n.error());
                return coreutils::exit_code::kFailure;
            }
            cfg.seek = *n;
        } else if (key == "count") {
            auto n = parse_dd_number(val);
            if (!n) {
                coreutils::error_msg(prog, "{}", n.error());
                return coreutils::exit_code::kFailure;
            }
            cfg.count = *n;
        } else if (key == "conv") {
            auto res = parse_csv_flags(val, "conversion", [&](std::string_view tok) {
                if (tok == "lcase") { cfg.conv_lcase = true; return true; }
                if (tok == "ucase") { cfg.conv_ucase = true; return true; }
                if (tok == "swab") { cfg.conv_swab = true; return true; }
                if (tok == "sync") { cfg.conv_sync = true; return true; }
                if (tok == "noerror") { cfg.conv_noerror = true; return true; }
                if (tok == "notrunc") { cfg.conv_notrunc = true; return true; }
                if (tok == "excl") { cfg.conv_excl = true; return true; }
                if (tok == "nocreat") { cfg.conv_nocreat = true; return true; }
                if (tok == "fsync") { cfg.conv_fsync = true; return true; }
                if (tok == "fdatasync") { cfg.conv_fdatasync = true; return true; }
                if (tok == "ascii") { cfg.conv_ascii = true; return true; }
                if (tok == "ebcdic") { cfg.conv_ebcdic = true; return true; }
                return false;
            });
            if (!res) {
                coreutils::error_msg(prog, "{}", res.error());
                coreutils::print_try_help(prog);
                return coreutils::exit_code::kFailure;
            }
        } else if (key == "iflag") {
            auto res = parse_csv_flags(val, "input flag", [&](std::string_view tok) {
                if (tok == "fullblock") { cfg.iflag_fullblock = true; return true; }
                if (tok == "count_bytes") { cfg.iflag_count_bytes = true; return true; }
                if (tok == "skip_bytes") { cfg.iflag_skip_bytes = true; return true; }
                if (tok == "binary" || tok == "text") { return true; }
                return false;
            });
            if (!res) {
                coreutils::error_msg(prog, "{}", res.error());
                coreutils::print_try_help(prog);
                return coreutils::exit_code::kFailure;
            }
        } else if (key == "oflag") {
            auto res = parse_csv_flags(val, "output flag", [&](std::string_view tok) {
                if (tok == "append") { cfg.oflag_append = true; return true; }
                if (tok == "seek_bytes") { cfg.oflag_seek_bytes = true; return true; }
                if (tok == "binary" || tok == "text") { return true; }
                return false;
            });
            if (!res) {
                coreutils::error_msg(prog, "{}", res.error());
                coreutils::print_try_help(prog);
                return coreutils::exit_code::kFailure;
            }
        } else if (key == "status") {
            if (val == "none") cfg.status = StatusLevel::None;
            else if (val == "noxfer") cfg.status = StatusLevel::NoXfer;
            else if (val == "progress") cfg.status = StatusLevel::Progress;
            else {
                coreutils::error_msg(prog, "invalid status level: '{}'", val);
                coreutils::print_try_help(prog);
                return coreutils::exit_code::kFailure;
            }
        } else {
            coreutils::error_msg(prog, "unrecognized operand '{}'", arg);
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
    }

    if (cfg.conv_excl && cfg.conv_nocreat) {
        coreutils::error_msg(prog, "cannot combine excl and nocreat");
        return coreutils::exit_code::kFailure;
    }
    if (cfg.conv_lcase && cfg.conv_ucase) {
        coreutils::error_msg(prog, "cannot combine lcase and ucase");
        return coreutils::exit_code::kFailure;
    }
    if (cfg.conv_ascii && cfg.conv_ebcdic) {
        coreutils::error_msg(prog, "cannot combine ascii and ebcdic");
        return coreutils::exit_code::kFailure;
    }

    // Open input file descriptor.
    UniqueFd in_fd;
    if (cfg.if_path) {
#if defined(_WIN32)
        const int fd = _open(cfg.if_path->c_str(), _O_RDONLY | _O_BINARY);
#else
        const int fd = ::open(cfg.if_path->c_str(), O_RDONLY);
#endif
        if (fd < 0) {
            coreutils::error_msg(prog, "failed to open '{}': {}", *cfg.if_path, coreutils::io::errno_message(errno));
            return coreutils::exit_code::kFailure;
        }
        in_fd = UniqueFd(fd, true);
    } else {
        in_fd = UniqueFd(0, false);
    }

    // Open output file descriptor.
    UniqueFd out_fd;
    if (cfg.of_path) {
#if defined(_WIN32)
        int flags = _O_WRONLY | _O_BINARY;
        if (!cfg.conv_nocreat) flags |= _O_CREAT;
        if (cfg.conv_excl) flags |= _O_EXCL;
        if (cfg.oflag_append) flags |= _O_APPEND;
        if (!cfg.conv_notrunc && !cfg.oflag_append && cfg.seek == 0) flags |= _O_TRUNC;
        const int fd = _open(cfg.of_path->c_str(), flags, _S_IREAD | _S_IWRITE);
#else
        int flags = O_WRONLY;
        if (!cfg.conv_nocreat) flags |= O_CREAT;
        if (cfg.conv_excl) flags |= O_EXCL;
        if (cfg.oflag_append) flags |= O_APPEND;
        if (!cfg.conv_notrunc && !cfg.oflag_append && cfg.seek == 0) flags |= O_TRUNC;
        const int fd = ::open(cfg.of_path->c_str(), flags, 0666);
#endif
        if (fd < 0) {
            coreutils::error_msg(prog, "failed to open '{}': {}", *cfg.of_path, coreutils::io::errno_message(errno));
            return coreutils::exit_code::kFailure;
        }
        out_fd = UniqueFd(fd, true);
    } else {
        out_fd = UniqueFd(1, false);
    }

    TransferStats stats{};
    int exit_status = coreutils::exit_code::kSuccess;

    // Handle input skip.
    if (cfg.skip > 0) {
        const std::uint64_t skip_bytes = cfg.iflag_skip_bytes ? cfg.skip : cfg.skip * cfg.ibs;
        if (fd_lseek(in_fd.fd, static_cast<std::int64_t>(skip_bytes), SEEK_CUR) < 0) {
            // Non-seekable stream (pipe/stdin): read and discard.
            std::vector<std::uint8_t> discard(std::min<std::uint64_t>(cfg.ibs, coreutils::io::kBufferSize));
            std::uint64_t remaining = skip_bytes;
            while (remaining > 0) {
                const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(remaining, discard.size()));
                const std::int64_t r = fd_read(in_fd.fd, discard.data(), want);
                if (r <= 0) break;
                remaining -= static_cast<std::uint64_t>(r);
            }
        }
    }

    // Handle output seek (and truncation at seek offset if not notrunc).
    if (cfg.seek > 0) {
        const std::uint64_t seek_bytes = cfg.oflag_seek_bytes ? cfg.seek : cfg.seek * cfg.obs;
        if (!cfg.conv_notrunc && !cfg.oflag_append && cfg.of_path) {
            // Truncate to seek offset if file is currently larger.
            (void)fd_truncate(out_fd.fd, static_cast<std::int64_t>(seek_bytes));
        }
        if (fd_lseek(out_fd.fd, static_cast<std::int64_t>(seek_bytes), SEEK_SET) < 0) {
            // Non-seekable output: write NUL blocks.
            std::vector<std::uint8_t> zeros(std::min<std::uint64_t>(cfg.obs, coreutils::io::kBufferSize), 0);
            std::uint64_t remaining = seek_bytes;
            while (remaining > 0) {
                const std::size_t chunk = static_cast<std::size_t>(std::min<std::uint64_t>(remaining, zeros.size()));
                if (fd_write(out_fd.fd, zeros.data(), chunk) < 0) {
                    coreutils::error_msg(prog, "cannot seek output: {}", coreutils::io::errno_message(errno));
                    return coreutils::exit_code::kFailure;
                }
                remaining -= chunk;
            }
        }
    }

    const bool direct_copy = cfg.has_bs && !cfg.conv_sync && !cfg.conv_swab && cfg.cbs == 0;
    std::vector<std::uint8_t> in_buf(static_cast<std::size_t>(cfg.ibs));
    std::vector<std::uint8_t> out_buf;
    if (!direct_copy) {
        out_buf.reserve(static_cast<std::size_t>(cfg.obs) * 2);
    }
    std::optional<std::uint8_t> swab_carry;

    std::uint64_t blocks_read = 0;
    std::uint64_t bytes_read_total = 0;
    auto last_progress = stats.start_time;

    for (;;) {
        if (cfg.count.has_value()) {
            if (cfg.iflag_count_bytes) {
                if (bytes_read_total >= *cfg.count) break;
            } else {
                if (blocks_read >= *cfg.count) break;
            }
        }

        std::size_t to_read = static_cast<std::size_t>(cfg.ibs);
        if (cfg.count.has_value() && cfg.iflag_count_bytes) {
            const std::uint64_t rem = *cfg.count - bytes_read_total;
            to_read = static_cast<std::size_t>(std::min<std::uint64_t>(to_read, rem));
        }

        std::size_t got = 0;
        bool read_error = false;
        while (got < to_read) {
            const std::int64_t r = fd_read(in_fd.fd, in_buf.data() + got, to_read - got);
            if (r < 0) {
                coreutils::error_msg(prog, "error reading input: {}", coreutils::io::errno_message(errno));
                exit_status = coreutils::exit_code::kFailure;
                read_error = true;
                break;
            }
            if (r == 0) break; // EOF
            got += static_cast<std::size_t>(r);
            if (!cfg.iflag_fullblock) break;
        }

        if (read_error) {
            if (!cfg.conv_noerror) break;
            if (cfg.conv_sync && got < cfg.ibs) {
                std::fill(in_buf.begin() + static_cast<std::ptrdiff_t>(got), in_buf.end(), 0);
                got = static_cast<std::size_t>(cfg.ibs);
            }
            if (got == 0) {
                ++blocks_read;
                continue;
            }
        } else if (got == 0) {
            break; // Clean EOF
        }

        ++blocks_read;
        bytes_read_total += got;
        if (got == cfg.ibs) {
            ++stats.in_full;
        } else {
            ++stats.in_partial;
        }

        std::vector<std::uint8_t> block(in_buf.begin(), in_buf.begin() + static_cast<std::ptrdiff_t>(got));
        if (cfg.conv_sync && block.size() < cfg.ibs) {
            block.resize(static_cast<std::size_t>(cfg.ibs), 0);
        }

        apply_conversions(block, swab_carry, cfg);

        if (direct_copy) {
            if (!block.empty()) {
                if (!write_block_exact(out_fd.fd, block.data(), block.size(), cfg.obs, stats, prog)) {
                    exit_status = coreutils::exit_code::kFailure;
                    break;
                }
            }
        } else {
            out_buf.insert(out_buf.end(), block.begin(), block.end());
            std::size_t offset = 0;
            while (out_buf.size() - offset >= cfg.obs) {
                if (!write_block_exact(out_fd.fd, out_buf.data() + offset,
                                       static_cast<std::size_t>(cfg.obs), cfg.obs, stats, prog)) {
                    exit_status = coreutils::exit_code::kFailure;
                    break;
                }
                offset += static_cast<std::size_t>(cfg.obs);
            }
            if (offset > 0) {
                out_buf.erase(out_buf.begin(), out_buf.begin() + static_cast<std::ptrdiff_t>(offset));
            }
            if (exit_status != coreutils::exit_code::kSuccess && !cfg.conv_noerror) break;
        }

        if (cfg.status == StatusLevel::Progress) {
            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration<double>(now - last_progress).count() >= 1.0) {
                const double elapsed = std::chrono::duration<double>(now - stats.start_time).count();
                std::print(stderr, "\r{}", format_transfer_line(stats, elapsed));
                std::fflush(stderr);
                last_progress = now;
            }
        }
    }

    // Flush trailing swab carry byte and remaining output buffer.
    if (swab_carry.has_value()) {
        out_buf.push_back(*swab_carry);
        swab_carry.reset();
    }
    if (!out_buf.empty()) {
        if (!write_block_exact(out_fd.fd, out_buf.data(), out_buf.size(), cfg.obs, stats, prog)) {
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    if (cfg.conv_fsync || cfg.conv_fdatasync) {
        if (!fd_sync(out_fd.fd, cfg.conv_fdatasync && !cfg.conv_fsync)) {
            // EINVAL on pipes/stdout is expected for fsync; report only for real files.
            if (cfg.of_path.has_value()) {
                coreutils::error_msg(prog, "fsync failed for '{}': {}", *cfg.of_path, coreutils::io::errno_message(errno));
                exit_status = coreutils::exit_code::kFailure;
            }
        }
    }

    if (cfg.status == StatusLevel::Progress && last_progress != stats.start_time) {
        std::println(stderr, "");
    }
    print_final_stats(stats, cfg.status);

    return exit_status;
}
