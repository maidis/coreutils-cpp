// md5sum — compute and check MD5 message digest.
//
// Key C++26 & design highlights:
// - Uses `coreutils::hash::Md5` (RFC 1321) fed in 64 KiB streaming chunks.
// - Supports full GNU flag set: `-b/--binary`, `-t/--text`, `-c/--check`,
//   `--tag`, `-z/--zero`, `--ignore-missing`, `--quiet`, `--status`,
//   `--strict`, and `-w/--warn`.
// - Implements GNU filename escaping/unescaping (for `\`, `\n`, `\r`) and
//   verifies both GNU (`<hex>  <file>` / `<hex> *<file>`) and BSD `--tag`
//   (`MD5 (<file>) = <hex>`) checksum list formats.

#include "coreutils/args.hpp"
#include "coreutils/hash.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <format>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kUtilName = "md5sum";

enum OptId : int {
    kHelp = 1000,
    kVersion,
    kTag,
    kIgnoreMissing,
    kQuiet,
    kStatus,
    kStrict,
};

struct Md5Options {
    bool binary = false;
    bool check = false;
    bool tag = false;
    bool zero = false;
    bool ignore_missing = false;
    bool quiet = false;
    bool status_only = false;
    bool strict = false;
    bool warn = false;
};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Print or check MD5 (128-bit) checksums.");
    std::println("");
    std::println("With no FILE, or when FILE is -, read standard input.");
    std::println("");
    std::println("  -b, --binary          read in binary mode");
    std::println("  -c, --check           read checksums from the FILEs and check them");
    std::println("      --tag             create a BSD-style checksum");
    std::println("  -t, --text            read in text mode (default)");
    std::println("  -z, --zero            end each output line with NUL, not newline,");
    std::println("                          and disable file name escaping");
    std::println("");
    std::println("The following five options are useful only when verifying checksums:");
    std::println("      --ignore-missing  don't fail or report status for missing files");
    std::println("      --quiet           don't print OK for each successfully verified file");
    std::println("      --status          don't output anything, status code shows success");
    std::println("      --strict          exit non-zero for improperly formatted checksum lines");
    std::println("  -w, --warn            warn about improperly formatted checksum lines");
    std::println("");
    std::println("      --help            display this help and exit");
    std::println("      --version         output version information and exit");
}

bool needs_escape(std::string_view s) noexcept {
    return s.find_first_of("\\\n\r") != std::string_view::npos;
}

std::string escape_filename(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '\\') out.append("\\\\");
        else if (c == '\n') out.append("\\n");
        else if (c == '\r') out.append("\\r");
        else out.push_back(c);
    }
    return out;
}

std::optional<std::string> unescape_filename(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\') {
            out.push_back(s[i]);
            continue;
        }
        if (i + 1 >= s.size()) return std::nullopt;
        const char next = s[++i];
        if (next == '\\') out.push_back('\\');
        else if (next == 'n') out.push_back('\n');
        else if (next == 'r') out.push_back('\r');
        else return std::nullopt;
    }
    return out;
}

struct HashError {
    std::string message;
    bool not_found = false;
};

std::expected<std::string, HashError> compute_file_md5(std::string_view path, bool binary_mode) {
    if (path != "-" && coreutils::io::is_directory_path(path)) {
        return std::unexpected(HashError{.message = "Is a directory", .not_found = false});
    }

    if (path != "-") {
        std::string p(path);
        std::FILE* raw_fp = std::fopen(p.c_str(), binary_mode ? "rb" : "r");
        if (!raw_fp) {
            const int err = errno;
            return std::unexpected(HashError{
                .message = coreutils::io::errno_message(err),
                .not_found = (err == ENOENT),
            });
        }
        coreutils::io::UniqueFile fp(raw_fp, coreutils::io::FileCloser{true});
        coreutils::hash::Md5 md5;
        std::array<std::uint8_t, coreutils::io::kBufferSize> buf{};
        while (true) {
            const std::size_t n = std::fread(buf.data(), 1, buf.size(), fp.get());
            if (n > 0) md5.update(std::span<const std::uint8_t>(buf.data(), n));
            if (n < buf.size()) {
                if (std::ferror(fp.get())) {
                    return std::unexpected(HashError{.message = coreutils::io::errno_message(errno), .not_found = false});
                }
                break;
            }
        }
        return md5.finalize_hex();
    }

    if (binary_mode) {
        coreutils::io::set_binary_mode(stdin);
    }
    coreutils::hash::Md5 md5;
    std::array<std::uint8_t, coreutils::io::kBufferSize> buf{};
    while (true) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), stdin);
        if (n > 0) md5.update(std::span<const std::uint8_t>(buf.data(), n));
        if (n < buf.size()) {
            if (std::ferror(stdin)) {
                return std::unexpected(HashError{.message = coreutils::io::errno_message(errno), .not_found = false});
            }
            break;
        }
    }
    return md5.finalize_hex();
}

bool is_hex32(std::string_view s) noexcept {
    if (s.size() != 32) return false;
    return std::ranges::all_of(s, [](char c) {
        return std::isxdigit(static_cast<unsigned char>(c)) != 0;
    });
}

std::string to_lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

struct CheckEntry {
    std::string expected_hex;
    std::string filename;
    bool binary = false;
};

std::optional<CheckEntry> parse_check_line(std::string_view line) {
    // Strip trailing \n and optional \r
    if (!line.empty() && line.back() == '\n') line.remove_suffix(1);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);

    // Strip leading whitespace
    std::size_t pos = 0;
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
    line.remove_prefix(pos);

    bool escaped = false;
    if (!line.empty() && line[0] == '\\') {
        escaped = true;
        line.remove_prefix(1);
    }

    // Format 1: BSD tag format: MD5 (filename) = <32-hex>
    if (line.starts_with("MD5 (")) {
        const std::string_view rest = line.substr(5);
        const std::size_t sep = rest.rfind(") = ");
        if (sep == std::string_view::npos) return std::nullopt;
        const std::string_view raw_name = rest.substr(0, sep);
        const std::string_view hex = rest.substr(sep + 4);
        if (!is_hex32(hex)) return std::nullopt;

        std::string name;
        if (escaped) {
            auto unesc = unescape_filename(raw_name);
            if (!unesc) return std::nullopt;
            name = std::move(*unesc);
        } else {
            name = std::string(raw_name);
        }
        return CheckEntry{.expected_hex = to_lower_ascii(hex), .filename = std::move(name), .binary = true};
    }

    // Format 2: GNU standard format: <32-hex> [ *]<filename>
    if (line.size() < 34) return std::nullopt;
    const std::string_view hex = line.substr(0, 32);
    if (!is_hex32(hex)) return std::nullopt;
    if (line[32] != ' ') return std::nullopt;
    if (line[33] != ' ' && line[33] != '*') return std::nullopt;

    const bool binary = (line[33] == '*');
    const std::string_view raw_name = line.substr(34);
    std::string name;
    if (escaped) {
        auto unesc = unescape_filename(raw_name);
        if (!unesc) return std::nullopt;
        name = std::move(*unesc);
    } else {
        name = std::string(raw_name);
    }
    return CheckEntry{.expected_hex = to_lower_ascii(hex), .filename = std::move(name), .binary = binary};
}

bool check_checksum_file(std::string_view check_path, const Md5Options& opts, std::string_view prog) {
    const std::string_view display_check = (check_path == "-") ? std::string_view("standard input") : check_path;
    if (check_path != "-" && coreutils::io::is_directory_path(check_path)) {
        coreutils::error_msg(prog, "{}: Is a directory", check_path);
        return false;
    }

    auto fp = coreutils::io::open_input(check_path, true);
    if (!fp) {
        coreutils::error_msg(prog, "{}", fp.error());
        return false;
    }

    std::uint64_t line_no = 0;
    std::uint64_t valid_lines = 0;
    std::uint64_t bad_format = 0;
    std::uint64_t read_failed = 0;
    std::uint64_t mismatched = 0;
    std::uint64_t matched = 0;

    std::string line;
    while (true) {
        auto rec = coreutils::io::read_record(fp->get(), line, '\n');
        if (!rec) {
            coreutils::error_msg(prog, "{}: {}", display_check, rec.error());
            return false;
        }
        if (!*rec) break;
        ++line_no;

        std::string_view sv(line);
        std::size_t lead = 0;
        while (lead < sv.size() && (sv[lead] == ' ' || sv[lead] == '\t')) ++lead;
        if (lead == sv.size() || sv[lead] == '\n' || sv[lead] == '\r' || sv[lead] == '#') {
            continue;
        }

        auto entry = parse_check_line(sv);
        if (!entry) {
            ++bad_format;
            if (opts.warn) {
                coreutils::error_msg(prog, "{}: {}: improperly formatted MD5 checksum line", display_check, line_no);
            }
            continue;
        }

        ++valid_lines;
        const bool escaped = !opts.zero && needs_escape(entry->filename);
        const std::string display_target = escaped ? ("\\" + escape_filename(entry->filename)) : entry->filename;

        auto digest = compute_file_md5(entry->filename, entry->binary);
        if (!digest) {
            if (opts.ignore_missing && digest.error().not_found) {
                continue;
            }
            ++read_failed;
            if (!opts.status_only) {
                coreutils::error_msg(prog, "{}: {}", entry->filename, digest.error().message);
                std::println("{}: FAILED open or read", display_target);
            }
            continue;
        }

        if (*digest == entry->expected_hex) {
            ++matched;
            if (!opts.quiet && !opts.status_only) {
                std::println("{}: OK", display_target);
            }
        } else {
            ++mismatched;
            if (!opts.status_only) {
                std::println("{}: FAILED", display_target);
            }
        }
    }

    if (valid_lines == 0) {
        if (!opts.status_only) {
            coreutils::error_msg(prog, "{}: no properly formatted MD5 checksum lines found", display_check);
        }
        return false;
    }

    if (!opts.status_only) {
        if (bad_format > 0) {
            coreutils::error_msg(prog, "WARNING: {} {} improperly formatted",
                                 bad_format, bad_format == 1 ? "line is" : "lines are");
        }
        if (read_failed > 0) {
            coreutils::error_msg(prog, "WARNING: {} listed {} could not be read",
                                 read_failed, read_failed == 1 ? "file" : "files");
        }
        if (mismatched > 0) {
            coreutils::error_msg(prog, "WARNING: {} computed {} did NOT match",
                                 mismatched, mismatched == 1 ? "checksum" : "checksums");
        }
        if (opts.ignore_missing && matched == 0 && mismatched == 0) {
            coreutils::error_msg(prog, "{}: no file was verified", display_check);
        }
    }

    if (opts.ignore_missing && matched == 0 && mismatched == 0) {
        return false;
    }
    if (mismatched > 0 || read_failed > 0) {
        return false;
    }
    if (opts.strict && bad_format > 0) {
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, kUtilName);

    constexpr std::array specs = {
        coreutils::args::OptionSpec{'b', "binary", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'c', "check", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'\0', "tag", coreutils::args::ArgRequirement::None, kTag},
        coreutils::args::OptionSpec{'t', "text", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'z', "zero", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'\0', "ignore-missing", coreutils::args::ArgRequirement::None, kIgnoreMissing},
        coreutils::args::OptionSpec{'\0', "quiet", coreutils::args::ArgRequirement::None, kQuiet},
        coreutils::args::OptionSpec{'\0', "status", coreutils::args::ArgRequirement::None, kStatus},
        coreutils::args::OptionSpec{'\0', "strict", coreutils::args::ArgRequirement::None, kStrict},
        coreutils::args::OptionSpec{'w', "warn", coreutils::args::ArgRequirement::None},
        coreutils::args::OptionSpec{'\0', "help", coreutils::args::ArgRequirement::None, kHelp},
        coreutils::args::OptionSpec{'\0', "version", coreutils::args::ArgRequirement::None, kVersion},
    };

    auto parsed = coreutils::args::parse(argc, argv, specs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    Md5Options opts{};
    bool explicit_text = false;
    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case kHelp:
                print_help(prog);
                return coreutils::exit_code::kSuccess;
            case kVersion:
                coreutils::print_version(kUtilName);
                return coreutils::exit_code::kSuccess;
            case 'b': opts.binary = true; break;
            case 't': opts.binary = false; explicit_text = true; break;
            case 'c': opts.check = true; break;
            case kTag: opts.tag = true; break;
            case 'z': opts.zero = true; break;
            case kIgnoreMissing: opts.ignore_missing = true; break;
            case kQuiet: opts.quiet = true; break;
            case kStatus: opts.status_only = true; break;
            case kStrict: opts.strict = true; break;
            case 'w': opts.warn = true; break;
            default: break;
        }
    }

    if (opts.check) {
        if (opts.tag) {
            coreutils::error_msg(prog, "the --tag option is meaningless when verifying checksums");
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
    } else {
        if (opts.tag && explicit_text) {
            coreutils::error_msg(prog, "--tag does not support --text mode");
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
        if (opts.ignore_missing || opts.quiet || opts.status_only || opts.strict || opts.warn) {
            coreutils::error_msg(prog, "the --ignore-missing, --quiet, --status, --strict, and --warn options are meaningful only when verifying checksums");
            coreutils::print_try_help(prog);
            return coreutils::exit_code::kFailure;
        }
    }

    std::vector<std::string> files = std::move(parsed->operands);
    if (files.empty()) {
        files.emplace_back("-");
    }

    int status = coreutils::exit_code::kSuccess;
    if (opts.check) {
        for (const auto& file : files) {
            if (!check_checksum_file(file, opts, prog)) {
                status = coreutils::exit_code::kFailure;
            }
        }
    } else {
        const char line_end = opts.zero ? '\0' : '\n';
        for (const auto& file : files) {
            auto hex = compute_file_md5(file, opts.binary || opts.tag);
            if (!hex) {
                coreutils::error_msg(prog, "{}: {}", file, hex.error().message);
                status = coreutils::exit_code::kFailure;
                continue;
            }

            const bool esc = !opts.zero && needs_escape(file);
            const std::string formatted_name = esc ? escape_filename(file) : file;
            const std::string_view prefix = esc ? "\\" : "";

            std::string line;
            if (opts.tag) {
                line = std::format("{}MD5 ({}) = {}{}", prefix, formatted_name, *hex, line_end);
            } else {
                const char mode_ch = opts.binary ? '*' : ' ';
                line = std::format("{}{} {}{}{}", prefix, *hex, mode_ch, formatted_name, line_end);
            }

            auto w = coreutils::io::write_all(stdout, line);
            if (!w) {
                coreutils::error_msg(prog, "write error: {}", w.error());
                return coreutils::exit_code::kFailure;
            }
        }
    }

    if (std::fflush(stdout) != 0) {
        coreutils::error_msg(prog, "write error: {}", coreutils::io::errno_message(errno));
        return coreutils::exit_code::kFailure;
    }

    return status;
}
