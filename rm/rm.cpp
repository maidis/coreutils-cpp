// rm - remove files or directories
//
// Modern C++26 concepts used:
//   - Scoped enum InteractiveMode with GNU last-one-wins option parsing (-f, -i, -I)
//   - std::expected / std::filesystem recursive post-order directory traversal
//   - Device/inode root protection (--preserve-root default on, --no-preserve-root)
//
// Algorithm design:
//   Guards against dangerous paths ("/", ".", "..") before touching the filesystem.
//   Supports -f/--force, -i (always prompt), -I (prompt once for >3 args or -r),
//   write-protected TTY prompting, -d/--dir for empty directories, -r/-R/--recursive
//   post-order traversal without following symlinks, and --one-file-system.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <iostream>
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
#  include <unistd.h>
#endif

namespace {

using coreutils::args::ArgRequirement;
using coreutils::args::OptionSpec;

enum OptId : int {
    kOptHelp = 256,
    kOptVersion,
    kOptInteractive,
    kOptPreserveRoot,
    kOptNoPreserveRoot,
    kOptOneFileSystem,
};

constexpr std::array<OptionSpec, 13> kOptions{{
    {'f', "force", ArgRequirement::None, 'f'},
    {'i', {}, ArgRequirement::None, 'i'},
    {'I', {}, ArgRequirement::None, 'I'},
    {'\0', "interactive", ArgRequirement::Optional, kOptInteractive},
    {'\0', "one-file-system", ArgRequirement::None, kOptOneFileSystem},
    {'\0', "no-preserve-root", ArgRequirement::None, kOptNoPreserveRoot},
    {'\0', "preserve-root", ArgRequirement::Optional, kOptPreserveRoot},
    {'r', "recursive", ArgRequirement::None, 'r'},
    {'R', {}, ArgRequirement::None, 'R'},
    {'d', "dir", ArgRequirement::None, 'd'},
    {'v', "verbose", ArgRequirement::None, 'v'},
    {'\0', "help", ArgRequirement::None, kOptHelp},
    {'\0', "version", ArgRequirement::None, kOptVersion},
}};

enum class InteractiveMode {
    Default, // Prompt only on write-protected files when stdin is a TTY
    Never,   // -f / --interactive=never
    Once,    // -I / --interactive=once
    Always,  // -i / --interactive=always
};

struct Config {
    bool force = false;
    bool recursive = false;
    bool remove_empty_dirs = false;
    bool verbose = false;
    bool preserve_root = true;
    bool preserve_root_all = false;
    bool one_file_system = false;
    bool stdin_is_tty = false;
    InteractiveMode interactive = InteractiveMode::Default;
    std::optional<std::pair<std::uint64_t, std::uint64_t>> root_dev_ino;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Remove (unlink) the FILE(s).");
    std::println("");
    std::println("  -f, --force           ignore nonexistent files and arguments, never prompt");
    std::println("  -i                    prompt before every removal");
    std::println("  -I                    prompt once before removing more than three files, or");
    std::println("                          when removing recursively; less intrusive than -i,");
    std::println("                          while still giving protection against most mistakes");
    std::println("      --interactive[=WHEN]  prompt according to WHEN: never, once (-I), or");
    std::println("                          always (-i); without WHEN, prompt always");
    std::println("      --one-file-system  when removing a hierarchy recursively, skip any");
    std::println("                          directory that is on a file system different from");
    std::println("                          that of the corresponding command line argument");
    std::println("      --no-preserve-root  do not treat '/' specially");
    std::println("      --preserve-root[=all]  do not remove '/' (default);");
    std::println("                          with 'all', reject any command line argument");
    std::println("                          on a separate device from its parent");
    std::println("  -r, -R, --recursive   remove directories and their contents recursively");
    std::println("  -d, --dir             remove empty directories");
    std::println("  -v, --verbose         explain what is being done");
    std::println("      --help            display this help and exit");
    std::println("      --version         output version information and exit");
}

bool prompt_yes(std::string_view prompt) {
    std::print(stderr, "{}", prompt);
    std::fflush(stderr);
    std::string line;
    if (!std::getline(std::cin, line)) return false;
    return !line.empty() && (line[0] == 'y' || line[0] == 'Y');
}

std::string strip_trailing_slashes(std::string_view raw) {
    if (raw.empty()) return {};
    std::size_t end = raw.size();
    while (end > 1 && (raw[end - 1] == '/' || raw[end - 1] == '\\')) {
#if defined(_WIN32)
        if (end == 3 && raw[1] == ':') break;
#endif
        --end;
    }
    return std::string(raw.substr(0, end));
}

bool is_dot_or_dotdot_leaf(std::string_view raw) {
    const std::string trimmed = strip_trailing_slashes(raw);
    if (trimmed == "." || trimmed == "..") return true;
    const std::size_t slash = trimmed.find_last_of("/\\");
    if (slash == std::string::npos) return false;
    const std::string_view leaf = std::string_view(trimmed).substr(slash + 1);
    return leaf == "." || leaf == "..";
}

bool is_root_path(const std::filesystem::path& path,
                  const coreutils::platform::FileStat& st,
                  const Config& cfg) {
    const std::string s = strip_trailing_slashes(path.string());
    if (s == "/") return true;
#if defined(_WIN32)
    (void)st;
    (void)cfg;
    if (s.size() == 3 && s[1] == ':' && (s[2] == '\\' || s[2] == '/')) return true;
    return false;
#else
    if (cfg.root_dev_ino && st.dev == cfg.root_dev_ino->first && st.ino == cfg.root_dev_ino->second) {
        return true;
    }
    return false;
#endif
}

std::string describe_file(const coreutils::platform::FileStat& st, bool is_empty_dir = false) {
    if (st.is_lnk()) return "symbolic link";
    if (st.is_dir()) return is_empty_dir ? "directory" : "directory";
    if (st.is_reg()) return st.size == 0 ? "regular empty file" : "regular file";
    if (st.is_fifo()) return "fifo";
    if (st.is_sock()) return "socket";
    if (st.is_chr()) return "character special file";
    if (st.is_blk()) return "block special file";
    return "file";
}

bool is_write_protected(const std::filesystem::path& path, const coreutils::platform::FileStat& st) noexcept {
    if (st.is_lnk()) return false;
#if defined(_WIN32)
    const DWORD attrs = GetFileAttributesW(path.wstring().c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY) != 0;
#else
    if (::access(path.c_str(), W_OK) != 0 && errno == EACCES) {
        return true;
    }
    return false;
#endif
}

std::expected<void, std::string> unlink_non_dir(const std::filesystem::path& path) {
#if defined(_WIN32)
    const auto wpath = path.wstring();
    DWORD attrs = GetFileAttributesW(wpath.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
        SetFileAttributesW(wpath.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
    }
    if (!DeleteFileW(wpath.c_str())) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        if (ec) {
            return std::unexpected(std::format("cannot remove '{}': {}", path.string(), ec.message()));
        }
    }
    return {};
#else
    if (::unlink(path.c_str()) != 0) {
        return std::unexpected(std::format("cannot remove '{}': {}", path.string(),
                                           coreutils::io::errno_message(errno)));
    }
    return {};
#endif
}

std::expected<void, std::string> remove_empty_dir(const std::filesystem::path& path) {
#if defined(_WIN32)
    const auto wpath = path.wstring();
    DWORD attrs = GetFileAttributesW(wpath.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
        SetFileAttributesW(wpath.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
    }
    if (!RemoveDirectoryW(wpath.c_str())) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        if (ec) {
            return std::unexpected(std::format("cannot remove '{}': {}", path.string(), ec.message()));
        }
    }
    return {};
#else
    if (::rmdir(path.c_str()) != 0) {
        return std::unexpected(std::format("cannot remove '{}': {}", path.string(),
                                           coreutils::io::errno_message(errno)));
    }
    return {};
#endif
}

bool remove_entry(std::string_view prog,
                  const std::filesystem::path& path,
                  const Config& cfg,
                  std::optional<std::uint64_t> starting_dev,
                  bool is_cmdline_arg) {
    auto st = coreutils::platform::stat_file(path, false);
    if (!st) {
        if (cfg.force) return true;
        coreutils::error_msg(prog, "cannot remove '{}': No such file or directory", path.string());
        return false;
    }

    if (cfg.preserve_root && is_root_path(path, *st, cfg)) {
        coreutils::error_msg(prog, "it is dangerous to operate recursively on '{}'", path.string());
        coreutils::error_msg(prog, "use --no-preserve-root to override this failsafe");
        return false;
    }

    if (cfg.preserve_root && cfg.preserve_root_all && is_cmdline_arg) {
        std::filesystem::path parent = path.parent_path();
        if (parent.empty()) parent = ".";
        if (auto pst = coreutils::platform::stat_file(parent, true); pst && pst->dev != st->dev) {
            coreutils::error_msg(prog, "skipping '{}', since it's on a different device", path.string());
            return false;
        }
    }

    if (!st->is_dir()) {
        const bool wp = !cfg.force && cfg.interactive != InteractiveMode::Never &&
                        cfg.stdin_is_tty && is_write_protected(path, *st);
        if (cfg.interactive == InteractiveMode::Always || wp) {
            const std::string prompt = wp
                ? std::format("{}: remove write-protected {} '{}'? ", prog, describe_file(*st), path.string())
                : std::format("{}: remove {} '{}'? ", prog, describe_file(*st), path.string());
            if (!prompt_yes(prompt)) {
                return true;
            }
        }
        if (auto res = unlink_non_dir(path); !res) {
            coreutils::error_msg(prog, "{}", res.error());
            return false;
        }
        if (cfg.verbose) {
            std::println("removed '{}'", path.string());
        }
        return true;
    }

    // Directory handling
    if (!cfg.recursive) {
        if (!cfg.remove_empty_dirs) {
            coreutils::error_msg(prog, "cannot remove '{}': Is a directory", path.string());
            return false;
        }
        const bool wp = !cfg.force && cfg.interactive != InteractiveMode::Never &&
                        cfg.stdin_is_tty && is_write_protected(path, *st);
        if (cfg.interactive == InteractiveMode::Always || wp) {
            const std::string prompt = wp
                ? std::format("{}: remove write-protected directory '{}'? ", prog, path.string())
                : std::format("{}: remove directory '{}'? ", prog, path.string());
            if (!prompt_yes(prompt)) {
                return true;
            }
        }
        if (auto res = remove_empty_dir(path); !res) {
            coreutils::error_msg(prog, "{}", res.error());
            return false;
        }
        if (cfg.verbose) {
            std::println("removed directory '{}'", path.string());
        }
        return true;
    }

    // Recursive directory removal
    if (cfg.one_file_system && starting_dev && st->dev != *starting_dev) {
        coreutils::error_msg(prog, "skipping '{}', since it's on a different device", path.string());
        return false;
    }

    const std::uint64_t dev_anchor = starting_dev.value_or(st->dev);

    std::error_code ec;
    std::vector<std::filesystem::path> children;
    for (auto it = std::filesystem::directory_iterator(path, ec);
         !ec && it != std::filesystem::directory_iterator{};
         it.increment(ec)) {
        children.push_back(it->path());
    }

    if (ec) {
        coreutils::error_msg(prog, "cannot open directory '{}': {}", path.string(), ec.message());
        return false;
    }

    const bool wp = !cfg.force && cfg.interactive != InteractiveMode::Never &&
                    cfg.stdin_is_tty && is_write_protected(path, *st);

    if (!children.empty()) {
        if (cfg.interactive == InteractiveMode::Always || wp) {
            const std::string prompt = wp
                ? std::format("{}: descend into write-protected directory '{}'? ", prog, path.string())
                : std::format("{}: descend into directory '{}'? ", prog, path.string());
            if (!prompt_yes(prompt)) {
                return true;
            }
        }
    }

    bool all_ok = true;
    for (const auto& child : children) {
        if (!remove_entry(prog, child, cfg, dev_anchor, false)) {
            all_ok = false;
        }
    }

    if (cfg.interactive == InteractiveMode::Always || (children.empty() && wp)) {
        const std::string prompt = wp
            ? std::format("{}: remove write-protected directory '{}'? ", prog, path.string())
            : std::format("{}: remove directory '{}'? ", prog, path.string());
        if (!prompt_yes(prompt)) {
            return all_ok;
        }
    }

    if (auto res = remove_empty_dir(path); !res) {
        // If children were skipped interactively, rmdir will fail with ENOTEMPTY; only error if not skipped.
        if (all_ok) {
            coreutils::error_msg(prog, "{}", res.error());
            return false;
        }
        return false;
    }

    if (cfg.verbose) {
        std::println("removed directory '{}'", path.string());
    }
    return all_ok;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "rm");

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
        coreutils::print_version("rm");
        return coreutils::exit_code::kSuccess;
    }

    Config cfg{};
    cfg.stdin_is_tty = coreutils::platform::is_tty(0);

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'f':
                cfg.force = true;
                cfg.interactive = InteractiveMode::Never;
                break;
            case 'i':
                cfg.force = false;
                cfg.interactive = InteractiveMode::Always;
                break;
            case 'I':
                cfg.force = false;
                cfg.interactive = InteractiveMode::Once;
                break;
            case kOptInteractive: {
                const std::string_view w = opt.value ? std::string_view(*opt.value) : "always";
                if (w == "never" || w == "no" || w == "none") {
                    cfg.interactive = InteractiveMode::Never;
                } else if (w == "once") {
                    cfg.force = false;
                    cfg.interactive = InteractiveMode::Once;
                } else if (w == "always" || w == "yes") {
                    cfg.force = false;
                    cfg.interactive = InteractiveMode::Always;
                } else {
                    coreutils::error_msg(prog, "invalid argument '{}' for '--interactive'", w);
                    coreutils::print_try_help(prog);
                    return coreutils::exit_code::kFailure;
                }
                break;
            }
            case 'r':
            case 'R':
                cfg.recursive = true;
                break;
            case 'd':
                cfg.remove_empty_dirs = true;
                break;
            case 'v':
                cfg.verbose = true;
                break;
            case kOptOneFileSystem:
                cfg.one_file_system = true;
                break;
            case kOptNoPreserveRoot:
                cfg.preserve_root = false;
                cfg.preserve_root_all = false;
                break;
            case kOptPreserveRoot:
                cfg.preserve_root = true;
                if (opt.value) {
                    if (*opt.value == "all") {
                        cfg.preserve_root_all = true;
                    } else {
                        coreutils::error_msg(prog, "unrecognized '--preserve-root' argument: '{}'", *opt.value);
                        return coreutils::exit_code::kFailure;
                    }
                }
                break;
            default:
                break;
        }
    }

    if (parsed->operands.empty()) {
        if (cfg.force) {
            return coreutils::exit_code::kSuccess;
        }
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (cfg.preserve_root) {
#if !defined(_WIN32)
        if (auto root_st = coreutils::platform::stat_file("/", true)) {
            cfg.root_dev_ino = {root_st->dev, root_st->ino};
        }
#endif
    }

    // Handle -I (--interactive=once) prompt.
    if (cfg.interactive == InteractiveMode::Once &&
        (cfg.recursive || parsed->operands.size() > 3)) {
        const std::size_t n = parsed->operands.size();
        const std::string prompt = cfg.recursive
            ? std::format("{}: remove {} {} recursively? ", prog, n, n == 1 ? "argument" : "arguments")
            : std::format("{}: remove {} {}? ", prog, n, n == 1 ? "argument" : "arguments");
        if (!prompt_yes(prompt)) {
            return coreutils::exit_code::kSuccess;
        }
    }

    int status = coreutils::exit_code::kSuccess;
    for (const auto& arg : parsed->operands) {
        if (is_dot_or_dotdot_leaf(arg)) {
            coreutils::error_msg(prog, "refusing to remove '.' or '..' directory: skipping '{}'", arg);
            status = coreutils::exit_code::kFailure;
            continue;
        }
        if (!remove_entry(prog, std::filesystem::path(arg), cfg, std::nullopt, true)) {
            status = coreutils::exit_code::kFailure;
        }
    }

    return status;
}
