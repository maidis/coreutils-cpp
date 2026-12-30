// mktemp — create a temporary file or directory, safely, and print its name.
//
// Key C++26 & design concepts:
//   - Cryptographically-seeded random template substitution (std::random_device
//     mixed into an unbiased alphanumeric generator for trailing X's)
//   - Atomic O_CREAT | O_EXCL (0600) file creation and mkdir (0700) on POSIX,
//     with CREATE_NEW Win32 fallback on Windows — eliminating TOCTOU races
//   - Full GNU --suffix, -p/--tmpdir[=DIR], -t, -d, -u/--dry-run, -q semantics
//
// Algorithm:
//   1. Parse options and validate TEMPLATE (default: "tmp.XXXXXXXXXX" in tmpdir).
//   2. Locate the final contiguous run of at least 3 'X' characters (honoring
//      explicit --suffix or implicit suffix when TEMPLATE does not end with 'X').
//   3. Resolve the parent directory from -t / -p / --tmpdir / $TMPDIR / system temp.
//   4. Loop generating random [A-Za-z0-9] names and atomically creating the file
//      or directory (or checking non-existence under -u), retrying only on EEXIST.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <random>
#include <string>
#include <string_view>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <fcntl.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

namespace {

enum OptId : int {
    kOptHelp = 1000,
    kOptVersion,
    kOptSuffix,
    kOptTmpdir,
};

struct MktempOptions {
    bool directory = false;
    bool dry_run = false;
    bool quiet = false;
    bool deprecated_t = false;
    bool use_tmpdir = false;
    std::optional<std::string> tmpdir_arg;
    std::optional<std::string> suffix;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [TEMPLATE]", prog);
    std::println("Create a temporary file or directory, safely, and print its name.");
    std::println("TEMPLATE must contain at least 3 consecutive 'X's in last component.");
    std::println("If TEMPLATE is not specified, use tmp.XXXXXXXXXX, and --tmpdir is implied.");
    std::println("");
    std::println("  -d, --directory     create a directory, not a file");
    std::println("  -u, --dry-run       do not create anything; merely print a name (unsafe)");
    std::println("  -q, --quiet         suppress diagnostics about file/dir-creation failure");
    std::println("      --suffix=SUFF   append SUFF to TEMPLATE; SUFF must not contain a slash.");
    std::println("                        This option is implied if TEMPLATE does not end in X");
    std::println("  -p DIR, --tmpdir[=DIR]");
    std::println("                      interpret TEMPLATE relative to DIR; if DIR is not");
    std::println("                        specified, use $TMPDIR if set, else /tmp. With");
    std::println("                        this option, TEMPLATE must not be an absolute name;");
    std::println("                        unlike with -t, TEMPLATE may contain slashes, but");
    std::println("                        mktemp creates only the final component");
    std::println("  -t                  interpret TEMPLATE as a single file name component,");
    std::println("                        relative to a directory: $TMPDIR, if set; else the");
    std::println("                        directory specified via -p; else /tmp [deprecated]");
    std::println("      --help          display this help and exit");
    std::println("      --version       output version information and exit");
}

bool contains_separator(std::string_view s) noexcept {
#if defined(_WIN32)
    return s.find('/') != std::string_view::npos || s.find('\\') != std::string_view::npos;
#else
    return s.find('/') != std::string_view::npos;
#endif
}

std::filesystem::path default_system_temp_dir() {
#if defined(_WIN32)
    std::error_code ec;
    auto p = std::filesystem::temp_directory_path(ec);
    return ec ? std::filesystem::path("C:\\Temp") : p;
#else
    return std::filesystem::path("/tmp");
#endif
}

enum class CreateOutcome {
    Created,
    Exists,
    Error,
};

std::pair<CreateOutcome, std::string> try_create_temp(const std::filesystem::path& path,
                                                      bool directory,
                                                      bool dry_run) {
    if (dry_run) {
        std::error_code ec;
        const auto st = std::filesystem::symlink_status(path, ec);
        if (st.type() != std::filesystem::file_type::not_found && !ec) {
            return {CreateOutcome::Exists, {}};
        }
        return {CreateOutcome::Created, {}};
    }

#if defined(_WIN32)
    const std::wstring wpath = path.wstring();
    if (directory) {
        if (CreateDirectoryW(wpath.c_str(), nullptr)) {
            return {CreateOutcome::Created, {}};
        }
        const DWORD err = GetLastError();
        if (err == ERROR_ALREADY_EXISTS) return {CreateOutcome::Exists, {}};
        return {CreateOutcome::Error, std::format("Windows error {}", err)};
    } else {
        HANDLE h = CreateFileW(wpath.c_str(),
                               GENERIC_READ | GENERIC_WRITE,
                               0,
                               nullptr,
                               CREATE_NEW,
                               FILE_ATTRIBUTE_NORMAL,
                               nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            return {CreateOutcome::Created, {}};
        }
        const DWORD err = GetLastError();
        if (err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS) {
            return {CreateOutcome::Exists, {}};
        }
        return {CreateOutcome::Error, std::format("Windows error {}", err)};
    }
#else
    if (directory) {
        if (::mkdir(path.c_str(), 0700) == 0) {
            return {CreateOutcome::Created, {}};
        }
        if (errno == EEXIST) return {CreateOutcome::Exists, {}};
        return {CreateOutcome::Error, coreutils::io::errno_message(errno)};
    } else {
        const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0) {
            ::close(fd);
            return {CreateOutcome::Created, {}};
        }
        if (errno == EEXIST) return {CreateOutcome::Exists, {}};
        return {CreateOutcome::Error, coreutils::io::errno_message(errno)};
    }
#endif
}

struct TemplateParts {
    std::string prefix;
    std::size_t x_count = 0;
    std::string suffix;
};

std::expected<TemplateParts, std::string>
parse_template(std::string_view tmpl, const std::optional<std::string>& explicit_suffix) {
    if (explicit_suffix) {
        if (contains_separator(*explicit_suffix)) {
            return std::unexpected(std::format("invalid suffix '{}', contains directory separator", *explicit_suffix));
        }
        std::size_t x_end = tmpl.size();
        std::size_t x_start = x_end;
        while (x_start > 0 && tmpl[x_start - 1] == 'X') --x_start;
        const std::size_t x_count = x_end - x_start;
        if (x_count < 3) {
            return std::unexpected(std::format("too few X's in template '{}'", tmpl));
        }
        return TemplateParts{
            .prefix = std::string(tmpl.substr(0, x_start)),
            .x_count = x_count,
            .suffix = *explicit_suffix,
        };
    }

    // Locate the final component so we never replace 'X's in parent directory names.
#if defined(_WIN32)
    const std::size_t slash_pos = tmpl.find_last_of("/\\");
#else
    const std::size_t slash_pos = tmpl.find_last_of('/');
#endif
    const std::size_t comp_start = (slash_pos == std::string_view::npos) ? 0 : slash_pos + 1;

    // Find the last run of 'X's within the final component.
    std::size_t x_end = tmpl.size();
    while (x_end > comp_start && tmpl[x_end - 1] != 'X') --x_end;
    std::size_t x_start = x_end;
    while (x_start > comp_start && tmpl[x_start - 1] == 'X') --x_start;

    const std::size_t x_count = x_end - x_start;
    if (x_count < 3) {
        return std::unexpected(std::format("too few X's in template '{}'", tmpl));
    }

    return TemplateParts{
        .prefix = std::string(tmpl.substr(0, x_start)),
        .x_count = x_count,
        .suffix = std::string(tmpl.substr(x_end)),
    };
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "mktemp");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;
    static constexpr OptionSpec kSpecs[] = {
        {'d', "directory", ArgRequirement::None,     'd'},
        {'u', "dry-run",   ArgRequirement::None,     'u'},
        {'q', "quiet",     ArgRequirement::None,     'q'},
        {'\0', "suffix",   ArgRequirement::Required, kOptSuffix},
        {'p', "",          ArgRequirement::Required, 'p'},
        {'\0', "tmpdir",   ArgRequirement::Optional, kOptTmpdir},
        {'t', "",          ArgRequirement::None,     't'},
        {'\0', "help",     ArgRequirement::None,     kOptHelp},
        {'\0', "version",  ArgRequirement::None,     kOptVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, kSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    MktempOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kOptHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kOptVersion:
                coreutils::print_version("mktemp");
                return coreutils::exit_code::kSuccess;
            case 'd': opts.directory = true; break;
            case 'u': opts.dry_run = true; break;
            case 'q': opts.quiet = true; break;
            case kOptSuffix: opts.suffix = *opt.value; break;
            case 'p':
                opts.use_tmpdir = true;
                opts.tmpdir_arg = *opt.value;
                break;
            case kOptTmpdir:
                opts.use_tmpdir = true;
                if (opt.value && !opt.value->empty()) {
                    opts.tmpdir_arg = *opt.value;
                }
                break;
            case 't':
                opts.deprecated_t = true;
                opts.use_tmpdir = true;
                break;
            default: break;
        }
    }

    if (parsed->operands.size() > 1) {
        coreutils::error_msg(prog, "too many templates");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    std::string tmpl;
    const bool user_supplied_template = !parsed->operands.empty();
    if (user_supplied_template) {
        tmpl = parsed->operands[0];
    } else {
        tmpl = "tmp.XXXXXXXXXX";
        opts.use_tmpdir = true;
    }

    if (opts.deprecated_t && contains_separator(tmpl)) {
        coreutils::error_msg(prog, "invalid template, '{}', contains directory separator", tmpl);
        return coreutils::exit_code::kFailure;
    }

    if (opts.use_tmpdir && user_supplied_template && std::filesystem::path(tmpl).is_absolute()) {
        coreutils::error_msg(prog, "invalid template, '{}'; with --tmpdir, it may not be absolute", tmpl);
        return coreutils::exit_code::kFailure;
    }

    auto parts = parse_template(tmpl, opts.suffix);
    if (!parts) {
        coreutils::error_msg(prog, "{}", parts.error());
        return coreutils::exit_code::kFailure;
    }

    std::filesystem::path base_dir;
    if (opts.use_tmpdir) {
        auto env_tmpdir = coreutils::platform::get_env_var("TMPDIR");
        const bool has_env = env_tmpdir && !env_tmpdir->empty();

        if (opts.deprecated_t) {
            if (has_env) base_dir = std::filesystem::path(*env_tmpdir);
            else if (opts.tmpdir_arg && !opts.tmpdir_arg->empty()) base_dir = std::filesystem::path(*opts.tmpdir_arg);
            else base_dir = default_system_temp_dir();
        } else {
            if (opts.tmpdir_arg && !opts.tmpdir_arg->empty()) base_dir = std::filesystem::path(*opts.tmpdir_arg);
            else if (has_env) base_dir = std::filesystem::path(*env_tmpdir);
            else base_dir = default_system_temp_dir();
        }
    }

    // Seed CSPRNG with multiple std::random_device words + high-resolution clock.
    std::random_device rd;
    std::array<std::uint32_t, 8> seed_data{};
    for (auto& w : seed_data) w = rd();
    seed_data[0] ^= static_cast<std::uint32_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    std::seed_seq seq(seed_data.begin(), seed_data.end());
    std::mt19937_64 rng(seq);

    static constexpr std::string_view kAlphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    std::uniform_int_distribution<std::size_t> dist(0, kAlphabet.size() - 1);

    constexpr int kMaxAttempts = 65536;
    std::string random_part(parts->x_count, 'X');

    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        for (char& ch : random_part) {
            ch = kAlphabet[dist(rng)];
        }
        const std::string leaf = parts->prefix + random_part + parts->suffix;
        const std::filesystem::path candidate = opts.use_tmpdir ? (base_dir / leaf) : std::filesystem::path(leaf);

        auto [outcome, err] = try_create_temp(candidate, opts.directory, opts.dry_run);
        if (outcome == CreateOutcome::Created) {
            std::println("{}", candidate.string());
            return coreutils::exit_code::kSuccess;
        }
        if (outcome == CreateOutcome::Error) {
            if (!opts.quiet) {
                coreutils::error_msg(prog, "failed to create {} via template '{}': {}",
                                     opts.directory ? "directory" : "file",
                                     opts.use_tmpdir ? (base_dir / tmpl).string() : tmpl,
                                     err);
            }
            return coreutils::exit_code::kFailure;
        }
    }

    if (!opts.quiet) {
        coreutils::error_msg(prog, "too many attempts to create temporary {} from template '{}'",
                             opts.directory ? "directory" : "file", tmpl);
    }
    return coreutils::exit_code::kFailure;
}
