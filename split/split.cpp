// ============================================================================
// split - split a file into pieces
// ============================================================================
//
// Utility overview:
//   Splits an input file (or stdin) into sequential output pieces named
//   PREFIX<suffix>[ADDITIONAL_SUFFIX]. Supports splitting by line count (-l),
//   exact byte size (-b), line-bounded byte size (-C), and fixed chunk count
//   (-n N, K/N, l/N, l/K/N, r/N, r/K/N), with alphabetic, numeric (-d), or
//   hexadecimal (-x) suffixes, custom record separators (-t), and empty-file
//   elision (-e).
//
// Key C++26 concepts & design:
//   - Stateful SuffixGenerator supporting fixed-width (-a) and GNU dynamic
//     auto-extending suffix widths for base-26, base-10, and base-16 alphabets.
//   - 64 KiB streaming I/O (coreutils::io::kBufferSize) with std::memchr-based
//     record scanning for maximum throughput in -l, -b, and -C modes.
//   - Clean chunk-spec parser returning std::expected for all -n variants.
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
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum OptId {
    kOptHelp = 256,
    kOptVersion,
    kOptAdditionalSuffix,
    kOptVerbose,
    kOptNumericSuffixes,
    kOptHexSuffixes,
};

constexpr std::array<coreutils::args::OptionSpec, 16> kOptionSpecs = {{
    {'a', "suffix-length",      coreutils::args::ArgRequirement::Required, 'a'},
    {'\0', "additional-suffix", coreutils::args::ArgRequirement::Required, kOptAdditionalSuffix},
    {'b', "bytes",              coreutils::args::ArgRequirement::Required, 'b'},
    {'C', "line-bytes",         coreutils::args::ArgRequirement::Required, 'C'},
    {'d', "",                   coreutils::args::ArgRequirement::None,     'd'},
    {'\0', "numeric-suffixes",  coreutils::args::ArgRequirement::Optional, kOptNumericSuffixes},
    {'x', "",                   coreutils::args::ArgRequirement::None,     'x'},
    {'\0', "hex-suffixes",      coreutils::args::ArgRequirement::Optional, kOptHexSuffixes},
    {'e', "elide-empty-files",  coreutils::args::ArgRequirement::None,     'e'},
    {'l', "lines",              coreutils::args::ArgRequirement::Required, 'l'},
    {'n', "number",             coreutils::args::ArgRequirement::Required, 'n'},
    {'t', "separator",          coreutils::args::ArgRequirement::Required, 't'},
    {'u', "unbuffered",         coreutils::args::ArgRequirement::None,     'u'},
    {'\0', "verbose",           coreutils::args::ArgRequirement::None,     kOptVerbose},
    {'\0', "help",              coreutils::args::ArgRequirement::None,     kOptHelp},
    {'\0', "version",           coreutils::args::ArgRequirement::None,     kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE [PREFIX]]", prog);
    std::println("Output pieces of FILE to PREFIXaa, PREFIXab, ...;");
    std::println("default size is 1000 lines, and default PREFIX is 'x'.");
    std::println("");
    std::println("  -a, --suffix-length=N         generate suffixes of length N (default 2)");
    std::println("      --additional-suffix=SUFFIX  append an additional SUFFIX to file names");
    std::println("  -b, --bytes=SIZE              put SIZE bytes per output file");
    std::println("  -C, --line-bytes=SIZE         put at most SIZE bytes of records per output file");
    std::println("  -d                            use numeric suffixes starting at 0, not alphabetic");
    std::println("      --numeric-suffixes[=FROM] same as -d, but allow setting the start value");
    std::println("  -x                            use hex suffixes starting at 0, not alphabetic");
    std::println("      --hex-suffixes[=FROM]     same as -x, but allow setting the start value");
    std::println("  -e, --elide-empty-files       do not generate empty output files with '-n'");
    std::println("  -l, --lines=NUMBER            put NUMBER lines/records per output file");
    std::println("  -n, --number=CHUNKS           generate CHUNKS output files (N, K/N, l/N, l/K/N, r/N, r/K/N)");
    std::println("  -t, --separator=SEP           use SEP instead of newline as the record separator");
    std::println("      --verbose                 print a diagnostic just before each output file is opened");
    std::println("      --help                    display this help and exit");
    std::println("      --version                 output version information and exit");
}

enum class SplitMode {
    DefaultLines,
    Lines,
    Bytes,
    LineBytes,
    ChunksBytes,
    ChunksLines,
    ChunksRoundRobin,
};

enum class SuffixType {
    Alpha,
    Numeric,
    Hex,
};

struct SplitConfig {
    SplitMode mode = SplitMode::DefaultLines;
    std::uint64_t param = 1000;   // lines or bytes or total chunks N
    std::uint64_t kth_chunk = 0;  // 1-based K for K/N mode (0 means write all files)
    SuffixType suffix_type = SuffixType::Alpha;
    std::uint64_t suffix_start = 0;
    std::size_t suffix_length = 2;
    bool explicit_suffix_length = false;
    bool elide_empty = false;
    bool verbose = false;
    char separator = '\n';
    std::string additional_suffix;
    std::string input_path = "-";
    std::string prefix = "x";
};

class SuffixGenerator {
public:
    SuffixGenerator(const SplitConfig& cfg)
        : type_(cfg.suffix_type),
          width_(cfg.suffix_length),
          auto_extend_(!cfg.explicit_suffix_length),
          index_(cfg.suffix_start) {}

    std::expected<std::string, std::string> next() {
        const std::string_view alphabet = alphabet_for(type_);
        const std::uint64_t base = alphabet.size();

        // Compute current maximum capacity for width_.
        auto capacity_for = [base](std::size_t w) -> std::uint64_t {
            std::uint64_t cap = 1;
            for (std::size_t i = 0; i < w; ++i) {
                if (cap > UINT64_MAX / base) return UINT64_MAX;
                cap *= base;
            }
            return cap;
        };

        std::uint64_t cap = capacity_for(width_);
        if (auto_extend_ && width_ >= 2 && cap != UINT64_MAX) {
            // GNU auto-extension reserves the last leading digit (e.g. 'z' or '9')
            // as a prefix to extend suffix length seamlessly while preserving sort order.
            const std::uint64_t threshold = (cap / base) * (base - 1);
            if (index_ >= threshold) {
                prefix_ext_.push_back(alphabet.back());
                index_ -= threshold;
                width_ += 1;
                cap = capacity_for(width_);
            }
        }

        if (index_ >= cap) {
            return std::unexpected("output file suffixes exhausted");
        }

        std::string digits(width_, alphabet[0]);
        std::uint64_t v = index_;
        for (std::size_t i = width_; i-- > 0;) {
            digits[i] = alphabet[static_cast<std::size_t>(v % base)];
            v /= base;
        }
        ++index_;
        return prefix_ext_ + digits;
    }

private:
    static constexpr std::string_view alphabet_for(SuffixType t) noexcept {
        switch (t) {
            case SuffixType::Alpha:   return "abcdefghijklmnopqrstuvwxyz";
            case SuffixType::Numeric: return "0123456789";
            case SuffixType::Hex:     return "0123456789abcdef";
        }
        return "abcdefghijklmnopqrstuvwxyz";
    }

    SuffixType type_;
    std::size_t width_;
    bool auto_extend_;
    std::uint64_t index_;
    std::string prefix_ext_;
};

std::expected<void, std::string> parse_chunk_spec(std::string_view spec, SplitConfig& cfg) {
    SplitMode mode = SplitMode::ChunksBytes;
    if (spec.starts_with("l/")) {
        mode = SplitMode::ChunksLines;
        spec.remove_prefix(2);
    } else if (spec.starts_with("r/")) {
        mode = SplitMode::ChunksRoundRobin;
        spec.remove_prefix(2);
    }

    const std::size_t slash = spec.find('/');
    if (slash == std::string_view::npos) {
        auto n = coreutils::parse::parse_uint64(spec);
        if (!n || *n == 0) {
            return std::unexpected(std::format("invalid number of chunks: '{}'", spec));
        }
        cfg.mode = mode;
        cfg.param = *n;
        cfg.kth_chunk = 0;
        return {};
    }

    auto k = coreutils::parse::parse_uint64(spec.substr(0, slash));
    auto n = coreutils::parse::parse_uint64(spec.substr(slash + 1));
    if (!k || !n || *k == 0 || *n == 0 || *k > *n) {
        return std::unexpected(std::format("invalid chunk number: '{}'", spec));
    }
    cfg.mode = mode;
    cfg.param = *n;
    cfg.kth_chunk = *k;
    return {};
}

class OutputWriter {
public:
    OutputWriter(const SplitConfig& cfg, std::string_view prog)
        : cfg_(cfg), prog_(prog), gen_(cfg) {}

    std::expected<void, std::string> open_next() {
        close_current();
        auto suf = gen_.next();
        if (!suf) return std::unexpected(suf.error());
        current_name_ = cfg_.prefix + *suf + cfg_.additional_suffix;
        if (cfg_.verbose) {
            std::println(stdout, "creating file '{}'", current_name_);
        }
        auto fp = coreutils::io::open_output(current_name_, true, false);
        if (!fp) return std::unexpected(std::format("{}: {}", current_name_, fp.error()));
        current_fp_ = std::move(*fp);
        return {};
    }

    std::expected<void, std::string> write(std::span<const std::byte> data) {
        if (!current_fp_) {
            if (auto r = open_next(); !r) return r;
        }
        return coreutils::io::write_all(current_fp_.get(), data);
    }

    std::expected<void, std::string> write(std::string_view data) {
        return write(std::as_bytes(std::span{data.data(), data.size()}));
    }

    void close_current() noexcept {
        current_fp_.reset();
    }

    [[nodiscard]] bool is_open() const noexcept { return current_fp_ != nullptr; }

private:
    const SplitConfig& cfg_;
    std::string_view prog_;
    SuffixGenerator gen_;
    coreutils::io::UniqueFile current_fp_;
    std::string current_name_;
};

std::expected<void, std::string> run_bytes_split(std::FILE* in, const SplitConfig& cfg, std::string_view prog) {
    OutputWriter writer(cfg, prog);
    std::array<std::byte, coreutils::io::kBufferSize> buf{};
    std::uint64_t written_in_file = 0;

    for (;;) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), in);
        std::size_t off = 0;
        while (off < n) {
            if (!writer.is_open()) {
                if (auto r = writer.open_next(); !r) return r;
                written_in_file = 0;
            }
            const std::uint64_t space = cfg.param - written_in_file;
            const std::size_t take = static_cast<std::size_t>(std::min<std::uint64_t>(space, n - off));
            if (auto r = writer.write(std::span<const std::byte>(buf.data() + off, take)); !r) {
                return r;
            }
            off += take;
            written_in_file += take;
            if (written_in_file >= cfg.param) {
                writer.close_current();
            }
        }
        if (n < buf.size()) {
            if (std::ferror(in)) return std::unexpected("read error");
            break;
        }
    }
    writer.close_current();
    return {};
}

std::expected<void, std::string> run_lines_split(std::FILE* in, const SplitConfig& cfg, std::string_view prog) {
    OutputWriter writer(cfg, prog);
    std::array<char, coreutils::io::kBufferSize> buf{};
    std::uint64_t lines_in_file = 0;

    for (;;) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), in);
        std::size_t off = 0;
        while (off < n) {
            if (!writer.is_open()) {
                if (auto r = writer.open_next(); !r) return r;
                lines_in_file = 0;
            }
            const void* found = std::memchr(buf.data() + off, static_cast<unsigned char>(cfg.separator), n - off);
            if (!found) {
                if (auto r = writer.write(std::string_view(buf.data() + off, n - off)); !r) return r;
                off = n;
            } else {
                const std::size_t end_pos = static_cast<const char*>(found) - buf.data() + 1;
                if (auto r = writer.write(std::string_view(buf.data() + off, end_pos - off)); !r) return r;
                off = end_pos;
                ++lines_in_file;
                if (lines_in_file >= cfg.param) {
                    writer.close_current();
                }
            }
        }
        if (n < buf.size()) {
            if (std::ferror(in)) return std::unexpected("read error");
            break;
        }
    }
    writer.close_current();
    return {};
}

std::expected<void, std::string> run_line_bytes_split(std::FILE* in, const SplitConfig& cfg, std::string_view prog) {
    OutputWriter writer(cfg, prog);
    std::string record;
    std::uint64_t bytes_in_file = 0;

    for (;;) {
        auto r = coreutils::io::read_record(in, record, cfg.separator);
        if (!r) return std::unexpected(r.error());
        if (!*r) break;

        std::size_t off = 0;
        while (off < record.size()) {
            const std::size_t rem = record.size() - off;
            if (writer.is_open() && bytes_in_file > 0 && bytes_in_file + rem > cfg.param) {
                writer.close_current();
                bytes_in_file = 0;
            }
            if (!writer.is_open()) {
                if (auto o = writer.open_next(); !o) return o;
                bytes_in_file = 0;
            }
            const std::size_t space = static_cast<std::size_t>(cfg.param - bytes_in_file);
            const std::size_t take = std::min(rem, space);
            if (auto w = writer.write(std::string_view(record.data() + off, take)); !w) return w;
            off += take;
            bytes_in_file += take;
            if (bytes_in_file >= cfg.param) {
                writer.close_current();
                bytes_in_file = 0;
            }
        }
    }
    writer.close_current();
    return {};
}

std::expected<void, std::string> run_chunks_bytes(std::FILE* in, const SplitConfig& cfg, std::string_view prog) {
    auto all = coreutils::io::read_all(in);
    if (!all) return std::unexpected(all.error());

    const std::uint64_t total = all->size();
    const std::uint64_t n = cfg.param;
    const std::uint64_t chunk_sz = total / n;

    auto chunk_bounds = [&](std::uint64_t idx) -> std::pair<std::uint64_t, std::uint64_t> {
        const std::uint64_t start = idx * chunk_sz;
        const std::uint64_t end = (idx + 1 == n) ? total : (idx + 1) * chunk_sz;
        return {start, end};
    };

    if (cfg.kth_chunk > 0) {
        const auto [start, end] = chunk_bounds(cfg.kth_chunk - 1);
        return coreutils::io::write_all(stdout, std::string_view(all->data() + start, end - start));
    }

    OutputWriter writer(cfg, prog);
    for (std::uint64_t i = 0; i < n; ++i) {
        const auto [start, end] = chunk_bounds(i);
        if (start == end && cfg.elide_empty) continue;
        if (auto o = writer.open_next(); !o) return o;
        if (end > start) {
            if (auto w = writer.write(std::string_view(all->data() + start, end - start)); !w) return w;
        }
        writer.close_current();
    }
    return {};
}

std::expected<void, std::string> run_chunks_lines(std::FILE* in, const SplitConfig& cfg, std::string_view prog) {
    auto all = coreutils::io::read_all(in);
    if (!all) return std::unexpected(all.error());

    const std::uint64_t total = all->size();
    const std::uint64_t n = cfg.param;
    const std::string_view data(*all);

    // Partition records by the chunk index containing each record's starting byte.
    std::vector<std::string> buckets(static_cast<std::size_t>(n));
    std::size_t pos = 0;
    while (pos < data.size()) {
        std::size_t end = data.find(cfg.separator, pos);
        if (end == std::string_view::npos) end = data.size();
        else end += 1;

        std::uint64_t idx = 0;
        if (total > 0) {
            // Avoid overflow: idx = floor(pos * n / total) using double or careful division.
            const std::uint64_t chunk_sz = std::max<std::uint64_t>(1, total / n);
            idx = std::min<std::uint64_t>(n - 1, pos / chunk_sz);
        }
        buckets[static_cast<std::size_t>(idx)].append(data.substr(pos, end - pos));
        pos = end;
    }

    if (cfg.kth_chunk > 0) {
        return coreutils::io::write_all(stdout, buckets[static_cast<std::size_t>(cfg.kth_chunk - 1)]);
    }

    OutputWriter writer(cfg, prog);
    for (std::uint64_t i = 0; i < n; ++i) {
        const auto& b = buckets[static_cast<std::size_t>(i)];
        if (b.empty() && cfg.elide_empty) continue;
        if (auto o = writer.open_next(); !o) return o;
        if (!b.empty()) {
            if (auto w = writer.write(b); !w) return w;
        }
        writer.close_current();
    }
    return {};
}

std::expected<void, std::string> run_chunks_round_robin(std::FILE* in, const SplitConfig& cfg, std::string_view prog) {
    const std::uint64_t n = cfg.param;
    std::string record;

    if (cfg.kth_chunk > 0) {
        std::uint64_t idx = 0;
        for (;;) {
            auto r = coreutils::io::read_record(in, record, cfg.separator);
            if (!r) return std::unexpected(r.error());
            if (!*r) break;
            if ((idx % n) + 1 == cfg.kth_chunk) {
                if (auto w = coreutils::io::write_all(stdout, record); !w) return w;
            }
            ++idx;
        }
        return {};
    }

    SuffixGenerator gen(cfg);
    std::vector<std::string> names(static_cast<std::size_t>(n));
    std::vector<coreutils::io::UniqueFile> files(static_cast<std::size_t>(n));

    auto ensure_open = [&](std::size_t slot) -> std::expected<void, std::string> {
        if (files[slot]) return {};
        if (names[slot].empty()) {
            auto suf = gen.next();
            if (!suf) return std::unexpected(suf.error());
            names[slot] = cfg.prefix + *suf + cfg.additional_suffix;
        }
        if (cfg.verbose) {
            std::println(stdout, "creating file '{}'", names[slot]);
        }
        auto fp = coreutils::io::open_output(names[slot], true, false);
        if (!fp) return std::unexpected(std::format("{}: {}", names[slot], fp.error()));
        files[slot] = std::move(*fp);
        return {};
    };

    if (!cfg.elide_empty) {
        for (std::size_t i = 0; i < static_cast<std::size_t>(n); ++i) {
            if (auto r = ensure_open(i); !r) return r;
        }
    }

    std::uint64_t idx = 0;
    for (;;) {
        auto r = coreutils::io::read_record(in, record, cfg.separator);
        if (!r) return std::unexpected(r.error());
        if (!*r) break;
        const std::size_t slot = static_cast<std::size_t>(idx % n);
        if (auto o = ensure_open(slot); !o) return o;
        if (auto w = coreutils::io::write_all(files[slot].get(), record); !w) return w;
        ++idx;
    }

    (void)prog;
    return {};
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, "split");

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
        coreutils::print_version("split");
        return coreutils::exit_code::kSuccess;
    }

    SplitConfig cfg;
    bool mode_set = false;
    auto check_mode = [&]() -> bool {
        if (mode_set) {
            coreutils::error_msg(prog, "cannot split in more than one way");
            coreutils::print_try_help(prog);
            return false;
        }
        mode_set = true;
        return true;
    };

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'a': {
                auto len = coreutils::parse::parse_uint64(*opt.value);
                if (!len || *len == 0) {
                    coreutils::error_msg(prog, "invalid suffix length: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                cfg.suffix_length = static_cast<std::size_t>(*len);
                cfg.explicit_suffix_length = true;
                break;
            }
            case kOptAdditionalSuffix:
                if (opt.value->find('/') != std::string::npos) {
                    coreutils::error_msg(prog, "invalid suffix '{}', contains directory separator", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                cfg.additional_suffix = *opt.value;
                break;
            case 'b': {
                if (!check_mode()) return coreutils::exit_code::kFailure;
                auto sz = coreutils::parse::parse_size(*opt.value);
                if (!sz || *sz == 0) {
                    coreutils::error_msg(prog, "invalid number of bytes: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                cfg.mode = SplitMode::Bytes;
                cfg.param = *sz;
                break;
            }
            case 'C': {
                if (!check_mode()) return coreutils::exit_code::kFailure;
                auto sz = coreutils::parse::parse_size(*opt.value);
                if (!sz || *sz == 0) {
                    coreutils::error_msg(prog, "invalid number of bytes: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                cfg.mode = SplitMode::LineBytes;
                cfg.param = *sz;
                break;
            }
            case 'd':
                cfg.suffix_type = SuffixType::Numeric;
                cfg.suffix_start = 0;
                break;
            case kOptNumericSuffixes:
                cfg.suffix_type = SuffixType::Numeric;
                if (opt.value) {
                    auto start = coreutils::parse::parse_uint64(*opt.value, 10);
                    if (!start) {
                        coreutils::error_msg(prog, "invalid start value '{}'", *opt.value);
                        return coreutils::exit_code::kFailure;
                    }
                    cfg.suffix_start = *start;
                    if (!cfg.explicit_suffix_length && opt.value->size() > cfg.suffix_length) {
                        cfg.suffix_length = opt.value->size();
                    }
                }
                break;
            case 'x':
                cfg.suffix_type = SuffixType::Hex;
                cfg.suffix_start = 0;
                break;
            case kOptHexSuffixes:
                cfg.suffix_type = SuffixType::Hex;
                if (opt.value) {
                    auto start = coreutils::parse::parse_uint64(*opt.value, 16);
                    if (!start) {
                        coreutils::error_msg(prog, "invalid start value '{}'", *opt.value);
                        return coreutils::exit_code::kFailure;
                    }
                    cfg.suffix_start = *start;
                    if (!cfg.explicit_suffix_length && opt.value->size() > cfg.suffix_length) {
                        cfg.suffix_length = opt.value->size();
                    }
                }
                break;
            case 'e': cfg.elide_empty = true; break;
            case 'l': {
                if (!check_mode()) return coreutils::exit_code::kFailure;
                auto lines = coreutils::parse::parse_uint64(*opt.value);
                if (!lines || *lines == 0) {
                    coreutils::error_msg(prog, "invalid number of lines: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                cfg.mode = SplitMode::Lines;
                cfg.param = *lines;
                break;
            }
            case 'n': {
                if (!check_mode()) return coreutils::exit_code::kFailure;
                if (auto r = parse_chunk_spec(*opt.value, cfg); !r) {
                    coreutils::error_msg(prog, "{}", r.error());
                    return coreutils::exit_code::kFailure;
                }
                break;
            }
            case 't': {
                const std::string_view sep = *opt.value;
                if (sep == "\\0") {
                    cfg.separator = '\0';
                } else if (sep.size() == 1) {
                    cfg.separator = sep[0];
                } else {
                    coreutils::error_msg(prog, "multi-character separator '{}'", sep);
                    return coreutils::exit_code::kFailure;
                }
                break;
            }
            case 'u': break;
            case kOptVerbose: cfg.verbose = true; break;
            default: break;
        }
    }

    if (parsed->operands.size() > 2) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[2]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (!parsed->operands.empty()) cfg.input_path = parsed->operands[0];
    if (parsed->operands.size() == 2) cfg.prefix = parsed->operands[1];

    // For -n mode with fixed chunk count, ensure auto suffix length covers param + suffix_start.
    if ((cfg.mode == SplitMode::ChunksBytes || cfg.mode == SplitMode::ChunksLines ||
         cfg.mode == SplitMode::ChunksRoundRobin) && !cfg.explicit_suffix_length) {
        const std::uint64_t base = (cfg.suffix_type == SuffixType::Alpha) ? 26ULL
                                 : (cfg.suffix_type == SuffixType::Hex)   ? 16ULL : 10ULL;
        const std::uint64_t needed = cfg.param + cfg.suffix_start;
        std::size_t w = cfg.suffix_length;
        std::uint64_t cap = 1;
        for (std::size_t i = 0; i < w; ++i) cap *= base;
        while (cap < needed) {
            cap *= base;
            ++w;
        }
        cfg.suffix_length = w;
        cfg.explicit_suffix_length = true;
    }

    auto in_fp = coreutils::io::open_input(cfg.input_path, true);
    if (!in_fp) {
        coreutils::error_msg(prog, "cannot open '{}' for reading: {}", cfg.input_path, in_fp.error());
        return coreutils::exit_code::kFailure;
    }

    std::expected<void, std::string> res;
    switch (cfg.mode) {
        case SplitMode::DefaultLines:
        case SplitMode::Lines:
            res = run_lines_split(in_fp->get(), cfg, prog);
            break;
        case SplitMode::Bytes:
            res = run_bytes_split(in_fp->get(), cfg, prog);
            break;
        case SplitMode::LineBytes:
            res = run_line_bytes_split(in_fp->get(), cfg, prog);
            break;
        case SplitMode::ChunksBytes:
            res = run_chunks_bytes(in_fp->get(), cfg, prog);
            break;
        case SplitMode::ChunksLines:
            res = run_chunks_lines(in_fp->get(), cfg, prog);
            break;
        case SplitMode::ChunksRoundRobin:
            res = run_chunks_round_robin(in_fp->get(), cfg, prog);
            break;
    }

    if (!res) {
        coreutils::error_msg(prog, "{}", res.error());
        return coreutils::exit_code::kFailure;
    }
    return coreutils::exit_code::kSuccess;
}
