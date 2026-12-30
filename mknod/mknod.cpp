// mknod — make block or character special files (and FIFOs).
//
// Key C++26 & design concepts:
//   - Strict integer parsing supporting decimal, octal (0...), and hex (0x...)
//     device major/minor numbers via coreutils::parse::parse_uint64
//   - Octal & symbolic mode parsing via coreutils::parse::apply_chmod_mode
//   - Cross-platform node creation via coreutils::platform::create_node
//
// Algorithm:
//   1. Parse options (-m/--mode, -Z/--context, --help, --version).
//   2. Validate operands: NAME TYPE [MAJOR MINOR].
//      - TYPE 'p' (FIFO): must not specify MAJOR/MINOR.
//      - TYPE 'b', 'c', 'u': must specify both MAJOR and MINOR.
//   3. Create the node via platform::create_node; if -m was given, apply exact
//      permissions so umask does not mask out explicitly requested bits.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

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

enum OptId : int {
    kOptHelp = 1000,
    kOptVersion,
    kOptContext,
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... NAME TYPE [MAJOR MINOR]", prog);
    std::println("Create the special file NAME of the given TYPE.");
    std::println("");
    std::println("  -m, --mode=MODE      set file permission bits to MODE, not a=rw - umask");
    std::println("  -Z                   set the SELinux security context to default type");
    std::println("      --context[=CTX]  like -Z, or if CTX is specified then set the SELinux");
    std::println("                       or SMACK security context to CTX");
    std::println("      --help           display this help and exit");
    std::println("      --version        output version information and exit");
    std::println("");
    std::println("Both MAJOR and MINOR must be specified when TYPE is b, c, or u, and they");
    std::println("must be omitted when TYPE is p. If MAJOR or MINOR begins with 0x or 0X,");
    std::println("it is interpreted as hexadecimal; otherwise, if it begins with 0, as octal;");
    std::println("otherwise, as decimal. TYPE may be:");
    std::println("  b      create a block (buffered) special file");
    std::println("  c, u   create a character (unbuffered) special file");
    std::println("  p      create a FIFO");
}

std::expected<std::uint32_t, std::string> parse_device_number(std::string_view s, std::string_view label) {
    if (s.empty()) {
        return std::unexpected(std::format("invalid {} device number '{}'", label, s));
    }
    int base = 10;
    std::string_view digits = s;
    if (s.starts_with("0x") || s.starts_with("0X")) {
        base = 16;
        digits = s.substr(2);
    } else if (s.size() > 1 && s[0] == '0') {
        base = 8;
        digits = s.substr(1);
    }
    auto val = coreutils::parse::parse_uint64(digits, base);
    if (!val || *val > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(std::format("invalid {} device number '{}'", label, s));
    }
    return static_cast<std::uint32_t>(*val);
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "mknod");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;
    static constexpr OptionSpec kSpecs[] = {
        {'m', "mode",     ArgRequirement::Required, 'm'},
        {'Z', "",         ArgRequirement::None,     'Z'},
        {'\0', "context", ArgRequirement::Optional, kOptContext},
        {'\0', "help",    ArgRequirement::None,     kOptHelp},
        {'\0', "version", ArgRequirement::None,     kOptVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, kSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    std::optional<std::string> mode_str;
    std::optional<std::string> security_ctx;

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kOptHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kOptVersion:
                coreutils::print_version("mknod");
                return coreutils::exit_code::kSuccess;
            case 'm':
                mode_str = *opt.value;
                break;
            case 'Z':
                break;
            case kOptContext:
                if (opt.value) security_ctx = *opt.value;
                break;
            default:
                break;
        }
    }

    const auto& ops = parsed->operands;
    if (ops.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    if (ops.size() < 2) {
        coreutils::error_msg(prog, "missing operand after '{}'", ops[0]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    const std::string& name = ops[0];
    const std::string& type_str = ops[1];
    if (type_str.size() != 1) {
        coreutils::error_msg(prog, "invalid device type '{}'", type_str);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }
    const char type = type_str[0];

    std::uint32_t major_dev = 0;
    std::uint32_t minor_dev = 0;

    if (type == 'p') {
        if (ops.size() > 2) {
            coreutils::error_msg(prog, "extra operand '{}'", ops[2]);
            std::println(stderr, "Fifos do not have major and minor device numbers.");
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
    } else if (type == 'b' || type == 'c' || type == 'u') {
        if (ops.size() < 4) {
            coreutils::error_msg(prog, "missing operand after '{}'", ops.back());
            std::println(stderr, "Special files require major and minor device numbers.");
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        if (ops.size() > 4) {
            coreutils::error_msg(prog, "extra operand '{}'", ops[4]);
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        auto maj = parse_device_number(ops[2], "major");
        if (!maj) {
            coreutils::error_msg(prog, "{}", maj.error());
            return coreutils::exit_code::kFailure;
        }
        auto min = parse_device_number(ops[3], "minor");
        if (!min) {
            coreutils::error_msg(prog, "{}", min.error());
            return coreutils::exit_code::kFailure;
        }
        major_dev = *maj;
        minor_dev = *min;
    } else {
        coreutils::error_msg(prog, "invalid device type '{}'", type_str);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    std::uint32_t mode = 0666U;
    if (mode_str) {
        auto computed = coreutils::parse::apply_chmod_mode(*mode_str, 0666U, false, 0U);
        if (!computed) {
            coreutils::error_msg(prog, "{}", computed.error());
            return coreutils::exit_code::kFailure;
        }
        if ((*computed & ~0777U) != 0) {
            coreutils::error_msg(prog, "mode must specify only file permission bits");
            return coreutils::exit_code::kFailure;
        }
        mode = *computed;
    }

    const std::filesystem::path p(name);
    auto res = coreutils::platform::create_node(p, type, mode, major_dev, minor_dev);
    if (!res) {
        coreutils::error_msg(prog, "{}", res.error());
        return coreutils::exit_code::kFailure;
    }

    int exit_status = coreutils::exit_code::kSuccess;
    if (mode_str) {
        auto perm_res = coreutils::platform::set_permissions(p, mode, false);
        if (!perm_res) {
            coreutils::error_msg(prog, "cannot set permissions of '{}': {}", name, perm_res.error());
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    if (security_ctx) {
        auto ctx_res = coreutils::platform::set_security_context(p, *security_ctx, false);
        if (!ctx_res) {
            coreutils::error_msg(prog, "{}", ctx_res.error());
            exit_status = coreutils::exit_code::kFailure;
        }
    }

    return exit_status;
}
