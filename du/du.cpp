// ============================================================================
// du - estimate file space usage
// ============================================================================
//
// Utility overview:
//   Recursively summarizes device usage (allocated blocks) or apparent byte
//   sizes for files and directory trees. Deduplicates hard-linked files by
//   (dev, ino) to avoid double-counting shared storage, and detects directory
//   cycles when dereferencing symbolic links (-L).
//
// Key C++26 concepts & design:
//   - Post-order DFS traversal returning both subtree totals and direct sizes
//     (enabling -S/--separate-dirs alongside accurate -c/--total).
//   - Custom hashable DevIno key in std::unordered_set for O(1) hard-link
//     deduplication and active-path symlink cycle prevention.
//   - Portable file metadata via coreutils::platform::stat_file and human
//     scaling via coreutils::human::format_size / scale_blocks.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/human.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cctype>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <limits>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace {

enum OptId {
    kOptHelp = 256,
    kOptVersion,
    kOptSi,
    kOptApparentSize,
};

constexpr std::array<coreutils::args::OptionSpec, 21> kOptionSpecs = {{
    {'a', "all",              coreutils::args::ArgRequirement::None,     'a'},
    {'b', "bytes",            coreutils::args::ArgRequirement::None,     'b'},
    {'B', "block-size",       coreutils::args::ArgRequirement::Required, 'B'},
    {'c', "total",            coreutils::args::ArgRequirement::None,     'c'},
    {'d', "max-depth",        coreutils::args::ArgRequirement::Required, 'd'},
    {'D', "dereference-args", coreutils::args::ArgRequirement::None,     'D'},
    {'H', "",                 coreutils::args::ArgRequirement::None,     'H'},
    {'h', "human-readable",   coreutils::args::ArgRequirement::None,     'h'},
    {'k', "",                 coreutils::args::ArgRequirement::None,     'k'},
    {'l', "count-links",      coreutils::args::ArgRequirement::None,     'l'},
    {'L', "dereference",      coreutils::args::ArgRequirement::None,     'L'},
    {'m', "",                 coreutils::args::ArgRequirement::None,     'm'},
    {'P', "no-dereference",   coreutils::args::ArgRequirement::None,     'P'},
    {'s', "summarize",        coreutils::args::ArgRequirement::None,     's'},
    {'S', "separate-dirs",    coreutils::args::ArgRequirement::None,     'S'},
    {'x', "one-file-system",  coreutils::args::ArgRequirement::None,     'x'},
    {'0', "null",             coreutils::args::ArgRequirement::None,     '0'},
    {'\0', "si",              coreutils::args::ArgRequirement::None,     kOptSi},
    {'\0', "apparent-size",   coreutils::args::ArgRequirement::None,     kOptApparentSize},
    {'\0', "help",            coreutils::args::ArgRequirement::None,     kOptHelp},
    {'\0', "version",         coreutils::args::ArgRequirement::None,     kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Summarize device usage of the set of FILEs, recursively for directories.");
    std::println("");
    std::println("  -0, --null            end each output line with NUL, not newline");
    std::println("  -a, --all             write counts for all files, not just directories");
    std::println("      --apparent-size   print apparent sizes rather than device usage");
    std::println("  -B, --block-size=SIZE scale sizes by SIZE before printing them");
    std::println("  -b, --bytes           equivalent to '--apparent-size --block-size=1'");
    std::println("  -c, --total           produce a grand total");
    std::println("  -d, --max-depth=N     print the total for a directory (or file, with --all)");
    std::println("                          only if it is N or fewer levels below the argument");
    std::println("  -h, --human-readable  print sizes in human readable format (e.g., 1K 234M 2G)");
    std::println("      --si              like -h, but use powers of 1000 not 1024");
    std::println("  -k                    like --block-size=1K");
    std::println("  -l, --count-links     count sizes many times if hard linked");
    std::println("  -L, --dereference     dereference all symbolic links");
    std::println("  -m                    like --block-size=1M");
    std::println("  -P, --no-dereference  don't follow any symbolic links (this is the default)");
    std::println("  -S, --separate-dirs   for directories do not include size of subdirectories");
    std::println("  -s, --summarize       display only a total for each argument");
    std::println("  -x, --one-file-system skip directories on different file systems");
    std::println("      --help            display this help and exit");
    std::println("      --version         output version information and exit");
}

struct DevIno {
    std::uint64_t dev = 0;
    std::uint64_t ino = 0;
    bool operator==(const DevIno&) const = default;
};

struct DevInoHash {
    std::size_t operator()(const DevIno& k) const noexcept {
        const std::size_t h1 = std::hash<std::uint64_t>{}(k.dev);
        const std::size_t h2 = std::hash<std::uint64_t>{}(k.ino);
        return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
    }
};

enum class ScaleMode {
    BlockSize,
    HumanBinary,
    HumanSi,
};

struct DuConfig {
    bool all = false;
    bool apparent_size = false;
    bool total = false;
    bool dereference_all = false;
    bool dereference_args = false;
    bool count_links = false;
    bool summarize = false;
    bool separate_dirs = false;
    bool one_file_system = false;
    bool null_delim = false;
    std::optional<std::uint64_t> max_depth;
    ScaleMode scale_mode = ScaleMode::BlockSize;
    std::uint64_t block_size = 1024;
};

std::expected<std::uint64_t, std::string> parse_block_size(std::string_view spec) {
    if (spec.empty()) return std::unexpected("invalid --block-size argument ''");
    std::string normalized;
    if (!std::isdigit(static_cast<unsigned char>(spec[0])) && spec[0] != '+') {
        normalized = "1";
        normalized.append(spec);
    } else {
        normalized.assign(spec);
    }
    auto val = coreutils::parse::parse_size(normalized);
    if (!val || *val == 0) {
        return std::unexpected(std::format("invalid --block-size argument '{}'", spec));
    }
    return *val;
}

std::string format_usage(std::uint64_t bytes, const DuConfig& cfg) {
    if (cfg.scale_mode == ScaleMode::HumanBinary) {
        return coreutils::human::format_size(bytes, {.si = false, .round_up = true});
    }
    if (cfg.scale_mode == ScaleMode::HumanSi) {
        return coreutils::human::format_size(bytes, {.si = true, .round_up = true});
    }
    return std::to_string(coreutils::human::scale_blocks(bytes, cfg.block_size, true));
}

class DuWalker {
public:
    DuWalker(std::string_view prog, const DuConfig& cfg) : prog_(prog), cfg_(cfg) {}

    std::uint64_t walk_root(const std::string& raw_path) {
        const std::filesystem::path p(raw_path);
        const bool follow = cfg_.dereference_all || cfg_.dereference_args;
        auto st = coreutils::platform::stat_file(p, follow);
        if (!st) {
            std::string_view reason = st.error();
            if (const auto pos = reason.find(": "); pos != std::string_view::npos) reason.remove_prefix(pos + 2);
            coreutils::error_msg(prog_, "cannot access '{}': {}", raw_path, reason);
            had_error_ = true;
            return 0;
        }
        return walk_entry(p, raw_path, *st, st->dev, 0);
    }

    void print_entry(std::uint64_t bytes, std::string_view display_path) const {
        const char delim = cfg_.null_delim ? '\0' : '\n';
        std::print("{}\t{}{}", format_usage(bytes, cfg_), display_path, delim);
    }

    [[nodiscard]] bool had_error() const noexcept { return had_error_; }

private:
    std::uint64_t entry_bytes(const coreutils::platform::FileStat& st) const noexcept {
        if (cfg_.apparent_size) {
            return st.size;
        }
        return st.blocks * 512ULL;
    }

    std::uint64_t walk_entry(const std::filesystem::path& path,
                             const std::string& display_path,
                             const coreutils::platform::FileStat& st,
                             std::uint64_t root_dev,
                             std::uint64_t depth) {
        if (cfg_.one_file_system && depth > 0 && st.dev != root_dev) {
            return 0;
        }

        const DevIno key{st.dev, st.ino};

        // Deduplicate hard-linked non-directories (and directories when dereferencing).
        if (!st.is_dir()) {
            if (!cfg_.count_links && st.ino != 0 && st.nlink > 1) {
                if (!seen_files_.insert(key).second) {
                    return 0;
                }
            }
            const std::uint64_t sz = entry_bytes(st);
            const bool should_print =
                (depth == 0) ||
                (cfg_.all && !cfg_.summarize && (!cfg_.max_depth || depth <= *cfg_.max_depth));
            if (should_print) {
                print_entry(sz, display_path);
            }
            return sz;
        }

        // Prevent symlink cycles when traversing directories.
        if (st.ino != 0 && !active_dirs_.insert(key).second) {
            coreutils::error_msg(prog_, "WARNING: Circular directory structure at '{}'", display_path);
            had_error_ = true;
            return 0;
        }

        std::uint64_t own_size = entry_bytes(st);
        std::uint64_t direct_files_size = own_size;
        std::uint64_t subtree_size = own_size;

        std::error_code ec;
        std::filesystem::directory_iterator it(
            path, std::filesystem::directory_options::none, ec);
        if (ec) {
            coreutils::error_msg(prog_, "cannot read directory '{}': {}", display_path, ec.message());
            had_error_ = true;
        } else {
            for (auto end = std::filesystem::directory_iterator{}; it != end; it.increment(ec)) {
                if (ec) {
                    coreutils::error_msg(prog_, "cannot read directory '{}': {}", display_path, ec.message());
                    had_error_ = true;
                    ec.clear();
                    continue;
                }
                const auto child_path = it->path();
                std::string child_display = display_path;
                if (!child_display.empty() && child_display.back() != '/' && child_display.back() != '\\') {
                    child_display.push_back('/');
                }
                child_display += child_path.filename().string();

                auto child_st = coreutils::platform::stat_file(child_path, cfg_.dereference_all);
                if (!child_st) {
                    std::string_view reason = child_st.error();
                    if (const auto pos = reason.find(": "); pos != std::string_view::npos) reason.remove_prefix(pos + 2);
                    coreutils::error_msg(prog_, "cannot access '{}': {}", child_display, reason);
                    had_error_ = true;
                    continue;
                }
                const std::uint64_t child_bytes =
                    walk_entry(child_path, child_display, *child_st, root_dev, depth + 1);
                subtree_size += child_bytes;
                if (!child_st->is_dir()) {
                    direct_files_size += child_bytes;
                }
            }
        }

        if (st.ino != 0) {
            active_dirs_.erase(key);
        }

        const bool within_depth =
            cfg_.summarize ? (depth == 0) : (!cfg_.max_depth || depth <= *cfg_.max_depth);
        if (within_depth) {
            const std::uint64_t reported = cfg_.separate_dirs ? direct_files_size : subtree_size;
            print_entry(reported, display_path);
        }

        return subtree_size;
    }

    std::string_view prog_;
    const DuConfig& cfg_;
    std::unordered_set<DevIno, DevInoHash> seen_files_;
    std::unordered_set<DevIno, DevInoHash> active_dirs_;
    bool had_error_ = false;
};

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "du");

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
        coreutils::print_version("du");
        return coreutils::exit_code::kSuccess;
    }

    DuConfig cfg;
    if (coreutils::platform::get_env_var("POSIXLY_CORRECT").has_value()) {
        cfg.block_size = 512;
    }

    bool saw_summarize = false;
    bool saw_max_depth = false;

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'a': cfg.all = true; break;
            case 'b':
                cfg.apparent_size = true;
                cfg.block_size = 1;
                cfg.scale_mode = ScaleMode::BlockSize;
                break;
            case 'B': {
                auto bs = parse_block_size(*opt.value);
                if (!bs) {
                    coreutils::error_msg(prog, "{}", bs.error());
                    return coreutils::exit_code::kFailure;
                }
                cfg.block_size = *bs;
                cfg.scale_mode = ScaleMode::BlockSize;
                break;
            }
            case 'c': cfg.total = true; break;
            case 'd': {
                auto d = coreutils::parse::parse_uint64(*opt.value);
                if (!d) {
                    coreutils::error_msg(prog, "invalid maximum depth '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                cfg.max_depth = *d;
                saw_max_depth = true;
                break;
            }
            case 'D':
            case 'H':
                cfg.dereference_args = true;
                cfg.dereference_all = false;
                break;
            case 'h': cfg.scale_mode = ScaleMode::HumanBinary; break;
            case kOptSi: cfg.scale_mode = ScaleMode::HumanSi; break;
            case 'k':
                cfg.block_size = 1024;
                cfg.scale_mode = ScaleMode::BlockSize;
                break;
            case 'l': cfg.count_links = true; break;
            case 'L':
                cfg.dereference_all = true;
                cfg.dereference_args = false;
                break;
            case 'm':
                cfg.block_size = 1024ULL * 1024ULL;
                cfg.scale_mode = ScaleMode::BlockSize;
                break;
            case 'P':
                cfg.dereference_all = false;
                cfg.dereference_args = false;
                break;
            case 's':
                cfg.summarize = true;
                saw_summarize = true;
                break;
            case 'S': cfg.separate_dirs = true; break;
            case 'x': cfg.one_file_system = true; break;
            case '0': cfg.null_delim = true; break;
            case kOptApparentSize: cfg.apparent_size = true; break;
            default: break;
        }
    }

    if (cfg.all && cfg.summarize) {
        coreutils::error_msg(prog, "cannot both summarize and show all entries");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (saw_summarize && saw_max_depth && cfg.max_depth && *cfg.max_depth > 0) {
        coreutils::error_msg(prog, "warning: summarizing conflicts with --max-depth={}", *cfg.max_depth);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    std::vector<std::string> paths = parsed->operands;
    if (paths.empty()) {
        paths.emplace_back(".");
    }

    DuWalker walker(prog, cfg);
    std::uint64_t grand_total = 0;
    for (const auto& path : paths) {
        grand_total += walker.walk_root(path);
    }

    if (cfg.total) {
        walker.print_entry(grand_total, "total");
    }

    return walker.had_error() ? coreutils::exit_code::kFailure : coreutils::exit_code::kSuccess;
}
