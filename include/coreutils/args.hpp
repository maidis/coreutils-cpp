#pragma once

#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace coreutils::args {

/// Whether an option takes an argument.
enum class ArgRequirement {
    None,
    Required,
    Optional,
};

/// Declarative specification for a single CLI option.
struct OptionSpec {
    char short_name = '\0';            ///< Short option character (e.g., 'l'), or '\0' if long-only.
    std::string_view long_name = {};   ///< Long option name without "--" (e.g., "all"), or empty.
    ArgRequirement arg = ArgRequirement::None;
    int id = 0;                        ///< Optional numeric id; defaults to short_name when non-zero.
};

/// A single parsed option occurrence, preserving order of appearance.
struct ParsedOption {
    int id = 0;
    char short_name = '\0';
    std::string_view long_name = {};
    std::optional<std::string> value = std::nullopt;
};

/// Result of parsing command-line arguments.
struct ParseResult {
    std::vector<ParsedOption> options;
    std::vector<std::string> operands;

    [[nodiscard]] bool has(char short_name) const noexcept;
    [[nodiscard]] bool has_long(std::string_view long_name) const noexcept;
    [[nodiscard]] bool has_id(int id) const noexcept;
    [[nodiscard]] std::optional<std::string_view> last_value(char short_name) const noexcept;
    [[nodiscard]] std::optional<std::string_view> last_value_long(std::string_view long_name) const noexcept;
    [[nodiscard]] std::optional<std::string_view> last_value_id(int id) const noexcept;
    [[nodiscard]] std::vector<std::string_view> all_values(char short_name) const;
    [[nodiscard]] std::vector<std::string_view> all_values_long(std::string_view long_name) const;
};

/// Configuration knobs matching GNU getopt_long behavior.
struct ParseConfig {
    bool stop_at_first_operand = false; ///< Equivalent to POSIXLY_CORRECT / '+' prefix (e.g., env, timeout, nice, nohup, chroot).
    bool allow_abbreviated_long = true; ///< GNU getopt_long allows unambiguous prefixes of long options.
    bool treat_single_dash_as_operand = true; ///< "-" is stdin operand, not an option.
};

/// Parse argv[1..argc-1] according to GNU getopt_long rules:
///  - Supports bundled short options (-la, -n5, -n 5)
///  - Supports long options (--format=long, --format long, unambiguous abbreviations)
///  - Supports "--" end-of-options terminator
///  - Supports "-" as a positional operand
///  - Supports optional arguments (--color, --color=auto)
///  - Permutes options and operands unless stop_at_first_operand is set
[[nodiscard]] std::expected<ParseResult, std::string>
parse(int argc, char* argv[], std::span<const OptionSpec> specs, ParseConfig config = {});

/// Convenience overload accepting a vector of string_views (excluding argv[0]).
[[nodiscard]] std::expected<ParseResult, std::string>
parse(std::span<const std::string_view> raw_args, std::span<const OptionSpec> specs, ParseConfig config = {});

/// Extract argv[0] program name (basename only, or fallback).
[[nodiscard]] std::string program_name(int argc, char* argv[], std::string_view fallback);

} // namespace coreutils::args
