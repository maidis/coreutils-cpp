// readlink — print resolved symbolic links or canonical file names.
//
// Key C++26 & design concepts:
//   - Component-by-component canonicalizer implementing GNU's three modes:
//     * -e (--canonicalize-existing): all components must exist
//     * -f (--canonicalize): all but the last component must exist
//     * -m (--canonicalize-missing): no component needs to exist
//   - Symlink loop detection (ELOOP after max expansion depth)
//   - std::expected for clean error reporting under -v vs -q/-s
//
// Algorithm:
//   - Without -f/-e/-m: call std::filesystem::read_symlink directly and fail
//     silently (unless -v) if the path is not a symbolic link.
//   - With -f/-e/-m: resolve each path component left-to-right starting from
//     root (or current working directory for relative paths), expanding symlinks
//     into a work queue and enforcing the mode's existence requirements.

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <deque>
#include <expected>
#include <filesystem>
#include <format>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum OptId : int {
    kOptHelp = 1000,
    kOptVersion,
};

enum class CanonMode {
    None,
    AllButLast, // -f
    Existing,   // -e
    Missing,    // -m
};

struct ReadlinkOptions {
    CanonMode mode = CanonMode::None;
    bool no_newline = false;
    bool verbose = false;
    bool zero = false;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... FILE...", prog);
    std::println("Print value of a symbolic link or canonical file name");
    std::println("");
    std::println("  -f, --canonicalize            canonicalize by following every symlink in");
    std::println("                                every component of the given name recursively;");
    std::println("                                all but the last component must exist");
    std::println("  -e, --canonicalize-existing   canonicalize by following every symlink in");
    std::println("                                every component of the given name recursively;");
    std::println("                                all components must exist");
    std::println("  -m, --canonicalize-missing    canonicalize by following every symlink in");
    std::println("                                every component of the given name recursively,");
    std::println("                                without requirements on components existence");
    std::println("  -n, --no-newline              do not output the trailing delimiter");
    std::println("  -q, --quiet");
    std::println("  -s, --silent                  suppress most error messages (on by default)");
    std::println("  -v, --verbose                 report error messages");
    std::println("  -z, --zero                    end each output line with NUL, not newline");
    std::println("      --help                    display this help and exit");
    std::println("      --version                 output version information and exit");
}

bool has_trailing_slash(std::string_view s) noexcept {
    if (s.empty()) return false;
#if defined(_WIN32)
    return s.back() == '/' || s.back() == '\\';
#else
    return s.back() == '/';
#endif
}

std::vector<std::filesystem::path> split_relative_components(const std::filesystem::path& rel) {
    std::vector<std::filesystem::path> parts;
    for (const auto& comp : rel) {
        const std::string s = comp.string();
        if (s.empty() || s == ".") continue;
        parts.push_back(comp);
    }
    return parts;
}

std::expected<std::filesystem::path, std::string>
canonicalize_path(std::string_view raw, CanonMode mode) {
    if (raw.empty()) {
        return std::unexpected("No such file or directory");
    }

    const bool trailing_slash = has_trailing_slash(raw);
    std::filesystem::path input(raw);
    std::error_code ec;

    std::filesystem::path resolved;
    std::deque<std::filesystem::path> queue;

    if (input.is_absolute()) {
        resolved = input.root_path();
        auto parts = split_relative_components(input.relative_path());
        for (auto& p : parts) queue.push_back(std::move(p));
    } else {
        auto cwd = std::filesystem::current_path(ec);
        if (ec) {
            return std::unexpected(ec.message());
        }
        resolved = cwd;
        auto parts = split_relative_components(input);
        for (auto& p : parts) queue.push_back(std::move(p));
    }

    constexpr int kMaxSymlinkExpansions = 40;
    int symlink_count = 0;

    while (!queue.empty()) {
        std::filesystem::path comp = std::move(queue.front());
        queue.pop_front();

        const std::string comp_str = comp.string();
        if (comp_str.empty() || comp_str == ".") continue;

        if (comp_str == "..") {
            if (resolved != resolved.root_path()) {
                resolved = resolved.parent_path();
            }
            continue;
        }

        const std::filesystem::path candidate = resolved / comp;
        ec.clear();
        const auto st = std::filesystem::symlink_status(candidate, ec);

        if (ec && st.type() == std::filesystem::file_type::none) {
            // Permission or ENOTDIR error on an intermediate component
            if (mode == CanonMode::Missing) {
                resolved = candidate;
                continue;
            }
            return std::unexpected(ec.message());
        }

        if (st.type() == std::filesystem::file_type::symlink) {
            if (++symlink_count > kMaxSymlinkExpansions) {
                return std::unexpected("Too many levels of symbolic links");
            }
            ec.clear();
            const auto target = std::filesystem::read_symlink(candidate, ec);
            if (ec) {
                return std::unexpected(ec.message());
            }
            if (target.is_absolute()) {
                resolved = target.root_path();
                auto parts = split_relative_components(target.relative_path());
                for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
                    queue.push_front(std::move(*it));
                }
            } else {
                auto parts = split_relative_components(target);
                for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
                    queue.push_front(std::move(*it));
                }
            }
            continue;
        }

        if (st.type() == std::filesystem::file_type::not_found) {
            if (mode == CanonMode::Missing) {
                resolved = candidate;
                continue;
            }
            if (mode == CanonMode::AllButLast && queue.empty()) {
                // Final component may be missing in -f mode.
                resolved = candidate;
                continue;
            }
            return std::unexpected("No such file or directory");
        }

        // Exists (file, directory, fifo, etc.)
        if (!queue.empty() && st.type() != std::filesystem::file_type::directory) {
            if (mode == CanonMode::Missing) {
                resolved = candidate;
                continue;
            }
            return std::unexpected("Not a directory");
        }

        resolved = candidate;
    }

    if (trailing_slash && mode != CanonMode::Missing) {
        ec.clear();
        const auto st = std::filesystem::status(resolved, ec);
        if (st.type() == std::filesystem::file_type::not_found) {
            if (mode == CanonMode::Existing) {
                return std::unexpected("No such file or directory");
            }
        } else if (st.type() != std::filesystem::file_type::directory) {
            return std::unexpected("Not a directory");
        }
    }

    return resolved;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "readlink");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;
    static constexpr OptionSpec kSpecs[] = {
        {'f', "canonicalize",          ArgRequirement::None, 'f'},
        {'e', "canonicalize-existing", ArgRequirement::None, 'e'},
        {'m', "canonicalize-missing",  ArgRequirement::None, 'm'},
        {'n', "no-newline",            ArgRequirement::None, 'n'},
        {'q', "quiet",                 ArgRequirement::None, 'q'},
        {'s', "silent",                ArgRequirement::None, 's'},
        {'v', "verbose",               ArgRequirement::None, 'v'},
        {'z', "zero",                  ArgRequirement::None, 'z'},
        {'\0', "help",                 ArgRequirement::None, kOptHelp},
        {'\0', "version",              ArgRequirement::None, kOptVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, kSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    ReadlinkOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kOptHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kOptVersion:
                coreutils::print_version("readlink");
                return coreutils::exit_code::kSuccess;
            case 'f': opts.mode = CanonMode::AllButLast; break;
            case 'e': opts.mode = CanonMode::Existing; break;
            case 'm': opts.mode = CanonMode::Missing; break;
            case 'n': opts.no_newline = true; break;
            case 'q':
            case 's': opts.verbose = false; break;
            case 'v': opts.verbose = true; break;
            case 'z': opts.zero = true; break;
            default: break;
        }
    }

    if (parsed->operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (opts.no_newline && parsed->operands.size() > 1) {
        if (opts.verbose) {
            coreutils::error_msg(prog, "ignoring --no-newline with multiple arguments");
        }
        opts.no_newline = false;
    }

    int exit_status = coreutils::exit_code::kSuccess;
    const char delim = opts.zero ? '\0' : '\n';

    for (const auto& arg : parsed->operands) {
        std::expected<std::string, std::string> out;

        if (opts.mode == CanonMode::None) {
            std::error_code ec;
            auto target = std::filesystem::read_symlink(std::filesystem::path(arg), ec);
            if (ec) {
                out = std::unexpected(ec.message());
            } else {
                out = target.string();
            }
        } else {
            auto canon = canonicalize_path(arg, opts.mode);
            if (!canon) {
                out = std::unexpected(canon.error());
            } else {
                out = canon->string();
            }
        }

        if (!out) {
            if (opts.verbose) {
                coreutils::error_msg(prog, "{}: {}", arg, out.error());
            }
            exit_status = coreutils::exit_code::kFailure;
            continue;
        }

        std::fwrite(out->data(), 1, out->size(), stdout);
        if (!opts.no_newline) {
            std::fputc(delim, stdout);
        }
    }

    return exit_status;
}
