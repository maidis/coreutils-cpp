// stat — display file or file system status.
//
// Key C++26 & design concepts:
//   - std::expected / std::optional for clean, exception-free error propagation
//   - std::println / std::format for type-safe, zero-overhead formatting
//   - Declarative CLI parsing via coreutils::args::OptionSpec
//   - Cross-platform metadata via coreutils::platform::{stat_file, get_mount_for_path}
//     with POSIX statfs/fstat and Win32 fallbacks
//
// Algorithm:
//   1. Parse GNU stat options (-L, -f, -c/--format, --printf, -t/--terse).
//   2. For each file operand (or stdin for "-"), query file metadata (or
//      filesystem metadata when -f is active).
//   3. Expand either the user-supplied format string (supporting printf-style
//      width/flags/precision modifiers on GNU % directives) or the standard
//      default / terse GNU layout.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <sys/stat.h>
#  include <sys/statvfs.h>
#  include <sys/types.h>
#  include <unistd.h>
#  if defined(__APPLE__)
#    include <sys/mount.h>
#    include <sys/param.h>
#  elif defined(__linux__)
#    include <sys/sysmacros.h>
#    include <sys/vfs.h>
#  endif
#endif

namespace {

enum OptId : int {
    kOptHelp = 1000,
    kOptVersion,
    kOptPrintf,
    kOptCached,
};

struct StatOptions {
    bool dereference = false;
    bool file_system = false;
    bool terse = false;
    bool use_printf = false;
    std::optional<std::string> format;
};

struct FsStat {
    std::uint64_t fsid = 0;
    std::uint64_t namelen = 255;
    std::uint64_t type_hex = 0;
    std::string type_name = "UNKNOWN";
    std::uint64_t block_size = 4096;
    std::uint64_t fundamental_block_size = 4096;
    std::uint64_t total_blocks = 0;
    std::uint64_t free_blocks = 0;
    std::uint64_t avail_blocks = 0;
    std::uint64_t total_inodes = 0;
    std::uint64_t free_inodes = 0;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... FILE...", prog);
    std::println("Display file or file system status.");
    std::println("");
    std::println("  -L, --dereference     follow links");
    std::println("  -f, --file-system     display file system status instead of file status");
    std::println("      --cached=MODE     specify how to use cached attributes (default, always, never)");
    std::println("  -c, --format=FORMAT   use the specified FORMAT instead of the default;");
    std::println("                          output a newline after each use of FORMAT");
    std::println("      --printf=FORMAT   like --format, but interpret backslash escapes,");
    std::println("                          and do not output a mandatory trailing newline");
    std::println("  -t, --terse           print the information in terse form");
    std::println("      --help            display this help and exit");
    std::println("      --version         output version information and exit");
    std::println("");
    std::println("Valid format sequences for files (without --file-system):");
    std::println("  %a   permission bits in octal");
    std::println("  %A   permission bits and file type in human readable form");
    std::println("  %b   number of blocks allocated (see %B)");
    std::println("  %B   the size in bytes of each block reported by %b");
    std::println("  %C   SELinux security context string");
    std::println("  %d   device number in decimal");
    std::println("  %D   device number in hex");
    std::println("  %f   raw mode in hex");
    std::println("  %F   file type");
    std::println("  %g   group ID of owner");
    std::println("  %G   group name of owner");
    std::println("  %h   number of hard links");
    std::println("  %i   inode number");
    std::println("  %m   mount point");
    std::println("  %n   file name");
    std::println("  %N   quoted file name with dereference if symbolic link");
    std::println("  %o   optimal I/O transfer size hint");
    std::println("  %s   total size, in bytes");
    std::println("  %t   major device type in hex, for character/block device special files");
    std::println("  %T   minor device type in hex, for character/block device special files");
    std::println("  %u   user ID of owner");
    std::println("  %U   user name of owner");
    std::println("  %w   time of file birth, human-readable; - if unknown");
    std::println("  %W   time of file birth, seconds since Epoch; 0 if unknown");
    std::println("  %x   time of last access, human-readable");
    std::println("  %X   time of last access, seconds since Epoch");
    std::println("  %y   time of last data modification, human-readable");
    std::println("  %Y   time of last data modification, seconds since Epoch");
    std::println("  %z   time of last status change, human-readable");
    std::println("  %Z   time of last status change, seconds since Epoch");
    std::println("");
    std::println("Valid format sequences for file systems:");
    std::println("  %a   free blocks available to non-superuser");
    std::println("  %b   total data blocks in file system");
    std::println("  %c   total file nodes in file system");
    std::println("  %d   free file nodes in file system");
    std::println("  %f   free blocks in file system");
    std::println("  %i   file system ID in hex");
    std::println("  %l   maximum length of filenames");
    std::println("  %n   file name");
    std::println("  %s   block size (for faster transfers)");
    std::println("  %S   fundamental block size (for block counts)");
    std::println("  %t   file system type in hex");
    std::println("  %T   file system type in human readable form");
}

std::string quote_name(std::string_view s) {
    return std::format("'{}'", s);
}

std::string_view file_type_description(const coreutils::platform::FileStat& st) noexcept {
    if (st.is_reg()) return st.size == 0 ? "regular empty file" : "regular file";
    if (st.is_dir()) return "directory";
    if (st.is_lnk()) return "symbolic link";
    if (st.is_chr()) return "character special file";
    if (st.is_blk()) return "block special file";
    if (st.is_fifo()) return "fifo";
    if (st.is_sock()) return "socket";
    return "weird file";
}

std::uint32_t dev_major(std::uint64_t dev) noexcept {
#if defined(_WIN32)
    return static_cast<std::uint32_t>((dev >> 8) & 0xFFU);
#else
    return static_cast<std::uint32_t>(major(static_cast<dev_t>(dev)));
#endif
}

std::uint32_t dev_minor(std::uint64_t dev) noexcept {
#if defined(_WIN32)
    return static_cast<std::uint32_t>(dev & 0xFFU);
#else
    return static_cast<std::uint32_t>(minor(static_cast<dev_t>(dev)));
#endif
}

std::string format_human_time(std::int64_t sec, std::int32_t nsec) {
    std::time_t tt = static_cast<std::time_t>(sec);
    std::tm tm_buf{};
#if defined(_WIN32)
    if (localtime_s(&tm_buf, &tt) != 0) {
        return std::format("{}.{:09d} +0000", sec, nsec);
    }
#else
    if (!::localtime_r(&tt, &tm_buf)) {
        return std::format("{}.{:09d} +0000", sec, nsec);
    }
#endif
    char date_part[64]{};
    char tz_part[16]{};
    std::strftime(date_part, sizeof(date_part), "%Y-%m-%d %H:%M:%S", &tm_buf);
    std::strftime(tz_part, sizeof(tz_part), "%z", &tm_buf);
    if (tz_part[0] == '\0') {
        return std::format("{}.{:09d} +0000", date_part, nsec < 0 ? 0 : nsec);
    }
    return std::format("{}.{:09d} {}", date_part, nsec < 0 ? 0 : nsec, tz_part);
}

std::expected<coreutils::platform::FileStat, std::string>
query_file_stat(std::string_view name, bool dereference) {
    if (name == "-") {
#if defined(_WIN32)
        return std::unexpected("cannot stat standard input on Windows");
#else
        struct stat st{};
        if (::fstat(STDIN_FILENO, &st) != 0) {
            return std::unexpected(std::format("cannot stat standard input: {}", coreutils::io::errno_message(errno)));
        }
        coreutils::platform::FileStat out{};
        out.dev = static_cast<std::uint64_t>(st.st_dev);
        out.ino = static_cast<std::uint64_t>(st.st_ino);
        out.mode = static_cast<std::uint32_t>(st.st_mode);
        out.nlink = static_cast<std::uint64_t>(st.st_nlink);
        out.uid = static_cast<std::uint32_t>(st.st_uid);
        out.gid = static_cast<std::uint32_t>(st.st_gid);
        out.rdev = static_cast<std::uint64_t>(st.st_rdev);
        out.size = static_cast<std::uint64_t>(st.st_size);
        out.blksize = static_cast<std::uint64_t>(st.st_blksize);
        out.blocks = static_cast<std::uint64_t>(st.st_blocks);
#if defined(__APPLE__)
        out.atime_sec = st.st_atimespec.tv_sec;
        out.atime_nsec = static_cast<std::int32_t>(st.st_atimespec.tv_nsec);
        out.mtime_sec = st.st_mtimespec.tv_sec;
        out.mtime_nsec = static_cast<std::int32_t>(st.st_mtimespec.tv_nsec);
        out.ctime_sec = st.st_ctimespec.tv_sec;
        out.ctime_nsec = static_cast<std::int32_t>(st.st_ctimespec.tv_nsec);
        out.btime_sec = st.st_birthtimespec.tv_sec;
        out.btime_nsec = static_cast<std::int32_t>(st.st_birthtimespec.tv_nsec);
#else
        out.atime_sec = st.st_atim.tv_sec;
        out.atime_nsec = static_cast<std::int32_t>(st.st_atim.tv_nsec);
        out.mtime_sec = st.st_mtim.tv_sec;
        out.mtime_nsec = static_cast<std::int32_t>(st.st_mtim.tv_nsec);
        out.ctime_sec = st.st_ctim.tv_sec;
        out.ctime_nsec = static_cast<std::int32_t>(st.st_ctim.tv_nsec);
#endif
        return out;
#endif
    }
    return coreutils::platform::stat_file(std::filesystem::path(name), dereference);
}

std::expected<FsStat, std::string> query_fs_stat(std::string_view name) {
    if (name == "-") {
        return std::unexpected("using '-' to denote standard input does not work in file system mode");
    }
    std::filesystem::path p(name);
#if defined(_WIN32)
    auto m = coreutils::platform::get_mount_for_path(p);
    if (!m) return std::unexpected(std::format("cannot read file system information for '{}': {}", name, m.error()));
    FsStat fs{};
    fs.namelen = 255;
    fs.type_name = m->fs_type.empty() ? "UNKNOWN" : m->fs_type;
    fs.block_size = 4096;
    fs.fundamental_block_size = 4096;
    fs.total_blocks = m->total_bytes / fs.block_size;
    fs.avail_blocks = m->available_bytes / fs.block_size;
    fs.free_blocks = (m->total_bytes >= m->used_bytes) ? (m->total_bytes - m->used_bytes) / fs.block_size : 0;
    return fs;
#elif defined(__APPLE__)
    struct statfs sf{};
    if (::statfs(p.c_str(), &sf) != 0) {
        return std::unexpected(std::format("cannot read file system information for '{}': {}",
                                           name, coreutils::io::errno_message(errno)));
    }
    FsStat fs{};
    const auto f0 = static_cast<std::uint64_t>(static_cast<std::uint32_t>(sf.f_fsid.val[0]));
    const auto f1 = static_cast<std::uint64_t>(static_cast<std::uint32_t>(sf.f_fsid.val[1]));
    fs.fsid = (f0 << 32) | f1;
    const long nl = ::pathconf(p.c_str(), _PC_NAME_MAX);
    fs.namelen = nl > 0 ? static_cast<std::uint64_t>(nl) : 255;
    fs.type_hex = static_cast<std::uint64_t>(sf.f_type);
    fs.type_name = sf.f_fstypename[0] ? sf.f_fstypename : "UNKNOWN";
    fs.block_size = static_cast<std::uint64_t>(sf.f_iosize ? sf.f_iosize : sf.f_bsize);
    fs.fundamental_block_size = static_cast<std::uint64_t>(sf.f_bsize);
    fs.total_blocks = static_cast<std::uint64_t>(sf.f_blocks);
    fs.free_blocks = static_cast<std::uint64_t>(sf.f_bfree);
    fs.avail_blocks = static_cast<std::uint64_t>(sf.f_bavail);
    fs.total_inodes = static_cast<std::uint64_t>(sf.f_files);
    fs.free_inodes = static_cast<std::uint64_t>(sf.f_ffree);
    return fs;
#else
    struct statfs sf{};
    if (::statfs(p.c_str(), &sf) != 0) {
        return std::unexpected(std::format("cannot read file system information for '{}': {}",
                                           name, coreutils::io::errno_message(errno)));
    }
    FsStat fs{};
    const auto f0 = static_cast<std::uint64_t>(static_cast<std::uint32_t>(sf.f_fsid.__val[0]));
    const auto f1 = static_cast<std::uint64_t>(static_cast<std::uint32_t>(sf.f_fsid.__val[1]));
    fs.fsid = (f0 << 32) | f1;
    fs.namelen = static_cast<std::uint64_t>(sf.f_namelen);
    fs.type_hex = static_cast<std::uint64_t>(sf.f_type);
    fs.block_size = static_cast<std::uint64_t>(sf.f_bsize);
    fs.fundamental_block_size = static_cast<std::uint64_t>(sf.f_frsize ? sf.f_frsize : sf.f_bsize);
    fs.total_blocks = static_cast<std::uint64_t>(sf.f_blocks);
    fs.free_blocks = static_cast<std::uint64_t>(sf.f_bfree);
    fs.avail_blocks = static_cast<std::uint64_t>(sf.f_bavail);
    fs.total_inodes = static_cast<std::uint64_t>(sf.f_files);
    fs.free_inodes = static_cast<std::uint64_t>(sf.f_ffree);
    if (auto m = coreutils::platform::get_mount_for_path(p); m && !m->fs_type.empty()) {
        fs.type_name = m->fs_type;
    } else {
        fs.type_name = std::format("UNKNOWN ({:#x})", fs.type_hex);
    }
    return fs;
#endif
}

struct FieldSpec {
    bool left_align = false;
    bool zero_pad = false;
    bool alt_form = false;
    bool plus_sign = false;
    bool space_sign = false;
    std::optional<int> width;
    std::optional<int> precision;
};

std::string apply_string_field(std::string val, const FieldSpec& spec) {
    if (spec.precision && *spec.precision >= 0 && static_cast<std::size_t>(*spec.precision) < val.size()) {
        val.resize(static_cast<std::size_t>(*spec.precision));
    }
    if (spec.width && *spec.width > 0 && static_cast<std::size_t>(*spec.width) > val.size()) {
        const std::size_t pad = static_cast<std::size_t>(*spec.width) - val.size();
        if (spec.left_align) {
            val.append(pad, ' ');
        } else {
            val.insert(0, pad, ' ');
        }
    }
    return val;
}

std::string apply_numeric_field(std::string val, const FieldSpec& spec, bool is_negative = false) {
    std::string prefix;
    if (is_negative) {
        if (!val.empty() && val.front() == '-') val.erase(0, 1);
        prefix = "-";
    } else if (spec.plus_sign) {
        prefix = "+";
    } else if (spec.space_sign) {
        prefix = " ";
    }

    if (spec.precision && *spec.precision >= 0 && static_cast<std::size_t>(*spec.precision) > val.size()) {
        val.insert(0, static_cast<std::size_t>(*spec.precision) - val.size(), '0');
    }

    std::string combined = prefix + val;
    if (spec.width && *spec.width > 0 && static_cast<std::size_t>(*spec.width) > combined.size()) {
        const std::size_t pad = static_cast<std::size_t>(*spec.width) - combined.size();
        if (spec.left_align) {
            combined.append(pad, ' ');
        } else if (spec.zero_pad && !spec.precision) {
            combined = prefix + std::string(pad, '0') + val;
        } else {
            combined.insert(0, pad, ' ');
        }
    }
    return combined;
}

std::string format_quoted_with_link(std::string_view name, const coreutils::platform::FileStat& st) {
    std::string out = quote_name(name);
    if (st.is_lnk() && name != "-") {
        std::error_code ec;
        auto target = std::filesystem::read_symlink(std::filesystem::path(name), ec);
        if (!ec) {
            out += " -> ";
            out += quote_name(target.string());
        }
    }
    return out;
}

std::string format_file_directive(char code,
                                  const FieldSpec& spec,
                                  std::string_view name,
                                  const coreutils::platform::FileStat& st,
                                  bool dereference) {
    switch (code) {
        case 'a': {
            std::string s = std::format("{:o}", st.mode & 07777U);
            if (spec.alt_form && !s.empty() && s.front() != '0') s.insert(0, 1, '0');
            return apply_numeric_field(std::move(s), spec);
        }
        case 'A':
            return apply_string_field(coreutils::platform::format_mode_string(st.mode), spec);
        case 'b':
            return apply_numeric_field(std::format("{}", st.blocks), spec);
        case 'B':
            return apply_numeric_field("512", spec);
        case 'C': {
            if (name == "-") return apply_string_field("?", spec);
            auto ctx = coreutils::platform::get_security_context(std::filesystem::path(name), dereference);
            return apply_string_field(ctx ? *ctx : "?", spec);
        }
        case 'd':
            return apply_numeric_field(std::format("{}", st.dev), spec);
        case 'D':
            return apply_numeric_field(std::format("{:x}", st.dev), spec);
        case 'f':
            return apply_numeric_field(std::format("{:x}", st.mode), spec);
        case 'F':
            return apply_string_field(std::string(file_type_description(st)), spec);
        case 'g':
            return apply_numeric_field(std::format("{}", st.gid), spec);
        case 'G': {
            auto g = coreutils::platform::lookup_group_by_gid(st.gid);
            return apply_string_field(g ? g->name : "UNKNOWN", spec);
        }
        case 'h':
            return apply_numeric_field(std::format("{}", st.nlink), spec);
        case 'i':
            return apply_numeric_field(std::format("{}", st.ino), spec);
        case 'm': {
            if (name == "-") return apply_string_field("?", spec);
            auto m = coreutils::platform::get_mount_for_path(std::filesystem::path(name));
            return apply_string_field(m ? m->mount_point : "?", spec);
        }
        case 'n':
            return apply_string_field(std::string(name), spec);
        case 'N':
            return apply_string_field(format_quoted_with_link(name, st), spec);
        case 'o':
            return apply_numeric_field(std::format("{}", st.blksize), spec);
        case 'r':
            return apply_numeric_field(std::format("{}", st.rdev), spec);
        case 'R':
            return apply_numeric_field(std::format("{:x}", st.rdev), spec);
        case 's':
            return apply_numeric_field(std::format("{}", st.size), spec);
        case 't':
            return apply_numeric_field(std::format("{:x}", dev_major(st.rdev)), spec);
        case 'T':
            return apply_numeric_field(std::format("{:x}", dev_minor(st.rdev)), spec);
        case 'u':
            return apply_numeric_field(std::format("{}", st.uid), spec);
        case 'U': {
            auto u = coreutils::platform::lookup_user_by_uid(st.uid);
            return apply_string_field(u ? u->name : "UNKNOWN", spec);
        }
        case 'w': {
            if (st.btime_sec == 0 && st.btime_nsec == 0) return apply_string_field("-", spec);
            return apply_string_field(format_human_time(st.btime_sec, st.btime_nsec), spec);
        }
        case 'W': {
            if (st.btime_sec == 0 && st.btime_nsec == 0) return apply_numeric_field("0", spec);
            return apply_numeric_field(std::format("{}", st.btime_sec), spec, st.btime_sec < 0);
        }
        case 'x':
            return apply_string_field(format_human_time(st.atime_sec, st.atime_nsec), spec);
        case 'X':
            return apply_numeric_field(std::format("{}", st.atime_sec), spec, st.atime_sec < 0);
        case 'y':
            return apply_string_field(format_human_time(st.mtime_sec, st.mtime_nsec), spec);
        case 'Y':
            return apply_numeric_field(std::format("{}", st.mtime_sec), spec, st.mtime_sec < 0);
        case 'z':
            return apply_string_field(format_human_time(st.ctime_sec, st.ctime_nsec), spec);
        case 'Z':
            return apply_numeric_field(std::format("{}", st.ctime_sec), spec, st.ctime_sec < 0);
        default:
            return std::format("%{}", code);
    }
}

std::string format_fs_directive(char code,
                                const FieldSpec& spec,
                                std::string_view name,
                                const FsStat& fs) {
    switch (code) {
        case 'a':
            return apply_numeric_field(std::format("{}", fs.avail_blocks), spec);
        case 'b':
            return apply_numeric_field(std::format("{}", fs.total_blocks), spec);
        case 'c':
            return apply_numeric_field(std::format("{}", fs.total_inodes), spec);
        case 'd':
            return apply_numeric_field(std::format("{}", fs.free_inodes), spec);
        case 'f':
            return apply_numeric_field(std::format("{}", fs.free_blocks), spec);
        case 'i':
            return apply_numeric_field(std::format("{:x}", fs.fsid), spec);
        case 'l':
            return apply_numeric_field(std::format("{}", fs.namelen), spec);
        case 'n':
            return apply_string_field(std::string(name), spec);
        case 's':
            return apply_numeric_field(std::format("{}", fs.block_size), spec);
        case 'S':
            return apply_numeric_field(std::format("{}", fs.fundamental_block_size), spec);
        case 't':
            return apply_numeric_field(std::format("{:x}", fs.type_hex), spec);
        case 'T':
            return apply_string_field(fs.type_name, spec);
        default:
            return std::format("%{}", code);
    }
}

template <typename EmitFn>
std::string expand_format(std::string_view fmt, bool interpret_escapes, EmitFn&& emit) {
    std::string out;
    out.reserve(fmt.size() * 2);

    auto hex_digit = [](char c) noexcept -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };

    for (std::size_t i = 0; i < fmt.size(); ++i) {
        if (interpret_escapes && fmt[i] == '\\' && i + 1 < fmt.size()) {
            const char next = fmt[++i];
            switch (next) {
                case 'a': out.push_back('\a'); break;
                case 'b': out.push_back('\b'); break;
                case 'e': out.push_back('\x1B'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'v': out.push_back('\v'); break;
                case '\\': out.push_back('\\'); break;
                case '"': out.push_back('"'); break;
                case 'x': {
                    int val = 0, digits = 0;
                    while (digits < 2 && i + 1 < fmt.size()) {
                        int d = hex_digit(fmt[i + 1]);
                        if (d < 0) break;
                        val = (val << 4) | d;
                        ++i;
                        ++digits;
                    }
                    if (digits > 0) out.push_back(static_cast<char>(val));
                    else { out.push_back('\\'); out.push_back('x'); }
                    break;
                }
                default:
                    if (next >= '0' && next <= '7') {
                        int val = next - '0';
                        int digits = 1;
                        while (digits < 3 && i + 1 < fmt.size() && fmt[i + 1] >= '0' && fmt[i + 1] <= '7') {
                            val = (val << 3) | (fmt[++i] - '0');
                            ++digits;
                        }
                        out.push_back(static_cast<char>(val & 0xFF));
                    } else {
                        out.push_back('\\');
                        out.push_back(next);
                    }
                    break;
            }
            continue;
        }

        if (fmt[i] != '%') {
            out.push_back(fmt[i]);
            continue;
        }

        if (i + 1 >= fmt.size()) {
            out.push_back('%');
            break;
        }
        if (fmt[i + 1] == '%') {
            out.push_back('%');
            ++i;
            continue;
        }

        const std::size_t start = i;
        ++i;
        FieldSpec spec{};
        while (i < fmt.size()) {
            const char c = fmt[i];
            if (c == '-') spec.left_align = true;
            else if (c == '0') spec.zero_pad = true;
            else if (c == '#') spec.alt_form = true;
            else if (c == '+') spec.plus_sign = true;
            else if (c == ' ') spec.space_sign = true;
            else if (c == '\'' || c == 'I') { /* accepted GNU flags */ }
            else break;
            ++i;
        }
        if (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i]))) {
            int w = 0;
            while (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i]))) {
                w = w * 10 + (fmt[i++] - '0');
            }
            spec.width = w;
        }
        if (i < fmt.size() && fmt[i] == '.') {
            ++i;
            int p = 0;
            while (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i]))) {
                p = p * 10 + (fmt[i++] - '0');
            }
            spec.precision = p;
        }

        if (i >= fmt.size()) {
            out.append(fmt.substr(start));
            break;
        }
        out += emit(fmt[i], spec);
    }

    return out;
}

void print_default_file_stat(std::string_view name, const coreutils::platform::FileStat& st) {
    std::string display_file;
    if (name == "-") {
        display_file = "-";
    } else if (st.is_lnk()) {
        std::error_code ec;
        auto target = std::filesystem::read_symlink(std::filesystem::path(name), ec);
        if (!ec) {
            display_file = std::format("{} -> {}", name, target.string());
        } else {
            display_file = std::string(name);
        }
    } else {
        display_file = std::string(name);
    }

    const auto uname = coreutils::platform::lookup_user_by_uid(st.uid);
    const auto gname = coreutils::platform::lookup_group_by_gid(st.gid);
    const std::string user_str = uname ? uname->name : "UNKNOWN";
    const std::string group_str = gname ? gname->name : "UNKNOWN";

    std::println("  File: {}", display_file);
    std::println("  Size: {:<10}\tBlocks: {:<10} IO Block: {:<6} {}",
                 st.size, st.blocks, st.blksize, file_type_description(st));
    if (st.is_chr() || st.is_blk()) {
        std::println("Device: {},{}\tInode: {:<11} Links: {:<5} Device type: {},{}",
                     dev_major(st.dev), dev_minor(st.dev),
                     st.ino, st.nlink,
                     dev_major(st.rdev), dev_minor(st.rdev));
    } else {
        std::println("Device: {},{}\tInode: {:<11} Links: {}",
                     dev_major(st.dev), dev_minor(st.dev),
                     st.ino, st.nlink);
    }
    std::println("Access: ({:04o}/{})  Uid: ({:5}/{:>8})   Gid: ({:5}/{:>8})",
                 st.mode & 07777U,
                 coreutils::platform::format_mode_string(st.mode),
                 st.uid, user_str,
                 st.gid, group_str);
    std::println("Access: {}", format_human_time(st.atime_sec, st.atime_nsec));
    std::println("Modify: {}", format_human_time(st.mtime_sec, st.mtime_nsec));
    std::println("Change: {}", format_human_time(st.ctime_sec, st.ctime_nsec));
    if (st.btime_sec == 0 && st.btime_nsec == 0) {
        std::println(" Birth: -");
    } else {
        std::println(" Birth: {}", format_human_time(st.btime_sec, st.btime_nsec));
    }
}

void print_default_fs_stat(std::string_view name, const FsStat& fs) {
    std::println("  File: \"{}\"", name);
    std::println("    ID: {:<8x} Namelen: {:<7} Type: {}", fs.fsid, fs.namelen, fs.type_name);
    std::println("Block size: {:<10} Fundamental block size: {}", fs.block_size, fs.fundamental_block_size);
    std::println("Blocks: Total: {:<10} Free: {:<10} Available: {}",
                 fs.total_blocks, fs.free_blocks, fs.avail_blocks);
    std::println("Inodes: Total: {:<10} Free: {}", fs.total_inodes, fs.free_inodes);
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "stat");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;
    static constexpr OptionSpec kSpecs[] = {
        {'L', "dereference", ArgRequirement::None,     'L'},
        {'f', "file-system", ArgRequirement::None,     'f'},
        {'c', "format",      ArgRequirement::Required, 'c'},
        {'\0', "printf",     ArgRequirement::Required, kOptPrintf},
        {'t', "terse",       ArgRequirement::None,     't'},
        {'\0', "cached",     ArgRequirement::Required, kOptCached},
        {'\0', "help",       ArgRequirement::None,     kOptHelp},
        {'\0', "version",    ArgRequirement::None,     kOptVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, kSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    StatOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kOptHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kOptVersion:
                coreutils::print_version("stat");
                return coreutils::exit_code::kSuccess;
            case 'L':
                opts.dereference = true;
                break;
            case 'f':
                opts.file_system = true;
                break;
            case 't':
                opts.terse = true;
                break;
            case 'c':
                opts.format = *opt.value;
                opts.use_printf = false;
                break;
            case kOptPrintf:
                opts.format = *opt.value;
                opts.use_printf = true;
                break;
            case kOptCached: {
                const auto& mode = *opt.value;
                if (mode != "default" && mode != "always" && mode != "never") {
                    coreutils::error_msg(prog, "invalid argument '{}' for '--cached'", mode);
                    coreutils::print_try_help(prog);
                    return coreutils::exit_code::kFailure;
                }
                break;
            }
            default:
                break;
        }
    }

    if (parsed->operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    int exit_status = coreutils::exit_code::kSuccess;

    for (const auto& file : parsed->operands) {
        if (opts.file_system) {
            auto fs = query_fs_stat(file);
            if (!fs) {
                coreutils::error_msg(prog, "{}", fs.error());
                exit_status = coreutils::exit_code::kFailure;
                continue;
            }
            if (opts.format) {
                std::string rendered = expand_format(
                    *opts.format,
                    opts.use_printf,
                    [&](char code, const FieldSpec& spec) {
                        return format_fs_directive(code, spec, file, *fs);
                    });
                if (!opts.use_printf) rendered.push_back('\n');
                std::print("{}", rendered);
            } else if (opts.terse) {
                std::println("{} {:x} {} {:x} {} {} {} {} {} {} {}",
                             file, fs->fsid, fs->namelen, fs->type_hex,
                             fs->block_size, fs->fundamental_block_size,
                             fs->total_blocks, fs->free_blocks, fs->avail_blocks,
                             fs->total_inodes, fs->free_inodes);
            } else {
                print_default_fs_stat(file, *fs);
            }
        } else {
            auto st = query_file_stat(file, opts.dereference);
            if (!st) {
                coreutils::error_msg(prog, "{}", st.error());
                exit_status = coreutils::exit_code::kFailure;
                continue;
            }
            if (opts.format) {
                std::string rendered = expand_format(
                    *opts.format,
                    opts.use_printf,
                    [&](char code, const FieldSpec& spec) {
                        return format_file_directive(code, spec, file, *st, opts.dereference);
                    });
                if (!opts.use_printf) rendered.push_back('\n');
                std::print("{}", rendered);
            } else if (opts.terse) {
                std::println("{} {} {} {:x} {} {} {:x} {} {} {:x} {:x} {} {} {} {} {}",
                             file, st->size, st->blocks, st->mode,
                             st->uid, st->gid, st->dev, st->ino, st->nlink,
                             dev_major(st->rdev), dev_minor(st->rdev),
                             st->atime_sec, st->mtime_sec, st->ctime_sec,
                             (st->btime_sec == 0 && st->btime_nsec == 0) ? 0 : st->btime_sec,
                             st->blksize);
            } else {
                print_default_file_stat(file, *st);
            }
        }
    }

    return exit_status;
}
