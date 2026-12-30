#pragma once

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <expected>
#include <format>
#include <functional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace coreutils::digest_cli {

/// Shared GNU-compatible checksum CLI engine for sha1sum, sha224sum, sha256sum,
/// sha384sum, sha512sum, and b2sum (full -b/-t/-c/--tag/-z/--ignore-missing/--quiet/--status/--strict/-w/-l).
struct AlgorithmSpec {
    std::string_view util_name;    ///< e.g. "sha256sum"
    std::string_view algo_tag;     ///< e.g. "SHA256", "BLAKE2b"
    std::size_t default_bits;      ///< e.g. 256, 512
    bool variable_length = false;  ///< true for b2sum (-l/--length)
    std::function<std::expected<std::string, std::string>(std::FILE*, std::size_t bits)> hash_stream;
};

inline int run_digest_utility(int argc, char* argv[], const AlgorithmSpec& spec) {
    io::init_stdio(true, false);
    const std::string prog = args::program_name(argc, argv, spec.util_name);

    enum OptId : int {
        kHelp = 1000,
        kVersion,
        kTag,
        kIgnoreMissing,
        kQuiet,
        kStatus,
        kStrict,
    };

    std::vector<args::OptionSpec> options = {
        {'b', "binary",         args::ArgRequirement::None,     'b'},
        {'c', "check",          args::ArgRequirement::None,     'c'},
        {'\0', "tag",           args::ArgRequirement::None,     kTag},
        {'t', "text",           args::ArgRequirement::None,     't'},
        {'z', "zero",           args::ArgRequirement::None,     'z'},
        {'\0', "ignore-missing", args::ArgRequirement::None,    kIgnoreMissing},
        {'\0', "quiet",         args::ArgRequirement::None,     kQuiet},
        {'\0', "status",        args::ArgRequirement::None,     kStatus},
        {'\0', "strict",        args::ArgRequirement::None,     kStrict},
        {'w', "warn",           args::ArgRequirement::None,     'w'},
        {'\0', "help",          args::ArgRequirement::None,     kHelp},
        {'\0', "version",       args::ArgRequirement::None,     kVersion},
    };
    if (spec.variable_length) {
        options.push_back({'l', "length", args::ArgRequirement::Required, 'l'});
    }

    auto parsed = args::parse(argc, argv, options);
    if (!parsed) {
        error_msg(prog, "{}", parsed.error());
        print_try_help(prog);
        return exit_code::kFailure;
    }

    if (parsed->has_id(kHelp)) {
        std::println("Usage: {} [OPTION]... [FILE]...", prog);
        std::println("Print or check {} ({}-bit) checksums.", spec.algo_tag, spec.default_bits);
        std::println("\nWith no FILE, or when FILE is -, read standard input.\n");
        std::println("  -b, --binary          read in binary mode");
        std::println("  -c, --check           read checksums from the FILEs and check them");
        if (spec.variable_length) {
            std::println("  -l, --length=BITS     digest length in bits; must not exceed 512 and");
            std::println("                          must be a multiple of 8");
        }
        std::println("      --tag             create a BSD-style checksum");
        std::println("  -t, --text            read in text mode (default)");
        std::println("  -z, --zero            end each output line with NUL, not newline");
        std::println("      --ignore-missing  don't fail or report status for missing files");
        std::println("      --quiet           don't print OK for each successfully verified file");
        std::println("      --status          don't output anything, status code shows success");
        std::println("      --strict          exit non-zero for improperly formatted checksum lines");
        std::println("  -w, --warn            warn about improperly formatted checksum lines");
        std::println("      --help            display this help and exit");
        std::println("      --version         output version information and exit");
        return exit_code::kSuccess;
    }
    if (parsed->has_id(kVersion)) {
        print_version(spec.util_name);
        return exit_code::kSuccess;
    }

    bool binary = false;
    bool check_mode = false;
    bool bsd_tag = false;
    bool zero_term = false;
    bool ignore_missing = false;
    bool quiet = false;
    bool status_only = false;
    bool strict = false;
    bool warn = false;
    std::size_t bits = spec.default_bits;

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'b': binary = true; break;
            case 't': binary = false; break;
            case 'c': check_mode = true; break;
            case kTag: bsd_tag = true; break;
            case 'z': zero_term = true; break;
            case kIgnoreMissing: ignore_missing = true; break;
            case kQuiet: quiet = true; break;
            case kStatus: status_only = true; break;
            case kStrict: strict = true; break;
            case 'w': warn = true; break;
            case 'l': {
                auto v = parse::parse_uint64(*opt.value);
                if (!v || *v > spec.default_bits || (*v % 8) != 0) {
                    error_msg(prog, "invalid length: '{}'", *opt.value);
                    return exit_code::kFailure;
                }
                bits = (*v == 0) ? spec.default_bits : static_cast<std::size_t>(*v);
                break;
            }
            default: break;
        }
    }

    std::vector<std::string> files = parsed->operands;
    if (files.empty()) files.emplace_back("-");

    auto escape_name = [](std::string_view name, bool& escaped) -> std::string {
        escaped = false;
        std::string out;
        for (char c : name) {
            if (c == '\\') { out += "\\\\"; escaped = true; }
            else if (c == '\n') { out += "\\n"; escaped = true; }
            else if (c == '\r') { out += "\\r"; escaped = true; }
            else out.push_back(c);
        }
        return out;
    };

    if (!check_mode) {
        int rc = exit_code::kSuccess;
        const char eol = zero_term ? '\0' : '\n';
        for (const auto& f : files) {
            auto fp = io::open_input(f, true);
            if (!fp) {
                error_msg(prog, "{}", fp.error());
                rc = exit_code::kFailure;
                continue;
            }
            auto hex = spec.hash_stream(fp->get(), bits);
            if (!hex) {
                error_msg(prog, "{}: {}", f, hex.error());
                rc = exit_code::kFailure;
                continue;
            }
            bool escaped = false;
            const std::string disp = zero_term ? f : escape_name(f, escaped);
            std::string line;
            if (bsd_tag) {
                std::string tag(spec.algo_tag);
                if (spec.variable_length && bits != spec.default_bits) {
                    tag += std::format("-{}", bits);
                }
                line = std::format("{}{} ({}) = {}{}", escaped ? "\\" : "", tag, disp, *hex, eol);
            } else {
                line = std::format("{}{} {}{}{}", escaped ? "\\" : "", *hex, binary ? '*' : ' ', disp, eol);
            }
            if (auto w = io::write_all(stdout, line); !w) {
                error_msg(prog, "write error: {}", w.error());
                return exit_code::kFailure;
            }
        }
        std::fflush(stdout);
        return rc;
    }

    // --check mode
    int rc = exit_code::kSuccess;
    for (const auto& list_file : files) {
        auto fp = io::open_input(list_file, false);
        if (!fp) {
            error_msg(prog, "{}", fp.error());
            rc = exit_code::kFailure;
            continue;
        }
        std::string line;
        std::size_t line_no = 0;
        std::size_t n_valid = 0, n_malformed = 0, n_mismatch = 0, n_open_err = 0, n_verified = 0;

        while (true) {
            auto rd = io::read_record(fp->get(), line, '\n');
            if (!rd) { error_msg(prog, "{}: {}", list_file, rd.error()); rc = exit_code::kFailure; break; }
            if (!*rd) break;
            ++line_no;
            while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
            if (line.empty() || line[0] == '#') continue;

            std::string_view sv(line);
            std::string expected_hex;
            std::string target_file;
            std::size_t expected_bits = bits;

            bool ok_parse = false;
            // BSD tag format: ALGO[-BITS] (FILE) = HEX
            if (sv.starts_with(spec.algo_tag)) {
                std::size_t lp = sv.find(" (");
                std::size_t rp = sv.rfind(") = ");
                if (lp != std::string_view::npos && rp != std::string_view::npos && rp > lp + 2) {
                    target_file = std::string(sv.substr(lp + 2, rp - (lp + 2)));
                    expected_hex = std::string(sv.substr(rp + 4));
                    ok_parse = !expected_hex.empty() && (expected_hex.size() % 2 == 0) &&
                               std::ranges::all_of(expected_hex, [](unsigned char c) { return std::isxdigit(c); });
                    if (ok_parse) expected_bits = expected_hex.size() * 4;
                }
            } else {
                // Standard format: HEX [ *]FILE
                if (sv.starts_with('\\')) sv.remove_prefix(1);
                const std::size_t sp = sv.find(' ');
                if (sp != std::string_view::npos && sp + 2 <= sv.size() &&
                    (sv[sp + 1] == ' ' || sv[sp + 1] == '*')) {
                    expected_hex = std::string(sv.substr(0, sp));
                    target_file = std::string(sv.substr(sp + 2));
                    const std::size_t want_hex = bits / 4;
                    ok_parse = ((spec.variable_length && expected_hex.size() >= 2 && expected_hex.size() <= 128 &&
                                 expected_hex.size() % 2 == 0) ||
                                expected_hex.size() == want_hex) &&
                               std::ranges::all_of(expected_hex, [](unsigned char c) { return std::isxdigit(c); });
                    if (ok_parse) expected_bits = expected_hex.size() * 4;
                }
            }

            if (!ok_parse) {
                ++n_malformed;
                if (warn) error_msg(prog, "{}: {}: improperly formatted checksum line", list_file, line_no);
                continue;
            }
            ++n_valid;
            std::ranges::transform(expected_hex, expected_hex.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

            auto tfp = io::open_input(target_file, true);
            if (!tfp) {
                if (ignore_missing) continue;
                ++n_open_err;
                if (!status_only) {
                    error_msg(prog, "{}", tfp.error());
                    std::println("{}: FAILED open or read", target_file);
                }
                continue;
            }
            auto actual_hex = spec.hash_stream(tfp->get(), expected_bits);
            if (!actual_hex) {
                ++n_open_err;
                if (!status_only) std::println("{}: FAILED open or read", target_file);
                continue;
            }
            ++n_verified;
            if (*actual_hex == expected_hex) {
                if (!quiet && !status_only) std::println("{}: OK", target_file);
            } else {
                ++n_mismatch;
                if (!status_only) std::println("{}: FAILED", target_file);
            }
        }

        if (n_valid == 0) {
            if (!status_only) error_msg(prog, "{}: no properly formatted checksum lines found", list_file);
            rc = exit_code::kFailure;
        } else {
            if (n_malformed > 0 && !status_only) {
                error_msg(prog, "WARNING: {} line(s) are improperly formatted", n_malformed);
            }
            if (n_open_err > 0 && !status_only) {
                error_msg(prog, "WARNING: {} listed file(s) could not be read", n_open_err);
            }
            if (n_mismatch > 0 && !status_only) {
                error_msg(prog, "WARNING: {} computed checksum(s) did NOT match", n_mismatch);
            }
            if (n_mismatch > 0 || n_open_err > 0 || (strict && n_malformed > 0) ||
                (ignore_missing && n_verified == 0)) {
                rc = exit_code::kFailure;
            }
        }
    }
    return rc;
}

} // namespace coreutils::digest_cli
