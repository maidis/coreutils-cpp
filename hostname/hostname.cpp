// ============================================================================
// hostname — show or set the system's host name (GNU Coreutils drop-in)
// ============================================================================
//
// Utility overview:
//   Displays the current network node hostname, its short (unqualified) form,
//   its DNS domain, or its fully qualified domain name (FQDN). When invoked
//   with a single NAME operand, sets the system hostname via the platform API.
//
// Key Modern C++26 concepts demonstrated:
//   - `std::expected` monadic/explicit error handling for OS calls.
//   - `std::string_view` slicing for zero-copy short-name / domain extraction.
//   - Portable conditional compilation separating POSIX `getaddrinfo(3)` from
//     Win32 `GetComputerNameExA` without requiring extra linker libraries.
//   - `std::println` for concise, type-safe stdout/stderr formatting.
//
// Algorithm design:
//   1. Parse options (`-s`, `-f/--fqdn/--long`, `-d/--domain`, `--help`,
//      `--version`) and validate operand counts.
//   2. If a NAME operand is provided (without query-only flags), delegate to
//      `coreutils::platform::set_hostname(name)`.
//   3. Otherwise query `coreutils::platform::get_hostname()`, optionally
//      resolving the canonical FQDN via DNS/Win32 or trimming at the first
//      dot for `-s`/`-d`.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <print>
#include <string>
#include <string_view>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <netdb.h>
#  include <sys/socket.h>
#  include <sys/types.h>
#endif

namespace {

enum OptionId : int {
    kOptHelp = 256,
    kOptVersion,
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [NAME]", prog);
    std::println("Print or set the hostname of the current system.");
    std::println("");
    std::println("  -s, --short      short host name (cut at the first dot)");
    std::println("  -f, --fqdn, --long");
    std::println("                   long host name (FQDN)");
    std::println("  -d, --domain     DNS domain name");
    std::println("      --help       display this help and exit");
    std::println("      --version    output version information and exit");
}

std::string resolve_fqdn(const std::string& host) {
#if defined(_WIN32)
    char buf[256]{};
    DWORD len = sizeof(buf);
    if (GetComputerNameExA(ComputerNameDnsFullyQualified, buf, &len) && len > 0) {
        return std::string(buf, len);
    }
    return host;
#else
    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_CANONNAME;

    struct addrinfo* res = nullptr;
    if (::getaddrinfo(host.c_str(), nullptr, &hints, &res) == 0 && res != nullptr) {
        std::string canonical = host;
        if (res->ai_canonname && res->ai_canonname[0] != '\0') {
            canonical = res->ai_canonname;
        }
        ::freeaddrinfo(res);
        return canonical;
    }
    return host;
#endif
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);

    const std::string prog = coreutils::args::program_name(argc, argv, "hostname");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;

    static constexpr std::array<OptionSpec, 7> kOptions{{
        {'s', "short",   ArgRequirement::None, 0},
        {'f', "fqdn",    ArgRequirement::None, 0},
        {'\0', "long",   ArgRequirement::None, 'f'},
        {'d', "domain",  ArgRequirement::None, 0},
        {'\0', "help",   ArgRequirement::None, kOptHelp},
        {'\0', "version", ArgRequirement::None, kOptVersion},
        {'V', "",        ArgRequirement::None, kOptVersion},
    }};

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
        coreutils::print_version("hostname");
        return coreutils::exit_code::kSuccess;
    }

    const bool opt_short  = parsed->has('s');
    const bool opt_fqdn   = parsed->has_id('f');
    const bool opt_domain = parsed->has('d');

    if (parsed->operands.size() > 1) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[1]);
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    // Setting the hostname when a NAME operand is supplied.
    if (parsed->operands.size() == 1) {
        if (opt_short || opt_fqdn || opt_domain) {
            coreutils::error_msg(prog, "extra operand '{}'", parsed->operands[0]);
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        auto res = coreutils::platform::set_hostname(parsed->operands[0]);
        if (!res) {
            coreutils::error_msg(prog, "{}", res.error());
            return coreutils::exit_code::kFailure;
        }
        return coreutils::exit_code::kSuccess;
    }

    auto host = coreutils::platform::get_hostname();
    if (!host) {
        coreutils::error_msg(prog, "cannot determine name of host: {}", host.error());
        return coreutils::exit_code::kFailure;
    }

    if (opt_short) {
        const std::string_view sv(*host);
        const std::size_t dot = sv.find('.');
        std::println("{}", dot == std::string_view::npos ? sv : sv.substr(0, dot));
    } else if (opt_domain) {
        const std::string fqdn = resolve_fqdn(*host);
        const std::string_view sv(fqdn);
        const std::size_t dot = sv.find('.');
        if (dot != std::string_view::npos && dot + 1 < sv.size()) {
            std::println("{}", sv.substr(dot + 1));
        } else {
            std::println("");
        }
    } else if (opt_fqdn) {
        std::println("{}", resolve_fqdn(*host));
    } else {
        std::println("{}", *host);
    }

    return coreutils::exit_code::kSuccess;
}
