// cp - copy files and directories
//
// Modern C++26 concepts used:
//   - Reusable 64 KiB streaming I/O buffer (coreutils::io::kBufferSize) with std::span
//   - std::expected / std::optional for clean error handling without exception overhead
//   - Post-order directory attribute restoration & inode hard-link tracking map
//
// Algorithm design:
//   Implements GNU cp semantics across single-file, multi-source, -t DIR, -T, and
//   --parents modes. Supports -a/--archive, -r/-R/--recursive, -f/-i/-n/-u/-v,
//   -p/--preserve, -d/-P/-H/-L symlink dereference policies, -l hard links, and -s
//   symbolic links. Detects same-file collisions and directory-into-self recursion,
//   and restores directory modes/timestamps in post-order after copying children.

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
    kOptPreserve,
    kOptParents,
};

constexpr std::array<OptionSpec, 21> kOptions{{
    {'a', "archive", ArgRequirement::None, 'a'},
    {'d', {}, ArgRequirement::None, 'd'},
    {'f', "force", ArgRequirement::None, 'f'},
    {'H', {}, ArgRequirement::None, 'H'},
    {'i', "interactive", ArgRequirement::None, 'i'},
    {'l', "link", ArgRequirement::None, 'l'},
    {'L', "dereference", ArgRequirement::None, 'L'},
    {'n', "no-clobber", ArgRequirement::None, 'n'},
    {'P', "no-dereference", ArgRequirement::None, 'P'},
    {'p', {}, ArgRequirement::None, 'p'},
    {'\0', "preserve", ArgRequirement::Optional, kOptPreserve},
    {'\0', "parents", ArgRequirement::None, kOptParents},
    {'r', "recursive", ArgRequirement::None, 'r'},
    {'R', {}, ArgRequirement::None, 'R'},
    {'s', "symbolic-link", ArgRequirement::None, 's'},
    {'t', "target-directory", ArgRequirement::Required, 't'},
    {'T', "no-target-directory", ArgRequirement::None, 'T'},
    {'u', "update", ArgRequirement::None, 'u'},
    {'v', "verbose", ArgRequirement::None, 'v'},
    {'\0', "help", ArgRequirement::None, kOptHelp},
    {'\0', "version", ArgRequirement::None, kOptVersion},
}};

enum class DerefMode {
    Default, // Follow always if non-recursive; follow command-line args if recursive
    Never,   // -P / -d / -a
    CmdLine, // -H
    Always,  // -L
};

struct Config {
    bool recursive = false;
    bool force = false;
    bool interactive = false;
    bool no_clobber = false;
    bool update = false;
    bool verbose = false;
    bool preserve_mode = false;
    bool preserve_ownership = false;
    bool preserve_timestamps = false;
    bool preserve_links = false;
    bool hard_link = false;
    bool sym_link = false;
    bool parents = false;
    bool no_target_dir = false;
    DerefMode deref = DerefMode::Default;
    std::optional<std::string> target_dir;
};

using InodeKey = std::pair<std::uint64_t, std::uint64_t>;

struct CopyState {
    std::vector<std::byte> buf = std::vector<std::byte>(coreutils::io::kBufferSize);
    std::map<InodeKey, std::filesystem::path> hardlinks;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [-T] SOURCE DEST", prog);
    std::println("  or:  {} [OPTION]... SOURCE... DIRECTORY", prog);
    std::println("  or:  {} [OPTION]... -t DIRECTORY SOURCE...", prog);
    std::println("Copy SOURCE to DEST, or multiple SOURCE(s) to DIRECTORY.");
    std::println("");
    std::println("  -a, --archive                same as -dR --preserve=all");
    std::println("  -d                           same as --no-dereference --preserve=links");
    std::println("  -f, --force                  if an existing destination file cannot be");
    std::println("                                 opened, remove it and try again");
    std::println("  -H                           follow command-line symbolic links in SOURCE");
    std::println("  -i, --interactive            prompt before overwrite (overrides a previous -n)");
    std::println("  -l, --link                   hard link files instead of copying");
    std::println("  -L, --dereference            always follow symbolic links in SOURCE");
    std::println("  -n, --no-clobber             do not overwrite an existing file");
    std::println("  -P, --no-dereference         never follow symbolic links in SOURCE");
    std::println("  -p                           same as --preserve=mode,ownership,timestamps");
    std::println("      --preserve[=ATTR_LIST]   preserve the specified attributes (default:");
    std::println("                                 mode,ownership,timestamps), additional:");
    std::println("                                 links, all");
    std::println("      --parents                use full source file name under DIRECTORY");
    std::println("  -R, -r, --recursive          copy directories recursively");
    std::println("  -s, --symbolic-link          make symbolic links instead of copying");
    std::println("  -t, --target-directory=DIRECTORY  copy all SOURCE arguments into DIRECTORY");
    std::println("  -T, --no-target-directory    treat DEST as a normal file");
    std::println("  -u, --update                 copy only when the SOURCE file is newer");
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

bool parse_preserve_list(std::string_view list, Config& cfg, std::string& err) {
    if (list.empty()) {
        cfg.preserve_mode = true;
        cfg.preserve_ownership = true;
        cfg.preserve_timestamps = true;
        return true;
    }
    std::size_t pos = 0;
    while (pos <= list.size()) {
        std::size_t comma = list.find(',', pos);
        if (comma == std::string_view::npos) comma = list.size();
        const std::string_view item = list.substr(pos, comma - pos);
        if (item == "mode") cfg.preserve_mode = true;
        else if (item == "ownership") cfg.preserve_ownership = true;
        else if (item == "timestamps") cfg.preserve_timestamps = true;
        else if (item == "links") cfg.preserve_links = true;
        else if (item == "all") {
            cfg.preserve_mode = true;
            cfg.preserve_ownership = true;
            cfg.preserve_timestamps = true;
            cfg.preserve_links = true;
        } else if (item == "context" || item == "xattr") {
            // Accepted for GNU compatibility.
        } else {
            err = std::format("invalid argument '{}' for '--preserve'", item);
            return false;
        }
        if (comma == list.size()) break;
        pos = comma + 1;
    }
    return true;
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

bool should_follow_symlink(const Config& cfg, bool is_cmdline_arg) noexcept {
    switch (cfg.deref) {
        case DerefMode::Always:  return true;
        case DerefMode::Never:   return false;
        case DerefMode::CmdLine: return is_cmdline_arg;
        case DerefMode::Default: return !cfg.recursive || is_cmdline_arg;
    }
    return true;
}

bool are_same_file(const std::filesystem::path& src,
                   const coreutils::platform::FileStat& src_st,
                   const std::filesystem::path& dst,
                   const coreutils::platform::FileStat& dst_st) {
#if defined(_WIN32)
    (void)src_st;
    (void)dst_st;
    std::error_code ec;
    return std::filesystem::equivalent(src, dst, ec) && !ec;
#else
    (void)src;
    (void)dst;
    return src_st.dev == dst_st.dev && src_st.ino == dst_st.ino;
#endif
}

bool is_copying_dir_into_self(const std::filesystem::path& src_dir,
                              const coreutils::platform::FileStat& src_st,
                              const std::filesystem::path& dst) {
#if !defined(_WIN32)
    (void)src_dir;
#endif
    std::error_code ec;
    std::filesystem::path cur = std::filesystem::absolute(dst, ec);
    if (ec) return false;
    while (!cur.empty()) {
        if (auto cst = coreutils::platform::stat_file(cur, true); cst) {
#if defined(_WIN32)
            std::error_code eq_ec;
            if (std::filesystem::equivalent(cur, src_dir, eq_ec) && !eq_ec) return true;
#else
            if (cst->dev == src_st.dev && cst->ino == src_st.ino) return true;
#endif
        }
        auto parent = cur.parent_path();
        if (parent == cur) break;
        cur = std::move(parent);
    }
    return false;
}

void apply_preserved_attrs(const std::filesystem::path& dst,
                           const coreutils::platform::FileStat& st,
                           const Config& cfg,
                           bool is_symlink) {
    if (cfg.preserve_ownership) {
        (void)coreutils::platform::change_owner(dst, st.uid, st.gid, !is_symlink);
    }
    if (cfg.preserve_mode && !is_symlink) {
        (void)coreutils::platform::set_permissions(dst, st.mode & 07777U, true);
    }
    if (cfg.preserve_timestamps) {
        coreutils::platform::TimeSpec at{st.atime_sec, st.atime_nsec};
        coreutils::platform::TimeSpec mt{st.mtime_sec, st.mtime_nsec};
        (void)coreutils::platform::set_file_times(dst, at, mt, !is_symlink);
    }
}

std::expected<void, std::string> remove_existing_dest(const std::filesystem::path& dst) {
#if defined(_WIN32)
    std::error_code ec;
    std::filesystem::remove(dst, ec);
    if (ec) return std::unexpected(std::format("cannot remove '{}': {}", dst.string(), ec.message()));
    return {};
#else
    if (::unlink(dst.c_str()) != 0) {
        return std::unexpected(std::format("cannot remove '{}': {}", dst.string(), coreutils::io::errno_message(errno)));
    }
    return {};
#endif
}

std::expected<void, std::string> stream_copy_file(const std::filesystem::path& src,
                                                  const std::filesystem::path& dst,
                                                  const coreutils::platform::FileStat& src_st,
                                                  const Config& cfg,
                                                  bool dst_existed,
                                                  std::vector<std::byte>& buf) {
    // Zero-copy OS fast path for regular files:
    //   macOS APFS clonefile() / Linux copy_file_range() / Windows CopyFileExW()
    if (src_st.is_reg()) {
        auto fast = coreutils::platform::fast_copy_file(src, dst, true);
        if (!fast && cfg.force && dst_existed) {
            if (auto rem = remove_existing_dest(dst); rem) {
                dst_existed = false;
                fast = coreutils::platform::fast_copy_file(src, dst, true);
            }
        }
        if (fast) {
            if (!dst_existed && !cfg.preserve_mode) {
                const std::uint32_t umask_val = coreutils::platform::get_umask();
                (void)coreutils::platform::set_permissions(dst, (src_st.mode & 0777U) & ~umask_val, true);
            }
            apply_preserved_attrs(dst, src_st, cfg, false);
            return {};
        }
    }

    auto in = coreutils::io::open_input(src.string(), true);
    if (!in) {
        return std::unexpected(std::format("cannot open '{}' for reading: {}", src.string(), in.error()));
    }

    auto out = coreutils::io::open_output(dst.string(), true, false);
    if (!out && cfg.force && dst_existed) {
        if (auto rem = remove_existing_dest(dst); rem) {
            dst_existed = false;
            out = coreutils::io::open_output(dst.string(), true, false);
        }
    }
    if (!out) {
        return std::unexpected(std::format("cannot create regular file '{}': {}", dst.string(), out.error()));
    }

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
    (*out).reset(); // Close file handle before updating permissions/timestamps (important on Windows).

    if (!dst_existed && !cfg.preserve_mode) {
        const std::uint32_t umask_val = coreutils::platform::get_umask();
        (void)coreutils::platform::set_permissions(dst, (src_st.mode & 0777U) & ~umask_val, true);
    }
    apply_preserved_attrs(dst, src_st, cfg, false);
    return {};
}

bool copy_entry(std::string_view prog,
                const std::filesystem::path& src,
                const std::filesystem::path& dst,
                const Config& cfg,
                CopyState& state,
                bool is_cmdline_arg) {
    const bool follow = should_follow_symlink(cfg, is_cmdline_arg);
    auto src_st = coreutils::platform::stat_file(src, follow);
    if (!src_st) {
        coreutils::error_msg(prog, "cannot stat '{}': No such file or directory", src.string());
        return false;
    }

    // Check existing destination (without following if we are copying a symlink or linking).
    const bool check_dst_follow = !src_st->is_lnk() && !cfg.sym_link && !cfg.hard_link;
    auto dst_st = coreutils::platform::stat_file(dst, check_dst_follow);
    auto dst_lst = coreutils::platform::stat_file(dst, false);

    if (dst_st && are_same_file(src, *src_st, dst, *dst_st)) {
        coreutils::error_msg(prog, "'{}' and '{}' are the same file", src.string(), dst.string());
        return false;
    }

    if (src_st->is_dir()) {
        if (!cfg.recursive) {
            coreutils::error_msg(prog, "-r not specified; omitting directory '{}'", src.string());
            return false;
        }
        if (dst_lst && !dst_lst->is_dir()) {
            coreutils::error_msg(prog, "cannot overwrite non-directory '{}' with directory '{}'",
                                 dst.string(), src.string());
            return false;
        }
        if (is_copying_dir_into_self(src, *src_st, dst)) {
            coreutils::error_msg(prog, "cannot copy a directory, '{}', into itself, '{}'",
                                 src.string(), dst.string());
            return false;
        }

        const bool created_new = !dst_lst.has_value();
        if (created_new) {
            std::error_code ec;
            if (!std::filesystem::create_directory(dst, ec) && ec) {
                coreutils::error_msg(prog, "cannot create directory '{}': {}", dst.string(), ec.message());
                return false;
            }
            // Ensure we have rwx while copying children into the new directory.
            const std::uint32_t umask_val = coreutils::platform::get_umask();
            (void)coreutils::platform::set_permissions(dst, ((src_st->mode & 0777U) & ~umask_val) | 0700U, true);
            if (cfg.verbose) {
                std::println("'{}' -> '{}'", src.string(), dst.string());
            }
        }

        std::error_code ec;
        bool all_ok = true;
        for (auto it = std::filesystem::directory_iterator(src, ec);
             !ec && it != std::filesystem::directory_iterator{};
             it.increment(ec)) {
            const auto child_src = it->path();
            const auto child_dst = dst / child_src.filename();
            if (!copy_entry(prog, child_src, child_dst, cfg, state, false)) {
                all_ok = false;
            }
        }
        if (ec) {
            coreutils::error_msg(prog, "cannot open directory '{}': {}", src.string(), ec.message());
            all_ok = false;
        }

        // Restore directory permissions and timestamps in post-order.
        if (created_new && !cfg.preserve_mode) {
            const std::uint32_t umask_val = coreutils::platform::get_umask();
            (void)coreutils::platform::set_permissions(dst, (src_st->mode & 0777U) & ~umask_val, true);
        }
        apply_preserved_attrs(dst, *src_st, cfg, false);
        return all_ok;
    }

    // Non-directory source
    if (dst_lst) {
        if (dst_lst->is_dir()) {
            coreutils::error_msg(prog, "cannot overwrite directory '{}' with non-directory", dst.string());
            return false;
        }
        if (cfg.no_clobber) {
            return true;
        }
        if (cfg.update) {
            const auto& cmp_dst = dst_st ? *dst_st : *dst_lst;
            const bool src_newer = (src_st->mtime_sec > cmp_dst.mtime_sec) ||
                (src_st->mtime_sec == cmp_dst.mtime_sec && src_st->mtime_nsec > cmp_dst.mtime_nsec);
            if (!src_newer) {
                return true;
            }
        }
        if (cfg.interactive) {
            if (!prompt_yes(std::format("{}: overwrite '{}'? ", prog, dst.string()))) {
                return true;
            }
        }
    }

    // Hard link preservation (-a / -d / --preserve=links)
    if (cfg.preserve_links && !cfg.sym_link && src_st->nlink > 1 && src_st->ino != 0) {
        const InodeKey key{src_st->dev, src_st->ino};
        if (auto it = state.hardlinks.find(key); it != state.hardlinks.end()) {
            if (dst_lst) {
                if (auto rem = remove_existing_dest(dst); !rem) {
                    coreutils::error_msg(prog, "{}", rem.error());
                    return false;
                }
            }
            if (auto hl = coreutils::platform::create_hard_link(it->second, dst); !hl) {
                coreutils::error_msg(prog, "{}", hl.error());
                return false;
            }
            if (cfg.verbose) {
                std::println("'{}' -> '{}'", src.string(), dst.string());
            }
            return true;
        }
        state.hardlinks.emplace(key, dst);
    }

    // -s / --symbolic-link
    if (cfg.sym_link) {
        if (dst_lst) {
            if (auto rem = remove_existing_dest(dst); !rem) {
                coreutils::error_msg(prog, "{}", rem.error());
                return false;
            }
        }
        if (auto sl = coreutils::platform::create_sym_link(src, dst); !sl) {
            coreutils::error_msg(prog, "{}", sl.error());
            return false;
        }
        if (cfg.verbose) {
            std::println("'{}' -> '{}'", src.string(), dst.string());
        }
        return true;
    }

    // -l / --link
    if (cfg.hard_link) {
        if (dst_lst) {
            if (auto rem = remove_existing_dest(dst); !rem) {
                coreutils::error_msg(prog, "{}", rem.error());
                return false;
            }
        }
        if (auto hl = coreutils::platform::create_hard_link(src, dst); !hl) {
            coreutils::error_msg(prog, "{}", hl.error());
            return false;
        }
        if (cfg.verbose) {
            std::println("'{}' -> '{}'", src.string(), dst.string());
        }
        return true;
    }

    // Symlink copy (when not dereferenced)
    if (src_st->is_lnk()) {
        std::error_code ec;
        const auto target = std::filesystem::read_symlink(src, ec);
        if (ec) {
            coreutils::error_msg(prog, "cannot read symbolic link '{}': {}", src.string(), ec.message());
            return false;
        }
        if (dst_lst) {
            if (auto rem = remove_existing_dest(dst); !rem) {
                coreutils::error_msg(prog, "{}", rem.error());
                return false;
            }
        }
        if (auto sl = coreutils::platform::create_sym_link(target, dst); !sl) {
            coreutils::error_msg(prog, "{}", sl.error());
            return false;
        }
        apply_preserved_attrs(dst, *src_st, cfg, true);
        if (cfg.verbose) {
            std::println("'{}' -> '{}'", src.string(), dst.string());
        }
        return true;
    }

    // FIFO copy (when -a / -R)
    if (src_st->is_fifo() && cfg.recursive) {
        if (dst_lst) {
            (void)remove_existing_dest(dst);
        }
        if (auto f = coreutils::platform::create_fifo(dst, src_st->mode & 07777U); !f) {
            coreutils::error_msg(prog, "{}", f.error());
            return false;
        }
        apply_preserved_attrs(dst, *src_st, cfg, false);
        if (cfg.verbose) {
            std::println("'{}' -> '{}'", src.string(), dst.string());
        }
        return true;
    }

    // Regular file (or dereferenced file) streaming copy
    if (auto res = stream_copy_file(src, dst, *src_st, cfg, dst_lst.has_value(), state.buf); !res) {
        coreutils::error_msg(prog, "{}", res.error());
        return false;
    }
    if (cfg.verbose) {
        std::println("'{}' -> '{}'", src.string(), dst.string());
    }
    return true;
}

std::expected<std::filesystem::path, std::string>
ensure_parents_under_dest(const std::filesystem::path& src,
                          const std::filesystem::path& dest_dir,
                          const Config& cfg) {
    // Strip root prefix so "/a/b/c" becomes relative "a/b/c" under dest_dir.
    std::filesystem::path rel = src.relative_path();
    std::filesystem::path parent_rel = rel.parent_path();

    std::filesystem::path cur_dst = dest_dir;
    std::filesystem::path cur_src = src.root_path();

    for (const auto& part : parent_rel) {
        if (part.empty() || part == ".") continue;
        cur_src /= part;
        cur_dst /= part;
        std::error_code ec;
        if (!std::filesystem::exists(cur_dst, ec)) {
            if (!std::filesystem::create_directory(cur_dst, ec) && ec) {
                return std::unexpected(std::format("cannot create directory '{}': {}", cur_dst.string(), ec.message()));
            }
            if (auto pst = coreutils::platform::stat_file(cur_src, true); pst) {
                apply_preserved_attrs(cur_dst, *pst, cfg, false);
            }
            if (cfg.verbose) {
                std::println("{} -> {}", cur_src.string(), cur_dst.string());
            }
        }
    }

    return dest_dir / rel;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "cp");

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
        coreutils::print_version("cp");
        return coreutils::exit_code::kSuccess;
    }

    Config cfg{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'a':
                cfg.recursive = true;
                cfg.deref = DerefMode::Never;
                cfg.preserve_mode = true;
                cfg.preserve_ownership = true;
                cfg.preserve_timestamps = true;
                cfg.preserve_links = true;
                break;
            case 'd':
                cfg.deref = DerefMode::Never;
                cfg.preserve_links = true;
                break;
            case 'f': cfg.force = true; break;
            case 'H': cfg.deref = DerefMode::CmdLine; break;
            case 'i': cfg.interactive = true; cfg.no_clobber = false; break;
            case 'l': cfg.hard_link = true; break;
            case 'L': cfg.deref = DerefMode::Always; break;
            case 'n': cfg.no_clobber = true; cfg.interactive = false; break;
            case 'P': cfg.deref = DerefMode::Never; break;
            case 'p':
                cfg.preserve_mode = true;
                cfg.preserve_ownership = true;
                cfg.preserve_timestamps = true;
                break;
            case kOptPreserve: {
                std::string err;
                if (!parse_preserve_list(opt.value.value_or(""), cfg, err)) {
                    coreutils::error_msg(prog, "{}", err);
                    coreutils::print_try_help(prog);
                    return coreutils::exit_code::kFailure;
                }
                break;
            }
            case kOptParents: cfg.parents = true; break;
            case 'r':
            case 'R': cfg.recursive = true; break;
            case 's': cfg.sym_link = true; break;
            case 't': cfg.target_dir = opt.value; break;
            case 'T': cfg.no_target_dir = true; break;
            case 'u': cfg.update = true; break;
            case 'v': cfg.verbose = true; break;
            default: break;
        }
    }

    if (cfg.hard_link && cfg.sym_link) {
        coreutils::error_msg(prog, "cannot make both hard and symbolic links");
        return coreutils::exit_code::kFailure;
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

    CopyState state{};
    int status = coreutils::exit_code::kSuccess;

    auto copy_into_dir = [&](const std::filesystem::path& dir, std::span<const std::string> sources) -> int {
        if (!is_existing_directory(dir)) {
            coreutils::error_msg(prog, "target '{}' is not a directory", dir.string());
            return coreutils::exit_code::kFailure;
        }
        int rc = coreutils::exit_code::kSuccess;
        for (const auto& s : sources) {
            const std::filesystem::path src(s);
            std::filesystem::path dst;
            if (cfg.parents) {
                auto prepared = ensure_parents_under_dest(src, dir, cfg);
                if (!prepared) {
                    coreutils::error_msg(prog, "{}", prepared.error());
                    rc = coreutils::exit_code::kFailure;
                    continue;
                }
                dst = std::move(*prepared);
            } else {
                dst = dir / basename_of(s);
            }
            if (!copy_entry(prog, src, dst, cfg, state, true)) {
                rc = coreutils::exit_code::kFailure;
            }
        }
        return rc;
    };

    if (cfg.target_dir) {
        return copy_into_dir(std::filesystem::path(*cfg.target_dir), ops);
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
        if (cfg.parents) {
            coreutils::error_msg(prog, "with --parents, the destination must be a directory");
            return coreutils::exit_code::kFailure;
        }
        return copy_entry(prog, std::filesystem::path(ops[0]), std::filesystem::path(ops[1]), cfg, state, true)
            ? coreutils::exit_code::kSuccess
            : coreutils::exit_code::kFailure;
    }

    if (cfg.parents || ops.size() > 2) {
        const std::filesystem::path dir(ops.back());
        if (cfg.parents && !is_existing_directory(dir)) {
            coreutils::error_msg(prog, "with --parents, the destination must be a directory");
            return coreutils::exit_code::kFailure;
        }
        return copy_into_dir(dir, std::span<const std::string>(ops.data(), ops.size() - 1));
    }

    // Exactly 2 operands, neither -t nor -T nor --parents.
    const std::filesystem::path dst(ops[1]);
    if (is_existing_directory(dst)) {
        const std::filesystem::path target = dst / basename_of(ops[0]);
        status = copy_entry(prog, std::filesystem::path(ops[0]), target, cfg, state, true)
            ? coreutils::exit_code::kSuccess
            : coreutils::exit_code::kFailure;
    } else {
        status = copy_entry(prog, std::filesystem::path(ops[0]), dst, cfg, state, true)
            ? coreutils::exit_code::kSuccess
            : coreutils::exit_code::kFailure;
    }

    return status;
}
