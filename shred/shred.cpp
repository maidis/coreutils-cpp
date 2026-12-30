// ============================================================================
// shred - overwrite a file to hide its contents, and optionally delete it
// ============================================================================
//
// Utility overview:
//   Repeatedly overwrites files with high-entropy random data and fixed bit
//   patterns, flushing and syncing after every pass, to make recovery of the
//   original contents difficult. Optionally appends a final zero-fill pass
//   (-z) and obfuscates directory entries via rename-before-unlink (-u).
//
// Key C++26 concepts & design:
//   - 64-bit Mersenne Twister (std::mt19937_64) seeded from multiple 32-bit
//     words of std::random_device via std::seed_seq (or --random-source).
//   - 64 KiB aligned overwrite buffer (coreutils::io::kBufferSize) with
//     64-bit file seeking and per-pass fsync via coreutils::platform::sync_file.
//   - GNU-style decreasing-length filename obfuscation before unlinking when
//     -u/--remove is requested, with cross-platform Windows/Linux/macOS support.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

enum OptId {
    kOptHelp = 256,
    kOptVersion,
    kOptRemove,
    kOptRandomSource,
};

constexpr std::array<coreutils::args::OptionSpec, 11> kOptionSpecs = {{
    {'f', "force",         coreutils::args::ArgRequirement::None,     'f'},
    {'n', "iterations",    coreutils::args::ArgRequirement::Required, 'n'},
    {'s', "size",          coreutils::args::ArgRequirement::Required, 's'},
    {'u', "",              coreutils::args::ArgRequirement::None,     'u'},
    {'\0', "remove",       coreutils::args::ArgRequirement::Optional, kOptRemove},
    {'v', "verbose",       coreutils::args::ArgRequirement::None,     'v'},
    {'x', "exact",         coreutils::args::ArgRequirement::None,     'x'},
    {'z', "zero",          coreutils::args::ArgRequirement::None,     'z'},
    {'\0', "random-source",coreutils::args::ArgRequirement::Required, kOptRandomSource},
    {'\0', "help",         coreutils::args::ArgRequirement::None,     kOptHelp},
    {'\0', "version",      coreutils::args::ArgRequirement::None,     kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... FILE...", prog);
    std::println("Overwrite the specified FILE(s) repeatedly, in order to make it harder");
    std::println("for even very expensive hardware probing to recover the data.");
    std::println("");
    std::println("  -f, --force           change permissions to allow writing if necessary");
    std::println("  -n, --iterations=N    overwrite N times instead of the default (3)");
    std::println("      --random-source=FILE  get random bytes from FILE");
    std::println("  -s, --size=N          shred this many bytes (suffixes like K, M, G accepted)");
    std::println("  -u                    deallocate and remove file after overwriting");
    std::println("      --remove[=HOW]    like -u but give control on HOW to delete");
    std::println("                          (unlink, wipe, wipesync [default])");
    std::println("  -v, --verbose         show progress");
    std::println("  -x, --exact           do not round file sizes up to the next full block");
    std::println("  -z, --zero            add a final overwrite with zeros to hide shredding");
    std::println("      --help            display this help and exit");
    std::println("      --version         output version information and exit");
}

enum class RemoveHow {
    None,
    Unlink,
    Wipe,
    WipeSync,
};

struct ShredConfig {
    bool force = false;
    std::uint64_t iterations = 3;
    std::optional<std::uint64_t> explicit_size;
    RemoveHow remove_how = RemoveHow::None;
    bool verbose = false;
    bool exact = false;
    bool zero_final = false;
    std::optional<std::string> random_source;
};

// Classic 24-bit repeating overwrite patterns from GNU shred (Gutmann-inspired).
constexpr std::array<std::uint32_t, 22> kFixedPatterns = {
    0x000000U, 0xFFFFFFU, 0x555555U, 0xAAAAAAU,
    0x249249U, 0x492492U, 0x924924U, 0x111111U,
    0x222222U, 0x333333U, 0x444444U, 0x666666U,
    0x777777U, 0x888888U, 0x999999U, 0xBBBBBBU,
    0xCCCCCCU, 0xDDDDDDU, 0xEEEEEEU, 0x6DB6DBU,
    0xB6DB6DU, 0xDB6DB6U,
};

class RandomFiller {
public:
    RandomFiller() {
        std::random_device rd;
        std::array<std::uint32_t, 8> seeds{};
        for (auto& s : seeds) s = rd();
        std::seed_seq seq(seeds.begin(), seeds.end());
        rng_.seed(seq);
    }

    std::expected<void, std::string> set_source(std::string_view path) {
        auto fp = coreutils::io::open_input(path, true);
        if (!fp) return std::unexpected(fp.error());
        source_fp_ = std::move(*fp);
        return {};
    }

    std::expected<void, std::string> fill(std::span<std::uint8_t> buf) {
        if (source_fp_) {
            std::size_t off = 0;
            while (off < buf.size()) {
                const std::size_t n = std::fread(buf.data() + off, 1, buf.size() - off, source_fp_.get());
                if (n == 0) {
                    if (std::ferror(source_fp_.get())) {
                        return std::unexpected("error reading random source");
                    }
                    return std::unexpected("end of random source file");
                }
                off += n;
            }
            return {};
        }

        std::size_t i = 0;
        while (i + 8 <= buf.size()) {
            const std::uint64_t r = rng_();
            std::memcpy(buf.data() + i, &r, 8);
            i += 8;
        }
        if (i < buf.size()) {
            const std::uint64_t r = rng_();
            std::memcpy(buf.data() + i, &r, buf.size() - i);
        }
        return {};
    }

    std::mt19937_64& engine() noexcept { return rng_; }

private:
    std::mt19937_64 rng_;
    coreutils::io::UniqueFile source_fp_;
};

void fill_pattern(std::span<std::uint8_t> buf, std::uint32_t pat24) noexcept {
    const std::uint8_t p[3] = {
        static_cast<std::uint8_t>((pat24 >> 16) & 0xFFU),
        static_cast<std::uint8_t>((pat24 >> 8) & 0xFFU),
        static_cast<std::uint8_t>(pat24 & 0xFFU),
    };
    for (std::size_t i = 0; i < buf.size(); ++i) {
        buf[i] = p[i % 3];
    }
}

bool seek_to_start(std::FILE* fp) noexcept {
#if defined(_WIN32)
    return _fseeki64(fp, 0, SEEK_SET) == 0;
#else
    return ::fseeko(fp, 0, SEEK_SET) == 0;
#endif
}

void sync_directory(const std::filesystem::path& dir) noexcept {
#if !defined(_WIN32)
    const int dfd = ::open(dir.empty() ? "." : dir.c_str(), O_RDONLY);
    if (dfd >= 0) {
        (void)::fsync(dfd);
        ::close(dfd);
    }
#else
    (void)dir;
#endif
}

// Rename a file through shrinking obfuscated names before removing it.
bool wipe_and_remove(const std::filesystem::path& orig_path,
                     RemoveHow how,
                     bool verbose,
                     std::string_view prog) {
    if (auto tr = coreutils::platform::truncate_file(orig_path, 0); !tr) {
        coreutils::error_msg(prog, "{}: failed to truncate: {}", orig_path.string(), tr.error());
    }

    if (how == RemoveHow::Unlink) {
        std::error_code ec;
        std::filesystem::remove(orig_path, ec);
        if (ec) {
            coreutils::error_msg(prog, "{}: failed to remove: {}", orig_path.string(), ec.message());
            return false;
        }
        if (verbose) {
            std::println(stderr, "{}: {}: removed", prog, orig_path.string());
        }
        return true;
    }

    static constexpr std::string_view kAlphabet =
        "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_.";

    const std::filesystem::path parent = orig_path.parent_path();
    std::filesystem::path current = orig_path;
    std::size_t len = current.filename().string().size();
    if (len == 0) len = 1;

    while (len > 0) {
        std::string candidate_name(len, '0');
        bool renamed = false;

        // Try incrementing characters if a collision exists.
        for (std::size_t attempt = 0; attempt < 256; ++attempt) {
            std::filesystem::path target = parent.empty() ? std::filesystem::path(candidate_name)
                                                          : (parent / candidate_name);
            std::error_code ec;
            if (!std::filesystem::exists(target, ec)) {
                std::filesystem::rename(current, target, ec);
                if (!ec) {
                    if (verbose) {
                        std::println(stderr, "{}: {}: renamed to {}", prog, current.string(), target.string());
                    }
                    if (how == RemoveHow::WipeSync) {
                        sync_directory(parent);
                    }
                    current = std::move(target);
                    renamed = true;
                    break;
                }
            }

            // Increment candidate_name lexicographically in kAlphabet.
            bool carry = true;
            for (std::size_t i = candidate_name.size(); i-- > 0 && carry;) {
                const std::size_t pos = kAlphabet.find(candidate_name[i]);
                if (pos == std::string_view::npos || pos + 1 >= kAlphabet.size()) {
                    candidate_name[i] = kAlphabet[0];
                } else {
                    candidate_name[i] = kAlphabet[pos + 1];
                    carry = false;
                }
            }
            if (carry) break;
        }

        if (!renamed) {
            // Skip this length if every attempt collided or failed.
        }
        --len;
    }

    std::error_code ec;
    std::filesystem::remove(current, ec);
    if (ec) {
        coreutils::error_msg(prog, "{}: failed to remove: {}", current.string(), ec.message());
        return false;
    }
    if (how == RemoveHow::WipeSync) {
        sync_directory(parent);
    }
    if (verbose) {
        std::println(stderr, "{}: {}: removed", prog, orig_path.string());
    }
    return true;
}

struct PassPlan {
    bool is_random = true;
    std::uint32_t pattern = 0;
    std::string label;
};

std::vector<PassPlan> build_pass_plan(std::uint64_t iterations, bool zero_final, std::mt19937_64& rng) {
    std::vector<PassPlan> plan;
    plan.reserve(static_cast<std::size_t>(iterations) + (zero_final ? 1U : 0U));

    if (iterations > 0) {
        // Build shuffled fixed patterns for interior passes when iterations >= 3.
        std::vector<std::uint32_t> pats(kFixedPatterns.begin(), kFixedPatterns.end());
        std::shuffle(pats.begin(), pats.end(), rng);
        std::size_t pat_idx = 0;

        for (std::uint64_t i = 0; i < iterations; ++i) {
            const bool is_edge = (i == 0) || (i + 1 == iterations);
            const bool use_random = is_edge || (i % 3 == 0);
            if (use_random) {
                plan.push_back(PassPlan{.is_random = true, .pattern = 0, .label = "random"});
            } else {
                const std::uint32_t p = pats[pat_idx % pats.size()];
                ++pat_idx;
                plan.push_back(PassPlan{
                    .is_random = false,
                    .pattern = p,
                    .label = std::format("{:06x}", p),
                });
            }
        }
    }

    if (zero_final) {
        plan.push_back(PassPlan{.is_random = false, .pattern = 0x000000U, .label = "000000"});
    }
    return plan;
}

bool shred_file(const std::filesystem::path& path,
                const ShredConfig& cfg,
                RandomFiller& filler,
                std::string_view prog) {
    auto st = coreutils::platform::stat_file(path, true);
    if (!st) {
        std::string_view reason = st.error();
        if (const auto pos = reason.find(": "); pos != std::string_view::npos) reason.remove_prefix(pos + 2);
        coreutils::error_msg(prog, "{}: failed to open for writing: {}", path.string(), reason);
        return false;
    }

    if (st->is_dir()) {
        coreutils::error_msg(prog, "{}: is a directory", path.string());
        return false;
    }

    if (cfg.force && (st->mode & 0200U) == 0) {
        (void)coreutils::platform::set_permissions(path, (st->mode & 07777U) | 0200U);
    }

    std::FILE* raw_fp = std::fopen(path.string().c_str(), "r+b");
    if (!raw_fp) {
        coreutils::error_msg(prog, "{}: failed to open for writing: {}",
                             path.string(), coreutils::io::errno_message(errno));
        return false;
    }
    coreutils::io::UniqueFile fp(raw_fp, coreutils::io::FileCloser{true});

    std::uint64_t target_size = cfg.explicit_size.value_or(st->size);
    if (!cfg.exact && !cfg.explicit_size.has_value() && st->is_reg() && target_size > 0) {
        const std::uint64_t blk = st->blksize > 0 ? st->blksize : 4096ULL;
        const std::uint64_t rem = target_size % blk;
        if (rem != 0) {
            target_size += (blk - rem);
        }
    }

    const auto passes = build_pass_plan(cfg.iterations, cfg.zero_final, filler.engine());
    const std::size_t total_passes = passes.size();
    std::array<std::uint8_t, coreutils::io::kBufferSize> buf{};

    for (std::size_t p_idx = 0; p_idx < total_passes; ++p_idx) {
        const auto& pass = passes[p_idx];
        if (cfg.verbose) {
            std::println(stderr, "{}: {}: pass {}/{} ({})...",
                         prog, path.string(), p_idx + 1, total_passes, pass.label);
        }

        if (!seek_to_start(fp.get())) {
            coreutils::error_msg(prog, "{}: cannot rewind: {}",
                                 path.string(), coreutils::io::errno_message(errno));
            return false;
        }

        if (!pass.is_random) {
            fill_pattern(buf, pass.pattern);
        }

        std::uint64_t written = 0;
        while (written < target_size) {
            const std::size_t chunk =
                static_cast<std::size_t>(std::min<std::uint64_t>(target_size - written, buf.size()));
            if (pass.is_random) {
                if (auto r = filler.fill(std::span<std::uint8_t>(buf.data(), chunk)); !r) {
                    coreutils::error_msg(prog, "{}: {}", path.string(), r.error());
                    return false;
                }
            }
            if (auto w = coreutils::io::write_all(
                    fp.get(), std::as_bytes(std::span<const std::uint8_t>(buf.data(), chunk)));
                !w) {
                coreutils::error_msg(prog, "{}: error writing: {}", path.string(), w.error());
                return false;
            }
            written += chunk;
        }

        std::fflush(fp.get());
        (void)coreutils::platform::sync_file(fp.get());
    }

    fp.reset();

    if (cfg.remove_how != RemoveHow::None) {
        return wipe_and_remove(path, cfg.remove_how, cfg.verbose, prog);
    }
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "shred");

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
        coreutils::print_version("shred");
        return coreutils::exit_code::kSuccess;
    }

    ShredConfig cfg;
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'f': cfg.force = true; break;
            case 'n': {
                auto n = coreutils::parse::parse_uint64(*opt.value);
                if (!n) {
                    coreutils::error_msg(prog, "invalid number of passes: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                cfg.iterations = *n;
                break;
            }
            case 's': {
                auto sz = coreutils::parse::parse_size(*opt.value);
                if (!sz) {
                    coreutils::error_msg(prog, "invalid file size: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                cfg.explicit_size = *sz;
                break;
            }
            case 'u':
                cfg.remove_how = RemoveHow::WipeSync;
                break;
            case kOptRemove:
                if (!opt.value || *opt.value == "wipesync") {
                    cfg.remove_how = RemoveHow::WipeSync;
                } else if (*opt.value == "wipe") {
                    cfg.remove_how = RemoveHow::Wipe;
                } else if (*opt.value == "unlink") {
                    cfg.remove_how = RemoveHow::Unlink;
                } else {
                    coreutils::error_msg(prog, "invalid argument '{}' for '--remove'", *opt.value);
                    coreutils::print_try_help(prog);
                    return coreutils::exit_code::kFailure;
                }
                break;
            case 'v': cfg.verbose = true; break;
            case 'x': cfg.exact = true; break;
            case 'z': cfg.zero_final = true; break;
            case kOptRandomSource: cfg.random_source = *opt.value; break;
            default: break;
        }
    }

    if (parsed->operands.empty()) {
        coreutils::error_msg(prog, "missing file operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    RandomFiller filler;
    if (cfg.random_source) {
        if (auto r = filler.set_source(*cfg.random_source); !r) {
            coreutils::error_msg(prog, "{}: {}", *cfg.random_source, r.error());
            return coreutils::exit_code::kFailure;
        }
    }

    int exit_status = coreutils::exit_code::kSuccess;
    for (const auto& file_str : parsed->operands) {
        if (!shred_file(std::filesystem::path(file_str), cfg, filler, prog)) {
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
