// realpath — print the resolved path.
//
// Key C++26 & design concepts:
//   - Component-based canonicalizer supporting physical (-P), logical (-L),
//     no-symlinks (-s/--strip), and GNU existence modes (-e, default, -m)
//   - Pure lexical normalization and relative path computation (--relative-to,
//     --relative-base) using std::filesystem::path component iteration
//   - std::expected for clean error handling under -q/--quiet
//
// Algorithm:
//   1. Parse options and resolve optional --relative-to / --relative-base dirs.
//   2. For each operand:
//      a. If -s (--no-symlinks): make absolute and lexically normalize '.'/'..'
//         (checking existence if -e is set).
//      b. If -L (--logical): lexically normalize '.'/'..' first, then resolve
//         symlinks physically.
//      c. Otherwise (-P, default): resolve symlinks as components are traversed.
//   3. Format output relative to --relative-to when allowed by --relative-base,
//      terminated by '\n' (or '\0' under -z).

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <cstdio>
#include <deque>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum OptId : int {
    kOptHelp = 1000,
    kOptVersion,
    kOptRelativeTo,
    kOptRelativeBase,
};

enum class ExistMode {
    AllButLast, // Default (GNU -E)
    Existing,   // -e
    Missing,    // -m
};

struct RealpathOptions {
    ExistMode exist_mode = ExistMode::AllButLast;
    bool logical = false;
    bool no_symlinks = false;
    bool quiet = false;
    bool zero = false;
    std::optional<std::string> relative_to;
    std::optional<std::string> relative_base;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... FILE...", prog);
    std::println("Print the resolved absolute file name;");
    std::println("all but the last component must exist");
    std::println("");
    std::println("  -e, --canonicalize-existing  all components of the path must exist");
    std::println("  -m, --canonicalize-missing   no path components need exist or be a directory");
    std::println("  -L, --logical                resolve '..' components before symlinks");
    std::println("  -P, --physical               resolve symlinks as encountered (default)");
    std::println("  -q, --quiet                  suppress most error messages");
    std::println("      --relative-to=DIR        print the resolved path relative to DIR");
    std::println("      --relative-base=DIR      print absolute paths unless paths below DIR");
    std::println("  -s, --strip, --no-symlinks   don't expand symlinks");
    std::println("  -z, --zero                   end each output line with NUL, not newline");
    std::println("      --help                   display this help and exit");
    std::println("      --version                output version information and exit");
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
lexical_absolute(const std::filesystem::path& input) {
    std::error_code ec;
    std::filesystem::path base;
    std::vector<std::filesystem::path> parts;

    if (input.is_absolute()) {
        base = input.root_path();
        parts = split_relative_components(input.relative_path());
    } else {
        auto cwd = std::filesystem::current_path(ec);
        if (ec) return std::unexpected(ec.message());
        base = cwd.root_path();
        auto cwd_parts = split_relative_components(cwd.relative_path());
        auto in_parts = split_relative_components(input);
        parts.reserve(cwd_parts.size() + in_parts.size());
        for (auto& p : cwd_parts) parts.push_back(std::move(p));
        for (auto& p : in_parts) parts.push_back(std::move(p));
    }

    std::vector<std::filesystem::path> stack;
    for (auto& comp : parts) {
        const std::string s = comp.string();
        if (s.empty() || s == ".") continue;
        if (s == "..") {
            if (!stack.empty()) stack.pop_back();
        } else {
            stack.push_back(std::move(comp));
        }
    }

    std::filesystem::path out = base;
    for (const auto& comp : stack) {
        out /= comp;
    }
    return out;
}

std::expected<std::filesystem::path, std::string>
canonicalize_physical(const std::filesystem::path& input, bool trailing_slash, ExistMode mode) {
    std::error_code ec;
    std::filesystem::path resolved;
    std::deque<std::filesystem::path> queue;

    if (input.is_absolute()) {
        resolved = input.root_path();
        for (auto& p : split_relative_components(input.relative_path())) {
            queue.push_back(std::move(p));
        }
    } else {
        auto cwd = std::filesystem::current_path(ec);
        if (ec) return std::unexpected(ec.message());
        resolved = cwd;
        for (auto& p : split_relative_components(input)) {
            queue.push_back(std::move(p));
        }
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
            if (mode == ExistMode::Missing) {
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
            if (ec) return std::unexpected(ec.message());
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
            if (mode == ExistMode::Missing) {
                resolved = candidate;
                continue;
            }
            if (mode == ExistMode::AllButLast && queue.empty()) {
                resolved = candidate;
                continue;
            }
            return std::unexpected("No such file or directory");
        }

        if (!queue.empty() && st.type() != std::filesystem::file_type::directory) {
            if (mode == ExistMode::Missing) {
                resolved = candidate;
                continue;
            }
            return std::unexpected("Not a directory");
        }

        resolved = candidate;
    }

    if (trailing_slash && mode != ExistMode::Missing) {
        ec.clear();
        const auto st = std::filesystem::status(resolved, ec);
        if (st.type() == std::filesystem::file_type::not_found) {
            if (mode == ExistMode::Existing) {
                return std::unexpected("No such file or directory");
            }
        } else if (st.type() != std::filesystem::file_type::directory) {
            return std::unexpected("Not a directory");
        }
    }

    return resolved;
}

std::expected<std::filesystem::path, std::string>
resolve_path(std::string_view raw, const RealpathOptions& opts) {
    if (raw.empty()) {
        return std::unexpected("No such file or directory");
    }

    const bool trailing_slash = has_trailing_slash(raw);
    std::filesystem::path input(raw);

    if (opts.no_symlinks) {
        auto lex = lexical_absolute(input);
        if (!lex) return lex;
        if (opts.exist_mode == ExistMode::Existing) {
            std::error_code ec;
            const auto st = std::filesystem::symlink_status(*lex, ec);
            if (ec || st.type() == std::filesystem::file_type::not_found) {
                return std::unexpected(ec ? ec.message() : "No such file or directory");
            }
            if (trailing_slash) {
                const auto dst = std::filesystem::status(*lex, ec);
                if (dst.type() != std::filesystem::file_type::directory) {
                    return std::unexpected("Not a directory");
                }
            }
        }
        return *lex;
    }

    if (opts.logical) {
        auto lex = lexical_absolute(input);
        if (!lex) return lex;
        return canonicalize_physical(*lex, trailing_slash, opts.exist_mode);
    }

    return canonicalize_physical(input, trailing_slash, opts.exist_mode);
}

bool is_subpath_of(const std::filesystem::path& path, const std::filesystem::path& base) {
    if (path.root_path() != base.root_path()) return false;
    const auto p_parts = split_relative_components(path.relative_path());
    const auto b_parts = split_relative_components(base.relative_path());
    if (p_parts.size() < b_parts.size()) return false;
    for (std::size_t i = 0; i < b_parts.size(); ++i) {
        if (p_parts[i] != b_parts[i]) return false;
    }
    return true;
}

std::filesystem::path compute_relative(const std::filesystem::path& target,
                                       const std::filesystem::path& base) {
    if (target.root_path() != base.root_path()) {
        return target;
    }
    const auto t_parts = split_relative_components(target.relative_path());
    const auto b_parts = split_relative_components(base.relative_path());

    std::size_t common = 0;
    while (common < t_parts.size() && common < b_parts.size() && t_parts[common] == b_parts[common]) {
        ++common;
    }

    std::filesystem::path rel;
    for (std::size_t i = common; i < b_parts.size(); ++i) {
        rel /= "..";
    }
    for (std::size_t i = common; i < t_parts.size(); ++i) {
        rel /= t_parts[i];
    }
    if (rel.empty()) {
        rel = ".";
    }
    return rel;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio();
    const std::string prog = coreutils::args::program_name(argc, argv, "realpath");

    using coreutils::args::ArgRequirement;
    using coreutils::args::OptionSpec;
    static constexpr OptionSpec kSpecs[] = {
        {'e', "canonicalize-existing", ArgRequirement::None,     'e'},
        {'E', "",                      ArgRequirement::None,     'E'},
        {'m', "canonicalize-missing",  ArgRequirement::None,     'm'},
        {'L', "logical",               ArgRequirement::None,     'L'},
        {'P', "physical",              ArgRequirement::None,     'P'},
        {'q', "quiet",                 ArgRequirement::None,     'q'},
        {'\0', "relative-to",          ArgRequirement::Required, kOptRelativeTo},
        {'\0', "relative-base",        ArgRequirement::Required, kOptRelativeBase},
        {'s', "strip",                 ArgRequirement::None,     's'},
        {'\0', "no-symlinks",          ArgRequirement::None,     's'},
        {'z', "zero",                  ArgRequirement::None,     'z'},
        {'\0', "help",                 ArgRequirement::None,     kOptHelp},
        {'\0', "version",              ArgRequirement::None,     kOptVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, kSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    RealpathOptions opts{};
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kOptHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kOptVersion:
                coreutils::print_version("realpath");
                return coreutils::exit_code::kSuccess;
            case 'e': opts.exist_mode = ExistMode::Existing; break;
            case 'E': opts.exist_mode = ExistMode::AllButLast; break;
            case 'm': opts.exist_mode = ExistMode::Missing; break;
            case 'L':
                opts.logical = true;
                opts.no_symlinks = false;
                break;
            case 'P':
                opts.logical = false;
                opts.no_symlinks = false;
                break;
            case 'q': opts.quiet = true; break;
            case kOptRelativeTo: opts.relative_to = *opt.value; break;
            case kOptRelativeBase: opts.relative_base = *opt.value; break;
            case 's': opts.no_symlinks = true; break;
            case 'z': opts.zero = true; break;
            default: break;
        }
    }

    if (parsed->operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    std::optional<std::filesystem::path> rel_to_resolved;
    std::optional<std::filesystem::path> rel_base_resolved;

    if (opts.relative_to) {
        auto r = resolve_path(*opts.relative_to, opts);
        if (!r) {
            coreutils::error_msg(prog, "{}: {}", *opts.relative_to, r.error());
            return coreutils::exit_code::kFailure;
        }
        rel_to_resolved = *r;
    }
    if (opts.relative_base) {
        auto r = resolve_path(*opts.relative_base, opts);
        if (!r) {
            coreutils::error_msg(prog, "{}: {}", *opts.relative_base, r.error());
            return coreutils::exit_code::kFailure;
        }
        rel_base_resolved = *r;
    }

    // GNU rule: if both --relative-base and --relative-to are given, and
    // --relative-to is not below --relative-base, always print absolute paths.
    bool disable_relative = false;
    if (rel_base_resolved && rel_to_resolved && !is_subpath_of(*rel_to_resolved, *rel_base_resolved)) {
        disable_relative = true;
    }

    int exit_status = coreutils::exit_code::kSuccess;
    const char delim = opts.zero ? '\0' : '\n';

    for (const auto& arg : parsed->operands) {
        auto res = resolve_path(arg, opts);
        if (!res) {
            if (!opts.quiet) {
                coreutils::error_msg(prog, "{}: {}", arg, res.error());
            }
            exit_status = coreutils::exit_code::kFailure;
            continue;
        }

        std::filesystem::path output = *res;
        if (!disable_relative) {
            if (rel_base_resolved) {
                if (is_subpath_of(output, *rel_base_resolved)) {
                    const auto& anchor = rel_to_resolved ? *rel_to_resolved : *rel_base_resolved;
                    output = compute_relative(output, anchor);
                }
            } else if (rel_to_resolved) {
                output = compute_relative(output, *rel_to_resolved);
            }
        }

        const std::string out_str = output.string();
        std::fwrite(out_str.data(), 1, out_str.size(), stdout);
        std::fputc(delim, stdout);
    }

    return exit_status;
}
