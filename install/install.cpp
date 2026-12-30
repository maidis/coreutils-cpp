// ============================================================================
// install - copy files and set attributes
// ============================================================================
//
// Utility overview:
//   Copies files (and creates directories) while setting POSIX permissions,
//   ownership, and timestamps. Supports directory creation mode (-d), leading
//   directory creation (-D), content+attribute comparison (-C), GNU backup
//   policies (-b/--backup), and target directory control (-t, -T).
//
// Key C++26 concepts & design:
//   - High-throughput 64 KiB chunked streaming copy and byte-for-byte
//     comparison via RAII coreutils::io::UniqueFile.
//   - Unlink-before-write replacement semantics so running executables are not
//     modified in place and hard links are cleanly broken.
//   - Cross-platform permissions, ownership, and nanosecond timestamp updates
//     via coreutils::platform::{set_permissions, change_owner, set_file_times}.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum OptId {
    kOptHelp = 256,
    kOptVersion,
    kOptBackup,
};

constexpr std::array<coreutils::args::OptionSpec, 17> kOptionSpecs = {{
    {'b', "",                    coreutils::args::ArgRequirement::None,     'b'},
    {'\0', "backup",             coreutils::args::ArgRequirement::Optional, kOptBackup},
    {'c', "",                    coreutils::args::ArgRequirement::None,     'c'},
    {'C', "compare",             coreutils::args::ArgRequirement::None,     'C'},
    {'d', "directory",           coreutils::args::ArgRequirement::None,     'd'},
    {'D', "",                    coreutils::args::ArgRequirement::None,     'D'},
    {'g', "group",               coreutils::args::ArgRequirement::Required, 'g'},
    {'m', "mode",                coreutils::args::ArgRequirement::Required, 'm'},
    {'o', "owner",               coreutils::args::ArgRequirement::Required, 'o'},
    {'p', "preserve-timestamps", coreutils::args::ArgRequirement::None,     'p'},
    {'s', "strip",               coreutils::args::ArgRequirement::None,     's'},
    {'S', "suffix",              coreutils::args::ArgRequirement::Required, 'S'},
    {'t', "target-directory",    coreutils::args::ArgRequirement::Required, 't'},
    {'T', "no-target-directory", coreutils::args::ArgRequirement::None,     'T'},
    {'v', "verbose",             coreutils::args::ArgRequirement::None,     'v'},
    {'\0', "help",               coreutils::args::ArgRequirement::None,     kOptHelp},
    {'\0', "version",            coreutils::args::ArgRequirement::None,     kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [-T] SOURCE DEST", prog);
    std::println("  or:  {} [OPTION]... SOURCE... DIRECTORY", prog);
    std::println("  or:  {} [OPTION]... -t DIRECTORY SOURCE...", prog);
    std::println("  or:  {} [OPTION]... -d DIRECTORY...", prog);
    std::println("");
    std::println("Copy files and set their permission modes, ownership, and timestamps.");
    std::println("");
    std::println("      --backup[=CONTROL]   make a backup of each existing destination file");
    std::println("  -b                       like --backup but does not accept an argument");
    std::println("  -c                       (ignored)");
    std::println("  -C, --compare            compare content of source and destination files,");
    std::println("                             skip modifying destination if unchanged");
    std::println("  -d, --directory          treat all arguments as directory names; create all");
    std::println("                             components of the specified directories");
    std::println("  -D                       create all leading components of DEST except the last,");
    std::println("                             or all components of --target-directory");
    std::println("  -g, --group=GROUP        set group ownership, instead of process' current group");
    std::println("  -m, --mode=MODE          set permission mode (as in chmod), instead of rwxr-xr-x");
    std::println("  -o, --owner=OWNER        set ownership (super-user only)");
    std::println("  -p, --preserve-timestamps  apply access/modification times of SOURCE to DEST");
    std::println("  -S, --suffix=SUFFIX      override the usual backup suffix (default '~')");
    std::println("  -t, --target-directory=DIRECTORY  copy all SOURCE arguments into DIRECTORY");
    std::println("  -T, --no-target-directory  treat DEST as a normal file");
    std::println("  -v, --verbose            print the name of each directory/file as processed");
    std::println("      --help               display this help and exit");
    std::println("      --version            output version information and exit");
}

enum class BackupMode {
    None,
    Simple,
    Numbered,
    Existing,
};

struct InstallConfig {
    bool dir_mode = false;
    bool create_leading = false;
    bool compare = false;
    bool preserve_timestamps = false;
    bool verbose = false;
    bool no_target_dir = false;
    BackupMode backup = BackupMode::None;
    std::string backup_suffix = "~";
    std::string mode_spec = "0755";
    bool explicit_mode = false;
    std::optional<std::uint32_t> owner_uid;
    std::optional<std::uint32_t> group_gid;
    std::optional<std::filesystem::path> target_dir;
};

std::expected<BackupMode, std::string> parse_backup_mode(std::string_view spec) {
    if (spec == "none" || spec == "off") return BackupMode::None;
    if (spec == "numbered" || spec == "t") return BackupMode::Numbered;
    if (spec == "existing" || spec == "nil") return BackupMode::Existing;
    if (spec == "simple" || spec == "never") return BackupMode::Simple;
    return std::unexpected(std::format("invalid backup type '{}'", spec));
}

std::expected<std::uint32_t, std::string> resolve_uid(std::string_view owner) {
    if (auto u = coreutils::platform::lookup_user_by_name(owner)) {
        return u->uid;
    }
    if (auto n = coreutils::parse::parse_uint64(owner)) {
        return static_cast<std::uint32_t>(*n);
    }
    return std::unexpected(std::format("invalid user '{}'", owner));
}

std::expected<std::uint32_t, std::string> resolve_gid(std::string_view group) {
    if (auto g = coreutils::platform::lookup_group_by_name(group)) {
        return g->gid;
    }
    if (auto n = coreutils::parse::parse_uint64(group)) {
        return static_cast<std::uint32_t>(*n);
    }
    return std::unexpected(std::format("invalid group '{}'", group));
}

std::filesystem::path make_backup_path(const std::filesystem::path& dst, const InstallConfig& cfg) {
    const std::string base = dst.string();
    auto numbered_path = [&]() {
        for (std::uint64_t n = 1;; ++n) {
            std::filesystem::path cand(std::format("{}.~{}~", base, n));
            std::error_code ec;
            if (!std::filesystem::exists(cand, ec)) return cand;
        }
    };

    if (cfg.backup == BackupMode::Numbered) {
        return numbered_path();
    }
    if (cfg.backup == BackupMode::Existing) {
        std::filesystem::path first(std::format("{}.~1~", base));
        std::error_code ec;
        if (std::filesystem::exists(first, ec)) {
            return numbered_path();
        }
    }
    return std::filesystem::path(base + cfg.backup_suffix);
}

bool create_dir_hierarchy(const std::filesystem::path& dir,
                          bool apply_final_attrs,
                          std::uint32_t dir_perm,
                          const InstallConfig& cfg,
                          std::string_view prog) {
    std::error_code ec;
    if (dir.empty()) return true;

    std::filesystem::path accum;
    std::vector<std::filesystem::path> created;
    for (const auto& part : dir) {
        accum /= part;
        if (accum.empty() || accum == "." || accum == "/" || accum == "\\") continue;
        if (!std::filesystem::exists(accum, ec)) {
            if (!std::filesystem::create_directory(accum, ec)) {
                coreutils::error_msg(prog, "cannot create directory '{}': {}", accum.string(), ec.message());
                return false;
            }
            created.push_back(accum);
            if (cfg.verbose) {
                std::println("{}: creating directory '{}'", prog, accum.string());
            }
        } else if (!std::filesystem::is_directory(accum, ec)) {
            coreutils::error_msg(prog, "cannot create directory '{}': File exists", accum.string());
            return false;
        }
    }

    // Apply permissions and ownership to the target directory in -d mode.
    if (apply_final_attrs) {
        if (cfg.owner_uid || cfg.group_gid) {
            if (auto r = coreutils::platform::change_owner(dir, cfg.owner_uid, cfg.group_gid); !r) {
                coreutils::error_msg(prog, "{}", r.error());
                return false;
            }
        }
        if (auto r = coreutils::platform::set_permissions(dir, dir_perm); !r) {
            coreutils::error_msg(prog, "{}", r.error());
            return false;
        }
    }
    return true;
}

bool files_have_same_content(const std::filesystem::path& a, const std::filesystem::path& b) {
    auto fa = coreutils::io::open_input(a.string(), true);
    auto fb = coreutils::io::open_input(b.string(), true);
    if (!fa || !fb) return false;

    std::array<std::uint8_t, coreutils::io::kBufferSize> buf_a{};
    std::array<std::uint8_t, coreutils::io::kBufferSize> buf_b{};

    for (;;) {
        const std::size_t na = std::fread(buf_a.data(), 1, buf_a.size(), fa->get());
        const std::size_t nb = std::fread(buf_b.data(), 1, buf_b.size(), fb->get());
        if (na != nb) return false;
        if (na == 0) return !std::ferror(fa->get()) && !std::ferror(fb->get());
        if (std::memcmp(buf_a.data(), buf_b.data(), na) != 0) return false;
    }
}

bool install_single_file(const std::filesystem::path& src,
                         const std::filesystem::path& dst,
                         std::uint32_t file_mode,
                         const InstallConfig& cfg,
                         std::string_view prog) {
    auto src_st = coreutils::platform::stat_file(src, true);
    if (!src_st) {
        coreutils::error_msg(prog, "cannot stat '{}': {}", src.string(), src_st.error());
        return false;
    }
    if (src_st->is_dir()) {
        coreutils::error_msg(prog, "omitting directory '{}'", src.string());
        return false;
    }

    if (cfg.create_leading && dst.has_parent_path()) {
        if (!create_dir_hierarchy(dst.parent_path(), false, 0755, cfg, prog)) {
            return false;
        }
    }

    auto dst_st = coreutils::platform::stat_file(dst, false);
    if (dst_st) {
        if (dst_st->is_dir()) {
            coreutils::error_msg(prog, "cannot overwrite directory '{}' with non-directory", dst.string());
            return false;
        }
        // Check if src and dst are the same file.
        if (src_st->ino != 0 && src_st->dev == dst_st->dev && src_st->ino == dst_st->ino) {
            coreutils::error_msg(prog, "'{}' and '{}' are the same file", src.string(), dst.string());
            return false;
        }

        // -C / --compare: skip update if content and target attributes already match.
        if (cfg.compare && dst_st->is_reg() && src_st->size == dst_st->size) {
            const bool mode_ok = (dst_st->mode & 07777U) == (file_mode & 07777U);
            const bool uid_ok = !cfg.owner_uid || dst_st->uid == *cfg.owner_uid;
            const bool gid_ok = !cfg.group_gid || dst_st->gid == *cfg.group_gid;
            if (mode_ok && uid_ok && gid_ok && files_have_same_content(src, dst)) {
                return true;
            }
        }

        std::error_code ec;
        if (cfg.backup != BackupMode::None) {
            const auto bpath = make_backup_path(dst, cfg);
            std::filesystem::rename(dst, bpath, ec);
            if (ec) {
                coreutils::error_msg(prog, "cannot backup '{}': {}", dst.string(), ec.message());
                return false;
            }
            if (cfg.verbose) {
                std::println("'{}' -> '{}' (backup: '{}')", src.string(), dst.string(), bpath.string());
            }
        } else {
            // GNU install unlinks an existing target before writing a fresh file.
            std::filesystem::remove(dst, ec);
            if (ec) {
                coreutils::error_msg(prog, "cannot remove '{}': {}", dst.string(), ec.message());
                return false;
            }
        }
    }

    // Stream copy using 64 KiB buffer.
    auto in = coreutils::io::open_input(src.string(), true);
    if (!in) {
        coreutils::error_msg(prog, "cannot open '{}' for reading: {}", src.string(), in.error());
        return false;
    }
    auto out = coreutils::io::open_output(dst.string(), true, false);
    if (!out) {
        coreutils::error_msg(prog, "cannot create regular file '{}': {}", dst.string(), out.error());
        return false;
    }

    std::array<std::byte, coreutils::io::kBufferSize> buf{};
    for (;;) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), in->get());
        if (n > 0) {
            if (auto w = coreutils::io::write_all(out->get(), std::span<const std::byte>(buf.data(), n)); !w) {
                coreutils::error_msg(prog, "error writing '{}': {}", dst.string(), w.error());
                return false;
            }
        }
        if (n < buf.size()) {
            if (std::ferror(in->get())) {
                coreutils::error_msg(prog, "error reading '{}'", src.string());
                return false;
            }
            break;
        }
    }

    out->reset(); // Flush and close before applying metadata.

    if (cfg.owner_uid || cfg.group_gid) {
        if (auto r = coreutils::platform::change_owner(dst, cfg.owner_uid, cfg.group_gid); !r) {
            coreutils::error_msg(prog, "{}", r.error());
            return false;
        }
    }

    if (auto r = coreutils::platform::set_permissions(dst, file_mode); !r) {
        coreutils::error_msg(prog, "{}", r.error());
        return false;
    }

    if (cfg.preserve_timestamps) {
        const coreutils::platform::TimeSpec at{src_st->atime_sec, src_st->atime_nsec};
        const coreutils::platform::TimeSpec mt{src_st->mtime_sec, src_st->mtime_nsec};
        if (auto r = coreutils::platform::set_file_times(dst, at, mt); !r) {
            coreutils::error_msg(prog, "{}", r.error());
            return false;
        }
    }

    if (cfg.verbose && !(dst_st && cfg.backup != BackupMode::None)) {
        std::println("'{}' -> '{}'", src.string(), dst.string());
    }
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "install");

    auto parsed = coreutils::args::parse(argc, argv, kOptionSpecs);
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
        coreutils::print_version("install");
        return coreutils::exit_code::kSuccess;
    }

    InstallConfig cfg;
    if (auto env_suf = coreutils::platform::get_env_var("SIMPLE_BACKUP_SUFFIX"); env_suf && !env_suf->empty()) {
        cfg.backup_suffix = *env_suf;
    }

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'b': cfg.backup = BackupMode::Simple; break;
            case kOptBackup:
                if (opt.value) {
                    auto bm = parse_backup_mode(*opt.value);
                    if (!bm) {
                        coreutils::error_msg(prog, "{}", bm.error());
                        coreutils::print_try_help(prog);
                        return coreutils::exit_code::kFailure;
                    }
                    cfg.backup = *bm;
                } else {
                    cfg.backup = BackupMode::Existing;
                }
                break;
            case 'c': break; // Ignored for historical compatibility.
            case 'C': cfg.compare = true; break;
            case 'd': cfg.dir_mode = true; break;
            case 'D': cfg.create_leading = true; break;
            case 'g': {
                auto g = resolve_gid(*opt.value);
                if (!g) {
                    coreutils::error_msg(prog, "{}", g.error());
                    return coreutils::exit_code::kFailure;
                }
                cfg.group_gid = *g;
                break;
            }
            case 'm':
                cfg.mode_spec = *opt.value;
                cfg.explicit_mode = true;
                break;
            case 'o': {
                auto u = resolve_uid(*opt.value);
                if (!u) {
                    coreutils::error_msg(prog, "{}", u.error());
                    return coreutils::exit_code::kFailure;
                }
                cfg.owner_uid = *u;
                break;
            }
            case 'p': cfg.preserve_timestamps = true; break;
            case 's': break; // Accepted for GNU CLI compatibility.
            case 'S':
                cfg.backup_suffix = *opt.value;
                if (cfg.backup == BackupMode::None) cfg.backup = BackupMode::Simple;
                break;
            case 't': cfg.target_dir = std::filesystem::path(*opt.value); break;
            case 'T': cfg.no_target_dir = true; break;
            case 'v': cfg.verbose = true; break;
            default: break;
        }
    }

    if (cfg.dir_mode && (cfg.target_dir.has_value() || cfg.no_target_dir)) {
        coreutils::error_msg(prog, "cannot combine -d with -t or -T");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (cfg.target_dir.has_value() && cfg.no_target_dir) {
        coreutils::error_msg(prog, "cannot combine --target-directory (-t) and --no-target-directory (-T)");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    auto mode_val = coreutils::parse::apply_chmod_mode(cfg.mode_spec, 0, cfg.dir_mode, 0);
    if (!mode_val) {
        coreutils::error_msg(prog, "{}", mode_val.error());
        return coreutils::exit_code::kFailure;
    }
    const std::uint32_t perm = *mode_val;

    if (parsed->operands.empty()) {
        coreutils::error_msg(prog, "missing file operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    int exit_status = coreutils::exit_code::kSuccess;

    // Mode 1: -d / --directory
    if (cfg.dir_mode) {
        for (const auto& dir_str : parsed->operands) {
            if (!create_dir_hierarchy(std::filesystem::path(dir_str), true, perm, cfg, prog)) {
                exit_status = coreutils::exit_code::kFailure;
            }
        }
        return exit_status;
    }

    // Mode 2: -t / --target-directory
    if (cfg.target_dir) {
        const auto& tdir = *cfg.target_dir;
        std::error_code ec;
        if (!std::filesystem::exists(tdir, ec)) {
            if (cfg.create_leading) {
                if (!create_dir_hierarchy(tdir, false, 0755, cfg, prog)) {
                    return coreutils::exit_code::kFailure;
                }
            } else {
                coreutils::error_msg(prog, "target '{}' is not a directory", tdir.string());
                return coreutils::exit_code::kFailure;
            }
        } else if (!std::filesystem::is_directory(tdir, ec)) {
            coreutils::error_msg(prog, "target '{}' is not a directory", tdir.string());
            return coreutils::exit_code::kFailure;
        }

        for (const auto& src_str : parsed->operands) {
            const std::filesystem::path src(src_str);
            const std::filesystem::path dst = tdir / src.filename();
            if (!install_single_file(src, dst, perm, cfg, prog)) {
                exit_status = coreutils::exit_code::kFailure;
            }
        }
        return exit_status;
    }

    // Mode 3: SOURCE... DEST
    if (parsed->operands.size() < 2) {
        coreutils::error_msg(prog, "missing destination file operand after '{}'", parsed->operands[0]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const std::filesystem::path last(parsed->operands.back());
    std::error_code ec;
    const bool dest_is_dir = !cfg.no_target_dir && std::filesystem::is_directory(last, ec);

    if (parsed->operands.size() > 2 && !dest_is_dir) {
        coreutils::error_msg(prog, "target '{}' is not a directory", last.string());
        return coreutils::exit_code::kFailure;
    }

    if (dest_is_dir) {
        for (std::size_t i = 0; i + 1 < parsed->operands.size(); ++i) {
            const std::filesystem::path src(parsed->operands[i]);
            const std::filesystem::path dst = last / src.filename();
            if (!install_single_file(src, dst, perm, cfg, prog)) {
                exit_status = coreutils::exit_code::kFailure;
            }
        }
    } else {
        const std::filesystem::path src(parsed->operands[0]);
        if (!install_single_file(src, last, perm, cfg, prog)) {
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
