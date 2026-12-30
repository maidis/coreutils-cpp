// ============================================================================
// truncate - shrink or extend the size of a file to the specified size
// ============================================================================
//
// Utility overview:
//   Adjusts one or more files to an exact or relative byte (or I/O block)
//   size. Supports GNU size prefixes (+, -, <, >, /, %), reference file sizing
//   (-r/--reference), no-create mode (-c), and I/O block scaling (-o).
//
// Key C++26 concepts & design:
//   - Strongly-typed RelativeMode enum and std::expected size-expression parser
//     building on coreutils::parse::parse_size for all GNU suffixes.
//   - Overflow-safe unsigned arithmetic for extend (+), shrink (-), clamp
//     (<, >), and round-down/round-up multiple (/, %) operations.
//   - Cross-platform truncation via coreutils::platform::truncate_file.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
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

namespace {

enum OptId {
    kOptHelp = 256,
    kOptVersion,
};

constexpr std::array<coreutils::args::OptionSpec, 6> kOptionSpecs = {{
    {'c', "no-create", coreutils::args::ArgRequirement::None,     'c'},
    {'o', "io-blocks", coreutils::args::ArgRequirement::None,     'o'},
    {'r', "reference", coreutils::args::ArgRequirement::Required, 'r'},
    {'s', "size",      coreutils::args::ArgRequirement::Required, 's'},
    {'\0', "help",     coreutils::args::ArgRequirement::None,     kOptHelp},
    {'\0', "version",  coreutils::args::ArgRequirement::None,     kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} OPTION... FILE...", prog);
    std::println("Shrink or extend the size of each FILE to the specified size.");
    std::println("");
    std::println("A FILE argument that does not exist is created.");
    std::println("");
    std::println("  -c, --no-create        do not create any files");
    std::println("  -o, --io-blocks        treat SIZE as number of IO blocks instead of bytes");
    std::println("  -r, --reference=RFILE  base size on RFILE");
    std::println("  -s, --size=SIZE        set or adjust the file size by SIZE bytes");
    std::println("      --help             display this help and exit");
    std::println("      --version          output version information and exit");
    std::println("");
    std::println("SIZE may also be prefixed by one of the following modifying characters:");
    std::println("  '+' extend by, '-' reduce by, '<' at most, '>' at least,");
    std::println("  '/' round down to multiple of, '%' round up to multiple of.");
}

enum class SizeOp {
    Exact,
    Extend,     // '+'
    Reduce,     // '-'
    AtMost,     // '<'
    AtLeast,    // '>'
    RoundDown,  // '/'
    RoundUp,    // '%'
};

struct SizeSpec {
    SizeOp op = SizeOp::Exact;
    std::uint64_t value = 0;
};

std::expected<SizeSpec, std::string> parse_truncate_size(std::string_view raw) {
    std::string_view s = raw;
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    if (s.empty()) {
        return std::unexpected(std::format("Invalid number: '{}'", raw));
    }

    SizeOp op = SizeOp::Exact;
    switch (s.front()) {
        case '+': op = SizeOp::Extend;    s.remove_prefix(1); break;
        case '-': op = SizeOp::Reduce;    s.remove_prefix(1); break;
        case '<': op = SizeOp::AtMost;    s.remove_prefix(1); break;
        case '>': op = SizeOp::AtLeast;   s.remove_prefix(1); break;
        case '/': op = SizeOp::RoundDown; s.remove_prefix(1); break;
        case '%': op = SizeOp::RoundUp;   s.remove_prefix(1); break;
        default: break;
    }

    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }

    auto val = coreutils::parse::parse_size(s);
    if (!val) {
        return std::unexpected(std::format("Invalid number: '{}'", raw));
    }
    if ((op == SizeOp::RoundDown || op == SizeOp::RoundUp) && *val == 0) {
        return std::unexpected("division by zero");
    }
    return SizeSpec{.op = op, .value = *val};
}

std::expected<std::uint64_t, std::string>
compute_target_size(std::uint64_t base_size, const SizeSpec& spec, std::uint64_t block_mult) {
    if (spec.value > 0 && block_mult > std::numeric_limits<std::uint64_t>::max() / spec.value) {
        return std::unexpected("size overflow");
    }
    const std::uint64_t amount = spec.value * block_mult;

    switch (spec.op) {
        case SizeOp::Exact:
            return amount;
        case SizeOp::Extend:
            if (amount > std::numeric_limits<std::uint64_t>::max() - base_size) {
                return std::unexpected("size overflow");
            }
            return base_size + amount;
        case SizeOp::Reduce:
            return (base_size > amount) ? (base_size - amount) : 0ULL;
        case SizeOp::AtMost:
            return std::min(base_size, amount);
        case SizeOp::AtLeast:
            return std::max(base_size, amount);
        case SizeOp::RoundDown:
            if (amount == 0) return std::unexpected("division by zero");
            return (base_size / amount) * amount;
        case SizeOp::RoundUp: {
            if (amount == 0) return std::unexpected("division by zero");
            const std::uint64_t rem = base_size % amount;
            if (rem == 0) return base_size;
            const std::uint64_t add = amount - rem;
            if (add > std::numeric_limits<std::uint64_t>::max() - base_size) {
                return std::unexpected("size overflow");
            }
            return base_size + add;
        }
    }
    return base_size;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "truncate");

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
        coreutils::print_version("truncate");
        return coreutils::exit_code::kSuccess;
    }

    const bool no_create = parsed->has('c');
    const bool io_blocks = parsed->has('o');
    const auto ref_file = parsed->last_value('r');
    const auto size_arg = parsed->last_value('s');

    if (!ref_file && !size_arg) {
        coreutils::error_msg(prog, "you must specify either '--size' or '--reference'");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (io_blocks && !size_arg) {
        coreutils::error_msg(prog, "'--io-blocks' was specified but '--size' was not");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    std::optional<SizeSpec> size_spec;
    if (size_arg) {
        auto s = parse_truncate_size(*size_arg);
        if (!s) {
            coreutils::error_msg(prog, "{}", s.error());
            return coreutils::exit_code::kFailure;
        }
        size_spec = *s;
    }

    if (ref_file && size_spec && size_spec->op == SizeOp::Exact) {
        coreutils::error_msg(prog, "you must specify a relative '--size' with '--reference'");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->operands.empty()) {
        coreutils::error_msg(prog, "missing file operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    std::optional<std::uint64_t> ref_size;
    if (ref_file) {
        auto st = coreutils::platform::stat_file(std::filesystem::path(*ref_file), true);
        if (!st) {
            coreutils::error_msg(prog, "cannot stat '{}': {}", *ref_file, st.error());
            return coreutils::exit_code::kFailure;
        }
        ref_size = st->size;
    }

    int exit_status = coreutils::exit_code::kSuccess;
    for (const auto& file_str : parsed->operands) {
        const std::filesystem::path path(file_str);
        auto st = coreutils::platform::stat_file(path, true);
        if (!st) {
            if (no_create) {
                continue;
            }
            // Create empty file first.
            auto created = coreutils::io::open_output(file_str, true, true);
            if (!created) {
                coreutils::error_msg(prog, "cannot open '{}' for writing: {}", file_str, created.error());
                exit_status = coreutils::exit_code::kFailure;
                continue;
            }
            created->reset();
            st = coreutils::platform::stat_file(path, true);
            if (!st) {
                coreutils::error_msg(prog, "cannot stat '{}': {}", file_str, st.error());
                exit_status = coreutils::exit_code::kFailure;
                continue;
            }
        }

        const std::uint64_t base_size = ref_size.value_or(st->size);
        const std::uint64_t blk_mult = io_blocks ? (st->blksize > 0 ? st->blksize : 4096ULL) : 1ULL;

        std::uint64_t target = base_size;
        if (size_spec) {
            auto computed = compute_target_size(base_size, *size_spec, blk_mult);
            if (!computed) {
                coreutils::error_msg(prog, "failed to truncate '{}': {}", file_str, computed.error());
                exit_status = coreutils::exit_code::kFailure;
                continue;
            }
            target = *computed;
        }

        if (auto res = coreutils::platform::truncate_file(path, target); !res) {
            coreutils::error_msg(prog, "{}", res.error());
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
