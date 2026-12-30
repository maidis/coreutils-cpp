// mkfifo — make FIFOs (named pipes).
//
// Key C++26 & design concepts:
//   - Declarative GNU CLI parsing with coreutils::args::OptionSpec
//   - Octal & symbolic mode calculation via coreutils::parse::apply_chmod_mode
//   - Cross-platform named pipe creation via coreutils::platform::create_fifo
//     and exact permission application via coreutils::platform::set_permissions
//
// Algorithm:
//   1. Parse options (-m/--mode, -Z/--context, --help, --version).
//   2. If -m MODE is given, evaluate MODE against 0666 with umask 0 and reject
//      special (non-rwx) permission bits just like GNU mkfifo.
//   3. For each NAME operand, create the FIFO via platform::create_fifo; if -m
//      was specified, apply exact permissions so umask does not strip requested
//      bits, and optionally apply SELinux context when --context=CTX is given.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <cstdint>
#include <filesystem>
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
    std::println("Usage: {} [OPTION]... NAME...", prog);
    std::println("Create named pipes (FIFOs) with the given NAMEs.");
    std::println("");
    std::println("  -m, --mode=MODE   set file permission bits to MODE, not a=rw - umask");
    std::println("  -Z                set the SELinux security context to default type");
    std::println("      --context[=CTX]  like -Z, or if CTX is specified then set the SELinux");
    std::println("                       or SMACK security context to CTX");
    std::println("      --help        display this help and exit");
    std::println("      --version     output version information and exit");
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "mkfifo");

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
                coreutils::print_version("mkfifo");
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

    if (parsed->operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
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

    int exit_status = coreutils::exit_code::kSuccess;

    for (const auto& name : parsed->operands) {
        const std::filesystem::path p(name);
        auto res = coreutils::platform::create_fifo(p, mode);
        if (!res) {
            coreutils::error_msg(prog, "{}", res.error());
            exit_status = coreutils::exit_code::kFailure;
            continue;
        }

        if (mode_str) {
            // Re-apply explicit mode so process umask does not strip requested bits.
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
    }

    return exit_status;
}
