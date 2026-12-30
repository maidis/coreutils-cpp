// mv - move (rename) files
//
// Modern C++26 concepts used:
//   - std::expected for clean error reporting across atomic rename and EXDEV fallback
//   - 64 KiB streaming copy buffer (coreutils::io::kBufferSize) for cross-device moves
//   - Hard-link inode map preserving intra-tree hard links across filesystem boundaries
//
// Algorithm design:
//   Resolves destination targets using GNU rules (-t DIR, -T, multi-source into
//   directory), guards against moving a directory into itself or overwriting a file
//   with itself, honors last-one-wins -f/-i/-n and -u/--update, attempts atomic
//   rename first, and seamlessly falls back to a full attribute-preserving recursive
//   copy + source removal when rename fails with EXDEV (cross-device link).

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <iostream>
#include <map>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#  include <unistd.h>
#endif

namespace {

using coreutils::args::ArgRequirement;
using coreutils::args::OptionSpec;

enum OptId : int {
    kOptHelp = 256,
    kOptVersion,
};

constexpr std::array<OptionSpec, 9> kOptions{{
    {'f', "force", ArgRequirement::None, 'f'},
    {'i', "interactive", ArgRequirement::None, 'i'},
    {'n', "no-clobber", ArgRequirement::None, 'n'},
    {'u', "update", ArgRequirement::None, 'u'},
    {'v', "verbose", ArgRequirement::None, 'v'},
    {'t', "target-directory", ArgRequirement::Required, 't'},
    {'T', "no-target-directory", ArgRequirement::None, 'T'},
    {'\0', "help", ArgRequirement::None, kOptHelp},
    {'\0', "version", ArgRequirement::None, kOptVersion},
}};

enum class OverwriteMode {
    Default,
    Force,
    Interactive,
    NoClobber,
};

struct Config {
    OverwriteMode overwrite = OverwriteMode::Default;
    bool update = false;
    bool verbose = false;
    bool no_target_dir = false;
    std::optional<std::string> target_dir;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [-T] SOURCE DEST", prog);
    std::println("  or:  {} [OPTION]... SOURCE... DIRECTORY", prog);
    std::println("  or:  {} [OPTION]... -t DIRECTORY SOURCE...", prog);
    std::println("Rename SOURCE to DEST, or move SOURCE(s) to DIRECTORY.");
    std::println("");
    std::println("  -f, --force                  do not prompt before overwriting");
    std::println("  -i, --interactive            prompt before overwrite");
    std::println("  -n, --no-clobber             do not overwrite an existing file");
    std::println("If you specify more than one of -i, -f, -n, only the final one takes effect.");
    std::println("  -t, --target-directory=DIRECTORY  move all SOURCE arguments into DIRECTORY");
    std::println("  -T, --no-target-directory    treat DEST as a normal file");
    std::println("  -u, --update                 move only when the SOURCE file is newer");
    std::println("                                 than the destination file or when the");
    std::println("                                 destination file is missing");
    std::println("  -v, --verbose                explain what is being done");
    std::println("      --help                   display this help and exit");
    std::println("      --version                output version information and exit");
}

bool prompt_yes(std::string_view prompt) {
    std::print(stderr, "{}", prompt);
    std::fflush(stderr);
    std::string line;
    if (!std::getline(std::cin, line)) return false;
    return !line.empty() && (line[0] == 'y' || line[0] == 'Y');
}

std::string basename_of(std::string_view raw) {
    std::size_t end = raw.size();
    while (end > 1 && (raw[end - 1] == '/' || raw[end - 1] == '\\')) {
        --end;
    }
    const std::filesystem::path p(raw.substr(0, end));
    auto name = p.filename().string();
    if (name.empty()) return std::string(raw.substr(0, end));
    return name;
}

bool is_existing_directory(const std::filesystem::path& p) noexcept {
    std::error_code ec;
    return std::filesystem::is_directory(p, ec) && !ec;
}

bool is_same_path_entry(const std::filesystem::path& src, const std::filesystem::path& dst) {
    std::error_code ec1, ec2;
    auto s_parent = src.parent_path().empty() ? std::filesystem::path(".") : src.parent_path();
    auto d_parent = dst.parent_path().empty() ? std::filesystem::path(".") : dst.parent_path();
    auto c_sp = std::filesystem::weakly_canonical(std::filesystem::absolute(s_parent, ec1), ec1);
    auto c_dp = std::filesystem::weakly_canonical(std::filesystem::absolute(d_parent, ec2), ec2);
    if (!ec1 && !ec2 && c_sp == c_dp && src.filename() == dst.filename()) {
        return true;
    }
    auto st_s = coreutils::platform::stat_file(src, false);
    auto st_d = coreutils::platform::stat_file(dst, false);
    if (!st_s || !st_d) return false;
#if defined(_WIN32)
    std::error_code ec;
    return std::filesystem::equivalent(src, dst, ec) && !ec;
#else
    // Same inode with only one hard link guarantees identical file.
    return st_s->dev == st_d->dev && st_s->ino == st_d->ino && st_s->nlink == 1;
#endif
}

bool is_subdirectory_of(const std::filesystem::path& src_dir, const std::filesystem::path& dst) {
    auto src_st = coreutils::platform::stat_file(src_dir, false);
    if (!src_st || !src_st->is_dir()) return false;

    std::error_code ec;
    std::filesystem::path cur = std::filesystem::absolute(dst, ec);
    if (ec) return false;

    // Walk up dst's existing parent chain to detect moving src into itself.
    while (!cur.empty()) {
        if (auto cst = coreutils::platform::stat_file(cur, true); cst) {
#if defined(_WIN32)
            std::error_code eq_ec;
            if (std::filesystem::equivalent(cur, src_dir, eq_ec) && !eq_ec) return true;
#else
            if (cst->dev == src_st->dev && cst->ino == src_st->ino) return true;
#endif
        }
        auto parent = cur.parent_path();
        if (parent == cur) break;
        cur = std::move(parent);
    }
    return false;
}

std::expected<void, std::string> copy_regular_file(const std::filesystem::path& src,
                                                   const std::filesystem::path& dst,
                                                   std::vector<std::byte>& buf) {
    auto in = coreutils::io::open_input(src.string(), true);
    if (!in) return std::unexpected(std::format("cannot open '{}' for reading: {}", src.string(), in.error()));

    auto out = coreutils::io::open_output(dst.string(), true, false);
    if (!out) return std::unexpected(std::format("cannot create regular file '{}': {}", dst.string(), out.error()));

    while (true) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), in->get());
        if (n > 0) {
            if (auto w = coreutils::io::write_all(out->get(), std::span<const std::byte>(buf.data(), n)); !w) {
                return std::unexpected(std::format("error writing '{}': {}", dst.string(), w.error()));
            }
        }
        if (n < buf.size()) {
            if (std::ferror(in->get())) {
                return std::unexpected(std::format("error reading '{}'", src.string()));
            }
            break;
        }
    }

    if (std::fflush(out->get()) != 0) {
        return std::unexpected(std::format("error flushing '{}': {}", dst.string(), coreutils::io::errno_message(errno)));
    }
    return {};
}

void preserve_metadata(const std::filesystem::path& dst,
                       const coreutils::platform::FileStat& st,
                       bool is_symlink) {
    // Best-effort ownership preservation (non-root users cannot chown to another uid).
    (void)coreutils::platform::change_owner(dst, st.uid, st.gid, !is_symlink);
    if (!is_symlink) {
        (void)coreutils::platform::set_permissions(dst, st.mode & 07777U, true);
    }
    coreutils::platform::TimeSpec at{st.atime_sec, st.atime_nsec};
    coreutils::platform::TimeSpec mt{st.mtime_sec, st.mtime_nsec};
    (void)coreutils::platform::set_file_times(dst, at, mt, !is_symlink);
}

using InodeKey = std::pair<std::uint64_t, std::uint64_t>;

std::expected<void, std::string> copy_tree_for_exdev(const std::filesystem::path& src,
                                                     const std::filesystem::path& dst,
                                                     std::vector<std::byte>& buf,
                                                     std::map<InodeKey, std::filesystem::path>& hardlinks) {
    auto st = coreutils::platform::stat_file(src, false);
    if (!st) return std::unexpected(st.error());

    // Preserve intra-tree hard links for non-directories.
    if (!st->is_dir() && st->nlink > 1 && st->ino != 0) {
        const InodeKey key{st->dev, st->ino};
        if (auto it = hardlinks.find(key); it != hardlinks.end()) {
            std::error_code rec;
            std::filesystem::remove(dst, rec);
            return coreutils::platform::create_hard_link(it->second, dst);
        }
        hardlinks.emplace(key, dst);
    }

    if (st->is_lnk()) {
        std::error_code ec;
        const auto target = std::filesystem::read_symlink(src, ec);
        if (ec) return std::unexpected(std::format("cannot read symbolic link '{}': {}", src.string(), ec.message()));
        std::filesystem::remove(dst, ec);
        if (auto res = coreutils::platform::create_sym_link(target, dst); !res) {
            return std::unexpected(res.error());
        }
        preserve_metadata(dst, *st, true);
        return {};
    }

    if (st->is_reg()) {
        std::error_code ec;
        std::filesystem::remove(dst, ec);
        if (auto res = copy_regular_file(src, dst, buf); !res) {
            return std::unexpected(res.error());
        }
        preserve_metadata(dst, *st, false);
        return {};
    }

    if (st->is_fifo()) {
        std::error_code ec;
        std::filesystem::remove(dst, ec);
        if (auto res = coreutils::platform::create_fifo(dst, st->mode & 07777U); !res) {
            return std::unexpected(res.error());
        }
        preserve_metadata(dst, *st, false);
        return {};
    }

    if (st->is_dir()) {
        std::error_code ec;
        if (!std::filesystem::exists(dst, ec)) {
            if (!std::filesystem::create_directory(dst, ec) && ec) {
                return std::unexpected(std::format("cannot create directory '{}': {}", dst.string(), ec.message()));
            }
        }
        // Temporarily ensure owner write/exec while populating.
        (void)coreutils::platform::set_permissions(dst, (st->mode & 07777U) | 0700U, true);

        for (auto it = std::filesystem::directory_iterator(src, ec);
             !ec && it != std::filesystem::directory_iterator{};
             it.increment(ec)) {
            const auto child_src = it->path();
            const auto child_dst = dst / child_src.filename();
            if (auto res = copy_tree_for_exdev(child_src, child_dst, buf, hardlinks); !res) {
                return res;
            }
        }
        if (ec) {
            return std::unexpected(std::format("cannot read directory '{}': {}", src.string(), ec.message()));
        }

        // Restore exact directory permissions & timestamps in post-order.
        preserve_metadata(dst, *st, false);
        return {};
    }

    return std::unexpected(std::format("cannot move special file '{}' across filesystems", src.string()));
}

bool move_one(std::string_view prog,
              const std::filesystem::path& src,
              const std::filesystem::path& dst,
              const Config& cfg,
              std::vector<std::byte>& copy_buf) {
    auto src_st = coreutils::platform::stat_file(src, false);
    if (!src_st) {
        coreutils::error_msg(prog, "cannot stat '{}': No such file or directory", src.string());
        return false;
    }

    auto dst_st = coreutils::platform::stat_file(dst, false);
    if (dst_st) {
        if (is_same_path_entry(src, dst)) {
            coreutils::error_msg(prog, "'{}' and '{}' are the same file", src.string(), dst.string());
            return false;
        }

        if (cfg.overwrite == OverwriteMode::NoClobber) {
            return true;
        }

        if (cfg.update && !src_st->is_dir() && !dst_st->is_dir()) {
            const bool src_newer = (src_st->mtime_sec > dst_st->mtime_sec) ||
                (src_st->mtime_sec == dst_st->mtime_sec && src_st->mtime_nsec > dst_st->mtime_nsec);
            if (!src_newer) {
                return true;
            }
        }

        if (cfg.overwrite == OverwriteMode::Interactive) {
            if (!prompt_yes(std::format("{}: overwrite '{}'? ", prog, dst.string()))) {
                return true;
            }
        }

        if (src_st->is_dir() && !dst_st->is_dir()) {
            coreutils::error_msg(prog, "cannot overwrite non-directory '{}' with directory '{}'",
                                 dst.string(), src.string());
            return false;
        }
        if (!src_st->is_dir() && dst_st->is_dir()) {
            coreutils::error_msg(prog, "cannot overwrite directory '{}' with non-directory", dst.string());
            return false;
        }
    }

    if (src_st->is_dir() && is_subdirectory_of(src, dst)) {
        coreutils::error_msg(prog, "cannot move '{}' to a subdirectory of itself, '{}'",
                             src.string(), dst.string());
        return false;
    }

    // Attempt fast atomic rename first.
    std::error_code ec;
    std::filesystem::rename(src, dst, ec);
    if (!ec) {
        if (cfg.verbose) {
            std::println("renamed '{}' -> '{}'", src.string(), dst.string());
        }
        return true;
    }

    // Handle cross-device link (EXDEV) fallback: copy recursively, then remove source.
    if (ec == std::errc::cross_device_link) {
        if (dst_st) {
            std::error_code rem_ec;
            if (dst_st->is_dir()) {
                // Only empty target directory can be overwritten by directory move.
                std::filesystem::remove(dst, rem_ec);
                if (rem_ec) {
                    coreutils::error_msg(prog, "cannot overwrite '{}': {}", dst.string(), rem_ec.message());
                    return false;
                }
            } else {
                std::filesystem::remove(dst, rem_ec);
            }
        }

        std::map<InodeKey, std::filesystem::path> hardlinks;
        if (auto cp_res = copy_tree_for_exdev(src, dst, copy_buf, hardlinks); !cp_res) {
            coreutils::error_msg(prog, "{}", cp_res.error());
            return false;
        }

        std::error_code del_ec;
        std::filesystem::remove_all(src, del_ec);
        if (del_ec) {
            coreutils::error_msg(prog, "cannot remove '{}': {}", src.string(), del_ec.message());
            return false;
        }

        if (cfg.verbose) {
            std::println("renamed '{}' -> '{}'", src.string(), dst.string());
        }
        return true;
    }

    coreutils::error_msg(prog, "cannot move '{}' to '{}': {}", src.string(), dst.string(), ec.message());
    return false;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "mv");

    auto parsed = coreutils::args::parse(argc, argv, kOptions);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->has_id(kOptHelp)) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kOptVersion)) {
        coreutils::print_version("mv");
        return coreutils::exit_code::kSuccess;
    }

    Config cfg{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'f': cfg.overwrite = OverwriteMode::Force; break;
            case 'i': cfg.overwrite = OverwriteMode::Interactive; break;
            case 'n': cfg.overwrite = OverwriteMode::NoClobber; break;
            case 'u': cfg.update = true; break;
            case 'v': cfg.verbose = true; break;
            case 't': cfg.target_dir = opt.value; break;
            case 'T': cfg.no_target_dir = true; break;
            default: break;
        }
    }

    if (cfg.target_dir && cfg.no_target_dir) {
        coreutils::error_msg(prog, "cannot combine --target-directory (-t) and --no-target-directory (-T)");
        return coreutils::exit_code::kFailure;
    }

    const auto& ops = parsed->operands;
    if (ops.empty()) {
        coreutils::error_msg(prog, "missing file operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    std::vector<std::byte> copy_buf(coreutils::io::kBufferSize);
    int status = coreutils::exit_code::kSuccess;

    if (cfg.target_dir) {
        const std::filesystem::path dir(*cfg.target_dir);
        if (!is_existing_directory(dir)) {
            coreutils::error_msg(prog, "target '{}': Not a directory", *cfg.target_dir);
            return coreutils::exit_code::kFailure;
        }
        for (const auto& src : ops) {
            const std::filesystem::path dst = dir / basename_of(src);
            if (!move_one(prog, std::filesystem::path(src), dst, cfg, copy_buf)) {
                status = coreutils::exit_code::kFailure;
            }
        }
        return status;
    }

    if (ops.size() < 2) {
        coreutils::error_msg(prog, "missing destination file operand after '{}'", ops[0]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (cfg.no_target_dir) {
        if (ops.size() > 2) {
            coreutils::error_msg(prog, "extra operand '{}'", ops[2]);
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        return move_one(prog, std::filesystem::path(ops[0]), std::filesystem::path(ops[1]), cfg, copy_buf)
            ? coreutils::exit_code::kSuccess
            : coreutils::exit_code::kFailure;
    }

    if (ops.size() == 2) {
        const std::filesystem::path dst(ops[1]);
        if (is_existing_directory(dst)) {
            const std::filesystem::path target = dst / basename_of(ops[0]);
            return move_one(prog, std::filesystem::path(ops[0]), target, cfg, copy_buf)
                ? coreutils::exit_code::kSuccess
                : coreutils::exit_code::kFailure;
        }
        return move_one(prog, std::filesystem::path(ops[0]), dst, cfg, copy_buf)
            ? coreutils::exit_code::kSuccess
            : coreutils::exit_code::kFailure;
    }

    // 3+ operands: last operand must be an existing directory.
    const std::filesystem::path dir(ops.back());
    if (!is_existing_directory(dir)) {
        coreutils::error_msg(prog, "target '{}' is not a directory", ops.back());
        return coreutils::exit_code::kFailure;
    }
    for (std::size_t i = 0; i + 1 < ops.size(); ++i) {
        const std::filesystem::path dst = dir / basename_of(ops[i]);
        if (!move_one(prog, std::filesystem::path(ops[i]), dst, cfg, copy_buf)) {
            status = coreutils::exit_code::kFailure;
        }
    }
    return status;
}
