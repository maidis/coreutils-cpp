// shuf.cpp - Generate random permutations
//
// Modern C++26 implementation of GNU `shuf`.
//
// Key C++26 & design concepts demonstrated:
// - Partial Fisher-Yates shuffle for in-memory inputs, reservoir sampling for
//   bounded `-n COUNT` streams, and sparse hash-table Fisher-Yates for huge
//   `-i LO-HI -n COUNT` ranges in O(COUNT) time and memory!
// - `std::mt19937_64` seeded from `std::random_device`, plus custom buffered
//   `--random-source=FILE` byte-stream RNG with unbiased rejection sampling.
// - Full GNU options: `-e/--echo`, `-i/--input-range`, `-n/--head-count`,
//   `-o/--output`, `--random-source`, `-r/--repeat`, `-z/--zero-terminated`.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <print>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view kProgramFallback = "shuf";

struct ShufOptions {
    bool echo_mode = false;
    bool repeat = false;
    bool has_range = false;
    std::uint64_t range_lo = 0;
    std::uint64_t range_hi = 0;
    std::optional<std::uint64_t> head_count = std::nullopt;
    std::optional<std::string> output_file = std::nullopt;
    std::optional<std::string> random_source = std::nullopt;
    char delim = '\n';
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]", prog);
    std::println("  or:  {} -e [OPTION]... [ARG]...", prog);
    std::println("  or:  {} -i LO-HI [OPTION]...", prog);
    std::println("Write a random permutation of the input lines to standard output.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -e, --echo                  treat each ARG as an input line");
    std::println("  -i, --input-range=LO-HI     treat each number LO through HI as an input line");
    std::println("  -n, --head-count=COUNT      output at most COUNT lines");
    std::println("  -o, --output=FILE           write result to FILE instead of standard output");
    std::println("      --random-source=FILE    get random bytes from FILE");
    std::println("  -r, --repeat                output lines can be repeated");
    std::println("  -z, --zero-terminated       line delimiter is NUL, not newline");
    std::println("      --help                  display this help and exit");
    std::println("      --version               output version information and exit");
}

// Random engine supporting either std::mt19937_64 or a --random-source=FILE byte stream.
class RandomEngine {
public:
    RandomEngine() {
        std::random_device rd;
        std::seed_seq seq{rd(), rd(), rd(), rd(), rd(), rd(), rd(), rd()};
        mt_.seed(seq);
    }

    explicit RandomEngine(coreutils::io::UniqueFile source_file, std::string source_name)
        : source_(std::move(source_file)), source_name_(std::move(source_name)), use_source_(true) {
        buf_.resize(coreutils::io::kBufferSize);
    }

    // Unbiased uniform random integer in [0, bound - 1] (bound >= 1).
    [[nodiscard]] std::expected<std::uint64_t, std::string> next_below(std::uint64_t bound) {
        if (bound <= 1) return 0ULL;
        if (!use_source_) {
            std::uniform_int_distribution<std::uint64_t> dist(0, bound - 1);
            return dist(mt_);
        }

        // Rejection sampling using minimal bytes per draw from --random-source
        const std::uint64_t range = bound - 1;
        unsigned bytes_needed = 1;
        std::uint64_t mask = 0xFFULL;
        while (mask < range && bytes_needed < 8) {
            ++bytes_needed;
            mask = (mask << 8) | 0xFFULL;
        }
        const std::uint64_t limit = mask - ((mask - range) % bound);

        while (true) {
            auto val = read_bytes(bytes_needed);
            if (!val) return std::unexpected(val.error());
            if (*val <= limit) {
                return *val % bound;
            }
        }
    }

private:
    [[nodiscard]] std::expected<std::uint64_t, std::string> read_bytes(unsigned count) {
        std::uint64_t val = 0;
        for (unsigned i = 0; i < count; ++i) {
            if (buf_pos_ >= buf_len_) {
                buf_len_ = std::fread(buf_.data(), 1, buf_.size(), source_.get());
                buf_pos_ = 0;
                if (buf_len_ == 0) {
                    if (std::ferror(source_.get())) {
                        return std::unexpected(std::format("{}: read error", source_name_));
                    }
                    return std::unexpected(std::format("{}: end of file", source_name_));
                }
            }
            val = (val << 8) | static_cast<std::uint64_t>(buf_[buf_pos_++]);
        }
        return val;
    }

    std::mt19937_64 mt_;
    coreutils::io::UniqueFile source_{nullptr, coreutils::io::FileCloser{false}};
    std::string source_name_;
    bool use_source_ = false;
    std::vector<unsigned char> buf_;
    std::size_t buf_pos_ = 0;
    std::size_t buf_len_ = 0;
};

class BufferedWriter {
public:
    explicit BufferedWriter(std::FILE* fp) : fp_(fp) {
        buf_.reserve(coreutils::io::kBufferSize);
    }

    [[nodiscard]] std::expected<void, std::string> write_line(std::string_view line, char delim) {
        const std::size_t need = line.size() + 1;
        if (buf_.size() + need > coreutils::io::kBufferSize) {
            if (auto r = flush(); !r) return r;
        }
        if (need > coreutils::io::kBufferSize) {
            if (auto r = coreutils::io::write_all(fp_, line); !r) return r;
            return coreutils::io::write_all(fp_, std::string_view(&delim, 1));
        }
        buf_.append(line);
        buf_.push_back(delim);
        return {};
    }

    [[nodiscard]] std::expected<void, std::string> flush() {
        if (buf_.empty()) return {};
        auto r = coreutils::io::write_all(fp_, buf_);
        buf_.clear();
        return r;
    }

private:
    std::FILE* fp_;
    std::string buf_;
};

[[nodiscard]] std::expected<std::pair<std::uint64_t, std::uint64_t>, std::string>
parse_input_range(std::string_view s) {
    const std::size_t dash = s.find('-');
    if (dash == std::string_view::npos) {
        return std::unexpected(std::format("invalid input range: '{}'", s));
    }
    auto lo = coreutils::parse::parse_uint64(s.substr(0, dash));
    auto hi = coreutils::parse::parse_uint64(s.substr(dash + 1));
    if (!lo || !hi) {
        return std::unexpected(std::format("invalid input range: '{}'", s));
    }
    if (*lo > *hi && (*lo != *hi + 1)) {
        return std::unexpected(std::format("invalid input range: '{}'", s));
    }
    return std::pair{*lo, *hi};
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kProgramFallback);

    enum OptId {
        kHelp = 1000,
        kVersion,
        kRandomSource,
    };

    static constexpr std::array<coreutils::args::OptionSpec, 9> kSpecs = {{
        {'e', "echo",            coreutils::args::ArgRequirement::None, 'e'},
        {'i', "input-range",     coreutils::args::ArgRequirement::Required, 'i'},
        {'n', "head-count",      coreutils::args::ArgRequirement::Required, 'n'},
        {'o', "output",          coreutils::args::ArgRequirement::Required, 'o'},
        {'\0', "random-source",  coreutils::args::ArgRequirement::Required, kRandomSource},
        {'r', "repeat",          coreutils::args::ArgRequirement::None, 'r'},
        {'z', "zero-terminated", coreutils::args::ArgRequirement::None, 'z'},
        {'\0', "help",           coreutils::args::ArgRequirement::None, kHelp},
        {'\0', "version",        coreutils::args::ArgRequirement::None, kVersion},
    }};

    auto parsed = coreutils::args::parse(argc, argv, kSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->has_id(kHelp)) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kVersion)) {
        coreutils::print_version(kProgramFallback);
        return coreutils::exit_code::kSuccess;
    }

    ShufOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'e': opts.echo_mode = true; break;
            case 'i': {
                if (opts.has_range) {
                    coreutils::error_msg(prog, "multiple -i options specified");
                    return coreutils::exit_code::kFailure;
                }
                auto rng = parse_input_range(*opt.value);
                if (!rng) {
                    coreutils::error_msg(prog, "{}", rng.error());
                    return coreutils::exit_code::kFailure;
                }
                opts.has_range = true;
                opts.range_lo = rng->first;
                opts.range_hi = rng->second;
                break;
            }
            case 'n': {
                auto cnt = coreutils::parse::parse_uint64(*opt.value);
                if (!cnt) {
                    coreutils::error_msg(prog, "invalid line count: '{}'", *opt.value);
                    return coreutils::exit_code::kFailure;
                }
                if (!opts.head_count || *cnt < *opts.head_count) {
                    opts.head_count = *cnt;
                }
                break;
            }
            case 'o':
                opts.output_file = *opt.value;
                break;
            case kRandomSource:
                opts.random_source = *opt.value;
                break;
            case 'r':
                opts.repeat = true;
                break;
            case 'z':
                opts.delim = '\0';
                break;
            default:
                break;
        }
    }

    if (opts.echo_mode && opts.has_range) {
        coreutils::error_msg(prog, "cannot combine -e and -i options");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (opts.has_range && !parsed->operands.empty()) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[0]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (!opts.echo_mode && !opts.has_range && parsed->operands.size() > 1) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[1]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    std::optional<RandomEngine> rng;
    if (opts.random_source) {
        auto rfp = coreutils::io::open_input(*opts.random_source, true);
        if (!rfp) {
            coreutils::error_msg(prog, "{}", rfp.error());
            return coreutils::exit_code::kFailure;
        }
        rng.emplace(std::move(*rfp), *opts.random_source);
    } else {
        rng.emplace();
    }

    // Mode A: -i LO-HI (memory-efficient sparse Fisher-Yates or direct sampling)
    if (opts.has_range) {
        const bool empty_range = (opts.range_lo > opts.range_hi);
        const std::uint64_t range_size = empty_range ? 0ULL : (opts.range_hi - opts.range_lo + 1ULL);

        if (opts.head_count && *opts.head_count == 0) {
            // Still create/truncate output file if -o was specified
            if (opts.output_file && *opts.output_file != "-") {
                auto out = coreutils::io::open_output(*opts.output_file, true, false);
                if (!out) {
                    coreutils::error_msg(prog, "{}", out.error());
                    return coreutils::exit_code::kFailure;
                }
            }
            return coreutils::exit_code::kSuccess;
        }
        if (empty_range && opts.repeat) {
            coreutils::error_msg(prog, "no lines to repeat");
            return coreutils::exit_code::kFailure;
        }

        coreutils::io::UniqueFile out_owner(stdout, coreutils::io::FileCloser{false});
        if (opts.output_file && *opts.output_file != "-") {
            auto out = coreutils::io::open_output(*opts.output_file, true, false);
            if (!out) {
                coreutils::error_msg(prog, "{}", out.error());
                return coreutils::exit_code::kFailure;
            }
            out_owner = std::move(*out);
        }
        BufferedWriter writer(out_owner.get());

        if (empty_range) {
            return coreutils::exit_code::kSuccess;
        }

        if (opts.repeat) {
            std::uint64_t remaining = opts.head_count.value_or(std::numeric_limits<std::uint64_t>::max());
            const bool infinite = !opts.head_count.has_value();
            while (infinite || remaining-- > 0) {
                auto pick = rng->next_below(range_size);
                if (!pick) {
                    coreutils::error_msg(prog, "{}", pick.error());
                    return coreutils::exit_code::kFailure;
                }
                const std::string s = std::to_string(opts.range_lo + *pick);
                if (auto r = writer.write_line(s, opts.delim); !r) {
                    coreutils::error_msg(prog, "write error: {}", r.error());
                    return coreutils::exit_code::kFailure;
                }
            }
            if (auto r = writer.flush(); !r) {
                coreutils::error_msg(prog, "write error: {}", r.error());
                return coreutils::exit_code::kFailure;
            }
            return coreutils::exit_code::kSuccess;
        }

        const std::uint64_t count = opts.head_count ? std::min(*opts.head_count, range_size) : range_size;
        // Sparse Fisher-Yates when range is much larger than count
        if (range_size > 1'000'000ULL && count <= range_size / 4) {
            std::unordered_map<std::uint64_t, std::uint64_t> swapped;
            swapped.reserve(static_cast<std::size_t>(std::min<std::uint64_t>(count * 2, 4'000'000ULL)));
            auto get_val = [&](std::uint64_t idx) -> std::uint64_t {
                auto it = swapped.find(idx);
                return (it != swapped.end()) ? it->second : idx;
            };
            for (std::uint64_t i = 0; i < count; ++i) {
                auto off = rng->next_below(range_size - i);
                if (!off) {
                    coreutils::error_msg(prog, "{}", off.error());
                    return coreutils::exit_code::kFailure;
                }
                const std::uint64_t j = i + *off;
                const std::uint64_t vi = get_val(i);
                const std::uint64_t vj = get_val(j);
                swapped[j] = vi;
                const std::string s = std::to_string(opts.range_lo + vj);
                if (auto r = writer.write_line(s, opts.delim); !r) {
                    coreutils::error_msg(prog, "write error: {}", r.error());
                    return coreutils::exit_code::kFailure;
                }
            }
        } else {
            std::vector<std::uint64_t> vals(static_cast<std::size_t>(range_size));
            for (std::uint64_t i = 0; i < range_size; ++i) {
                vals[static_cast<std::size_t>(i)] = opts.range_lo + i;
            }
            for (std::uint64_t i = 0; i < count; ++i) {
                auto off = rng->next_below(range_size - i);
                if (!off) {
                    coreutils::error_msg(prog, "{}", off.error());
                    return coreutils::exit_code::kFailure;
                }
                const std::size_t si = static_cast<std::size_t>(i);
                const std::size_t sj = static_cast<std::size_t>(i + *off);
                std::swap(vals[si], vals[sj]);
                const std::string s = std::to_string(vals[si]);
                if (auto r = writer.write_line(s, opts.delim); !r) {
                    coreutils::error_msg(prog, "write error: {}", r.error());
                    return coreutils::exit_code::kFailure;
                }
            }
        }
        if (auto r = writer.flush(); !r) {
            coreutils::error_msg(prog, "write error: {}", r.error());
            return coreutils::exit_code::kFailure;
        }
        return coreutils::exit_code::kSuccess;
    }

    // Mode B: -e (echo args) or file/stdin lines
    std::vector<std::string> lines;
    bool used_reservoir = false;

    if (opts.echo_mode) {
        lines = parsed->operands;
    } else {
        const std::string_view in_path = parsed->operands.empty() ? "-" : std::string_view(parsed->operands[0]);
        auto in_fp = coreutils::io::open_input(in_path, true);
        if (!in_fp) {
            coreutils::error_msg(prog, "{}", in_fp.error());
            return coreutils::exit_code::kFailure;
        }

        // Use reservoir sampling when -n COUNT is bounded and not repeating
        const bool use_reservoir = !opts.repeat && opts.head_count.has_value() && *opts.head_count <= 2'000'000ULL;
        if (use_reservoir) {
            used_reservoir = true;
            const std::uint64_t k = *opts.head_count;
            lines.reserve(static_cast<std::size_t>(std::min<std::uint64_t>(k, 65536ULL)));
            std::string rec;
            std::uint64_t seen = 0;
            while (true) {
                auto ok = coreutils::io::read_record(in_fp->get(), rec, opts.delim);
                if (!ok) {
                    coreutils::error_msg(prog, "{}: {}", in_path, ok.error());
                    return coreutils::exit_code::kFailure;
                }
                if (!*ok) break;
                if (!rec.empty() && rec.back() == opts.delim) rec.pop_back();
                ++seen;
                if (k == 0) continue;
                if (lines.size() < k) {
                    lines.push_back(std::move(rec));
                } else {
                    auto j = rng->next_below(seen);
                    if (!j) {
                        coreutils::error_msg(prog, "{}", j.error());
                        return coreutils::exit_code::kFailure;
                    }
                    if (*j < k) {
                        lines[static_cast<std::size_t>(*j)] = std::move(rec);
                    }
                }
            }
        } else {
            std::string rec;
            while (true) {
                auto ok = coreutils::io::read_record(in_fp->get(), rec, opts.delim);
                if (!ok) {
                    coreutils::error_msg(prog, "{}: {}", in_path, ok.error());
                    return coreutils::exit_code::kFailure;
                }
                if (!*ok) break;
                if (!rec.empty() && rec.back() == opts.delim) rec.pop_back();
                lines.push_back(std::move(rec));
            }
        }
    }

    if (opts.head_count && *opts.head_count == 0) {
        if (opts.output_file && *opts.output_file != "-") {
            auto out = coreutils::io::open_output(*opts.output_file, true, false);
            if (!out) {
                coreutils::error_msg(prog, "{}", out.error());
                return coreutils::exit_code::kFailure;
            }
        }
        return coreutils::exit_code::kSuccess;
    }

    if (opts.repeat && lines.empty()) {
        coreutils::error_msg(prog, "no lines to repeat");
        return coreutils::exit_code::kFailure;
    }

    // All input is read; safe to open output even if it overwrites input file
    coreutils::io::UniqueFile out_owner(stdout, coreutils::io::FileCloser{false});
    if (opts.output_file && *opts.output_file != "-") {
        auto out = coreutils::io::open_output(*opts.output_file, true, false);
        if (!out) {
            coreutils::error_msg(prog, "{}", out.error());
            return coreutils::exit_code::kFailure;
        }
        out_owner = std::move(*out);
    }
    BufferedWriter writer(out_owner.get());

    if (lines.empty()) {
        return coreutils::exit_code::kSuccess;
    }

    if (opts.repeat) {
        const std::uint64_t n = lines.size();
        std::uint64_t remaining = opts.head_count.value_or(std::numeric_limits<std::uint64_t>::max());
        const bool infinite = !opts.head_count.has_value();
        while (infinite || remaining-- > 0) {
            auto idx = rng->next_below(n);
            if (!idx) {
                coreutils::error_msg(prog, "{}", idx.error());
                return coreutils::exit_code::kFailure;
            }
            if (auto r = writer.write_line(lines[static_cast<std::size_t>(*idx)], opts.delim); !r) {
                coreutils::error_msg(prog, "write error: {}", r.error());
                return coreutils::exit_code::kFailure;
            }
        }
    } else {
        const std::size_t n = lines.size();
        const std::size_t count = (used_reservoir || !opts.head_count)
            ? n
            : static_cast<std::size_t>(std::min<std::uint64_t>(*opts.head_count, n));

        for (std::size_t i = 0; i < count; ++i) {
            auto off = rng->next_below(n - i);
            if (!off) {
                coreutils::error_msg(prog, "{}", off.error());
                return coreutils::exit_code::kFailure;
            }
            const std::size_t j = i + static_cast<std::size_t>(*off);
            std::swap(lines[i], lines[j]);
            if (auto r = writer.write_line(lines[i], opts.delim); !r) {
                coreutils::error_msg(prog, "write error: {}", r.error());
                return coreutils::exit_code::kFailure;
            }
        }
    }

    if (auto r = writer.flush(); !r) {
        coreutils::error_msg(prog, "write error: {}", r.error());
        return coreutils::exit_code::kFailure;
    }
    return coreutils::exit_code::kSuccess;
}
