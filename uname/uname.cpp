// ============================================================================
// uname — print system information (GNU Coreutils drop-in replacement)
// ============================================================================
//
// Utility overview:
//   Prints selected kernel, host, hardware, and operating system attributes
//   from the current platform. Defaults to kernel name (-s) when no options
//   are provided, and prints all known fields in canonical GNU order for -a.
//
// Key Modern C++26 concepts demonstrated:
//   - Scoped enum bitmasks with `constexpr` bitwise operators for type-safe
//     field selection.
//   - `std::array` and `std::span` for zero-allocation declarative option
//     specifications and ordered field descriptors.
//   - `std::println` / `std::print` for type-safe, locale-independent output.
//   - `std::expected` error propagation from `coreutils::args::parse`.
//
// Algorithm design:
//   1. Parse CLI options into a compact bitmask of requested system fields.
//   2. Query `coreutils::platform::get_system_info()` once (cross-platform
//      POSIX `uname(2)` / Win32 `GetNativeSystemInfo`).
//   3. Iterate through the 8 canonical GNU fields in fixed order, emitting
//      each requested field separated by a single space. Under `-a/--all`,
//      `-p` (processor) and `-i` (hardware-platform) are omitted if unknown,
//      matching GNU Coreutils semantics.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cstdint>
#include <print>
#include <string>
#include <string_view>

#if defined(__sun) || defined(__SVR4)
#  include <sys/systeminfo.h>
#elif defined(__APPLE__)
#  include <mach/machine.h>
#  include <sys/sysctl.h>
#endif

namespace {

enum class Field : std::uint32_t {
    None             = 0,
    KernelName       = 1U << 0,
    NodeName         = 1U << 1,
    KernelRelease    = 1U << 2,
    KernelVersion    = 1U << 3,
    Machine          = 1U << 4,
    Processor        = 1U << 5,
    HardwarePlatform = 1U << 6,
    OperatingSystem  = 1U << 7,
    All              = (1U << 8) - 1U,
};

constexpr Field operator|(Field a, Field b) noexcept {
    return static_cast<Field>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

constexpr Field& operator|=(Field& a, Field b) noexcept {
    a = a | b;
    return a;
}

constexpr bool has_field(Field mask, Field flag) noexcept {
    return (static_cast<std::uint32_t>(mask) & static_cast<std::uint32_t>(flag)) != 0;
}

enum OptionId : int {
    kOptHelp = 256,
    kOptVersion,
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]...", prog);
    std::println("Print certain system information.  With no OPTION, same as -s.");
    std::println("");
    std::println("  -a, --all                print all information, in the following order,");
    std::println("                             except omit -p and -i if unknown:");
    std::println("  -s, --kernel-name        print the kernel name");
    std::println("  -n, --nodename           print the network node hostname");
    std::println("  -r, --kernel-release     print the kernel release");
    std::println("  -v, --kernel-version     print the kernel version");
    std::println("  -m, --machine            print the machine hardware name");
    std::println("  -p, --processor          print the processor type (non-portable)");
    std::println("  -i, --hardware-platform  print the hardware platform (non-portable)");
    std::println("  -o, --operating-system   print the operating system");
    std::println("      --help               display this help and exit");
    std::println("      --version            output version information and exit");
}

std::string detect_processor(const coreutils::platform::SystemInfo& info) {
#if defined(SI_ARCHITECTURE)
    char buf[256]{};
    if (::sysinfo(SI_ARCHITECTURE, buf, sizeof(buf)) >= 0 && buf[0] != '\0') {
        return std::string(buf);
    }
#elif defined(__APPLE__)
    (void)info;
    cpu_type_t cputype = 0;
    std::size_t len = sizeof(cputype);
    if (::sysctlbyname("hw.cputype", &cputype, &len, nullptr, 0) == 0) {
        if (cputype == CPU_TYPE_ARM64 || cputype == CPU_TYPE_ARM) return "arm";
        if (cputype == CPU_TYPE_X86_64 || cputype == CPU_TYPE_X86) return "i386";
        if (cputype == CPU_TYPE_POWERPC || cputype == CPU_TYPE_POWERPC64) return "powerpc";
    }
#elif defined(__linux__)
    if (!info.machine.empty()) return info.machine;
#else
    (void)info;
#endif
    return "unknown";
}

std::string detect_hardware_platform(const coreutils::platform::SystemInfo& info) {
#if defined(SI_PLATFORM)
    char buf[256]{};
    if (::sysinfo(SI_PLATFORM, buf, sizeof(buf)) >= 0 && buf[0] != '\0') {
        return std::string(buf);
    }
#elif defined(__linux__)
    if (!info.machine.empty()) return info.machine;
#else
    (void)info;
#endif
    return "unknown";
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);

    const std::string prog = coreutils::args::program_name(argc, argv, "uname");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;

    static constexpr std::array<OptionSpec, 11> kOptions{{
        {'a', "all",               ArgRequirement::None, 0},
        {'s', "kernel-name",       ArgRequirement::None, 0},
        {'n', "nodename",          ArgRequirement::None, 0},
        {'r', "kernel-release",    ArgRequirement::None, 0},
        {'v', "kernel-version",    ArgRequirement::None, 0},
        {'m', "machine",           ArgRequirement::None, 0},
        {'p', "processor",         ArgRequirement::None, 0},
        {'i', "hardware-platform", ArgRequirement::None, 0},
        {'o', "operating-system",  ArgRequirement::None, 0},
        {'\0', "help",             ArgRequirement::None, kOptHelp},
        {'\0', "version",          ArgRequirement::None, kOptVersion},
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
        coreutils::print_version("uname");
        return coreutils::exit_code::kSuccess;
    }

    if (!parsed->operands.empty()) {
        coreutils::error_msg(prog, "extra operand '{}'", parsed->operands.front());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    Field requested = Field::None;
    Field explicit_fields = Field::None;
    bool all_requested = false;

    for (const auto& opt : parsed->options) {
        switch (opt.short_name) {
            case 'a':
                all_requested = true;
                requested |= Field::All;
                break;
            case 's':
                requested |= Field::KernelName;
                explicit_fields |= Field::KernelName;
                break;
            case 'n':
                requested |= Field::NodeName;
                explicit_fields |= Field::NodeName;
                break;
            case 'r':
                requested |= Field::KernelRelease;
                explicit_fields |= Field::KernelRelease;
                break;
            case 'v':
                requested |= Field::KernelVersion;
                explicit_fields |= Field::KernelVersion;
                break;
            case 'm':
                requested |= Field::Machine;
                explicit_fields |= Field::Machine;
                break;
            case 'p':
                requested |= Field::Processor;
                explicit_fields |= Field::Processor;
                break;
            case 'i':
                requested |= Field::HardwarePlatform;
                explicit_fields |= Field::HardwarePlatform;
                break;
            case 'o':
                requested |= Field::OperatingSystem;
                explicit_fields |= Field::OperatingSystem;
                break;
            default:
                break;
        }
    }

    if (requested == Field::None) {
        requested = Field::KernelName;
    }

    const coreutils::platform::SystemInfo info = coreutils::platform::get_system_info();
    const std::string processor = detect_processor(info);
    const std::string hardware_platform = detect_hardware_platform(info);

    struct FieldEntry {
        Field flag;
        std::string_view value;
        bool omit_if_unknown_in_all;
    };

    const std::array<FieldEntry, 8> entries{{
        {Field::KernelName,       info.sysname,      false},
        {Field::NodeName,         info.nodename,     false},
        {Field::KernelRelease,    info.release,      false},
        {Field::KernelVersion,    info.version,      false},
        {Field::Machine,          info.machine,      false},
        {Field::Processor,        processor,         true},
        {Field::HardwarePlatform, hardware_platform, true},
        {Field::OperatingSystem,  info.os_name,      false},
    }};

    bool first = true;
    for (const auto& entry : entries) {
        if (!has_field(requested, entry.flag)) {
            continue;
        }
        // GNU rule: -a omits -p and -i when unknown, unless explicitly requested.
        if (entry.omit_if_unknown_in_all && all_requested &&
            !has_field(explicit_fields, entry.flag) && entry.value == "unknown") {
            continue;
        }
        if (!first) {
            std::print(" ");
        }
        std::print("{}", entry.value.empty() ? "unknown" : entry.value);
        first = false;
    }
    std::println("");

    return coreutils::exit_code::kSuccess;
}
