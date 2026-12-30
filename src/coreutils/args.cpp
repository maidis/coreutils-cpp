#include "coreutils/args.hpp"

#include <algorithm>
#include <filesystem>
#include <format>

namespace coreutils::args {

bool ParseResult::has(char short_name) const noexcept {
    return std::ranges::any_of(options, [short_name](const ParsedOption& o) {
        return o.short_name == short_name;
    });
}

bool ParseResult::has_long(std::string_view long_name) const noexcept {
    return std::ranges::any_of(options, [long_name](const ParsedOption& o) {
        return o.long_name == long_name;
    });
}

bool ParseResult::has_id(int id) const noexcept {
    return std::ranges::any_of(options, [id](const ParsedOption& o) {
        return o.id == id;
    });
}

std::optional<std::string_view> ParseResult::last_value(char short_name) const noexcept {
    for (auto it = options.rbegin(); it != options.rend(); ++it) {
        if (it->short_name == short_name) {
            if (it->value) return std::string_view(*it->value);
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::optional<std::string_view> ParseResult::last_value_long(std::string_view long_name) const noexcept {
    for (auto it = options.rbegin(); it != options.rend(); ++it) {
        if (it->long_name == long_name) {
            if (it->value) return std::string_view(*it->value);
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::optional<std::string_view> ParseResult::last_value_id(int id) const noexcept {
    for (auto it = options.rbegin(); it != options.rend(); ++it) {
        if (it->id == id) {
            if (it->value) return std::string_view(*it->value);
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::vector<std::string_view> ParseResult::all_values(char short_name) const {
    std::vector<std::string_view> result;
    for (const auto& opt : options) {
        if (opt.short_name == short_name && opt.value) {
            result.emplace_back(*opt.value);
        }
    }
    return result;
}

std::vector<std::string_view> ParseResult::all_values_long(std::string_view long_name) const {
    std::vector<std::string_view> result;
    for (const auto& opt : options) {
        if (opt.long_name == long_name && opt.value) {
            result.emplace_back(*opt.value);
        }
    }
    return result;
}

std::expected<ParseResult, std::string>
parse(int argc, char* argv[], std::span<const OptionSpec> specs, ParseConfig config) {
    std::vector<std::string_view> raw;
    if (argc > 1) {
        raw.reserve(static_cast<std::size_t>(argc - 1));
        for (int i = 1; i < argc; ++i) {
            raw.emplace_back(argv[i]);
        }
    }
    return parse(raw, specs, config);
}

std::expected<ParseResult, std::string>
parse(std::span<const std::string_view> raw_args, std::span<const OptionSpec> specs, ParseConfig config) {
    ParseResult result;
    bool end_of_options = false;

    auto resolve_id = [](const OptionSpec& s) noexcept -> int {
        return s.id != 0 ? s.id : static_cast<unsigned char>(s.short_name);
    };

    for (std::size_t i = 0; i < raw_args.size(); ++i) {
        const std::string_view arg = raw_args[i];

        if (end_of_options) {
            result.operands.emplace_back(arg);
            continue;
        }

        if (arg == "--") {
            end_of_options = true;
            continue;
        }

        if (arg.size() < 2 || arg[0] != '-' || (config.treat_single_dash_as_operand && arg == "-")) {
            result.operands.emplace_back(arg);
            if (config.stop_at_first_operand) {
                end_of_options = true;
            }
            continue;
        }

        // Long option: --name or --name=value
        if (arg.starts_with("--")) {
            const std::string_view body = arg.substr(2);
            const std::size_t eq_pos = body.find('=');
            const std::string_view name = (eq_pos == std::string_view::npos) ? body : body.substr(0, eq_pos);
            const bool has_eq = (eq_pos != std::string_view::npos);
            const std::string_view inline_val = has_eq ? body.substr(eq_pos + 1) : std::string_view{};

            const OptionSpec* exact = nullptr;
            std::vector<const OptionSpec*> prefix_matches;
            for (const auto& spec : specs) {
                if (spec.long_name.empty()) continue;
                if (spec.long_name == name) {
                    exact = &spec;
                    break;
                }
                if (config.allow_abbreviated_long && spec.long_name.starts_with(name)) {
                    prefix_matches.push_back(&spec);
                }
            }

            const OptionSpec* matched = exact;
            if (!matched) {
                if (prefix_matches.size() == 1) {
                    matched = prefix_matches.front();
                } else if (prefix_matches.size() > 1) {
                    return std::unexpected(std::format("option '--{}' is ambiguous", name));
                } else {
                    return std::unexpected(std::format("unrecognized option '--{}'", name));
                }
            }

            ParsedOption parsed{
                .id = resolve_id(*matched),
                .short_name = matched->short_name,
                .long_name = matched->long_name,
                .value = std::nullopt,
            };

            switch (matched->arg) {
                case ArgRequirement::None:
                    if (has_eq) {
                        return std::unexpected(std::format("option '--{}' doesn't allow an argument", matched->long_name));
                    }
                    break;
                case ArgRequirement::Required:
                    if (has_eq) {
                        parsed.value = std::string(inline_val);
                    } else if (i + 1 < raw_args.size()) {
                        parsed.value = std::string(raw_args[++i]);
                    } else {
                        return std::unexpected(std::format("option '--{}' requires an argument", matched->long_name));
                    }
                    break;
                case ArgRequirement::Optional:
                    if (has_eq) {
                        parsed.value = std::string(inline_val);
                    }
                    break;
            }
            result.options.push_back(std::move(parsed));
            continue;
        }

        // Short option cluster: -a, -la, -n5, -n 5
        for (std::size_t j = 1; j < arg.size(); ++j) {
            const char ch = arg[j];
            const OptionSpec* matched = nullptr;
            for (const auto& spec : specs) {
                if (spec.short_name != '\0' && spec.short_name == ch) {
                    matched = &spec;
                    break;
                }
            }
            if (!matched) {
                return std::unexpected(std::format("invalid option -- '{}'", ch));
            }

            ParsedOption parsed{
                .id = resolve_id(*matched),
                .short_name = matched->short_name,
                .long_name = matched->long_name,
                .value = std::nullopt,
            };

            if (matched->arg == ArgRequirement::Required) {
                if (j + 1 < arg.size()) {
                    parsed.value = std::string(arg.substr(j + 1));
                } else if (i + 1 < raw_args.size()) {
                    parsed.value = std::string(raw_args[++i]);
                } else {
                    return std::unexpected(std::format("option requires an argument -- '{}'", ch));
                }
                result.options.push_back(std::move(parsed));
                break; // Remainder consumed as option argument
            } else if (matched->arg == ArgRequirement::Optional) {
                if (j + 1 < arg.size()) {
                    parsed.value = std::string(arg.substr(j + 1));
                    result.options.push_back(std::move(parsed));
                    break;
                }
                result.options.push_back(std::move(parsed));
            } else {
                result.options.push_back(std::move(parsed));
            }
        }
    }

    return result;
}

std::string program_name(int argc, char* argv[], std::string_view fallback) {
    if (argc > 0 && argv && argv[0] && argv[0][0] != '\0') {
        std::filesystem::path p(argv[0]);
        auto base = p.filename().string();
        if (!base.empty()) return base;
    }
    return std::string(fallback);
}

} // namespace coreutils::args
