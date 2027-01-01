// chmod — change file mode bits (octal and symbolic).
// C++26 showcase: std::filesystem::{perms, permissions, perm_options}, std::expected.

#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace {

std::expected<fs::perms, std::string> parse_mode(std::string_view spec, fs::perms current) {
    if (spec.empty()) return std::unexpected("empty mode");

    // Octal mode: e.g. 0755 or 644
    if (spec[0] >= '0' && spec[0] <= '7') {
        std::uint32_t oct = 0;
        for (char c : spec) {
            if (c < '0' || c > '7') return std::unexpected(std::format("invalid mode '{}'", spec));
            oct = (oct << 3) | static_cast<std::uint32_t>(c - '0');
        }
        return static_cast<fs::perms>(oct & 07777U);
    }

    // Symbolic mode: [ugoa]*([+-=][rwx]*)+[,...]
    fs::perms result = current;
    std::size_t pos = 0;
    while (pos <= spec.size()) {
        const std::size_t comma = spec.find(',', pos);
        const std::string_view clause = (comma == std::string_view::npos) ? spec.substr(pos) : spec.substr(pos, comma - pos);

        bool u = false, g = false, o = false;
        std::size_t i = 0;
        while (i < clause.size() && (clause[i] == 'u' || clause[i] == 'g' || clause[i] == 'o' || clause[i] == 'a')) {
            if (clause[i] == 'u') u = true;
            else if (clause[i] == 'g') g = true;
            else if (clause[i] == 'o') o = true;
            else u = g = o = true;
            ++i;
        }
        if (!u && !g && !o) u = g = o = true;
        if (i >= clause.size() || (clause[i] != '+' && clause[i] != '-' && clause[i] != '=')) {
            return std::unexpected(std::format("invalid mode '{}'", spec));
        }

        while (i < clause.size()) {
            const char op = clause[i++];
            std::uint32_t bits = 0;
            while (i < clause.size() && clause[i] != '+' && clause[i] != '-' && clause[i] != '=') {
                if (clause[i] == 'r') bits |= 4;
                else if (clause[i] == 'w') bits |= 2;
                else if (clause[i] == 'x') bits |= 1;
                else return std::unexpected(std::format("invalid mode '{}'", spec));
                ++i;
            }
            std::uint32_t mask = 0;
            std::uint32_t clear_mask = 0;
            if (u) { mask |= (bits << 6); clear_mask |= 0700U; }
            if (g) { mask |= (bits << 3); clear_mask |= 0070U; }
            if (o) { mask |= bits;        clear_mask |= 0007U; }

            const auto pm = static_cast<fs::perms>(mask);
            if (op == '+') result |= pm;
            else if (op == '-') result &= ~pm;
            else result = (result & ~static_cast<fs::perms>(clear_mask)) | pm;
        }

        if (comma == std::string_view::npos) break;
        pos = comma + 1;
    }
    return result;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));

    bool recursive = false;
    bool verbose = false;
    std::vector<std::string_view> pos_args;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: chmod [-Rv] MODE FILE...\nChange file mode bits using std::filesystem::permissions.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("chmod (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-R" || arg == "--recursive")) { recursive = true; continue; }
        if (!opts_done && (arg == "-v" || arg == "--verbose")) { verbose = true; continue; }
        pos_args.push_back(arg);
    }

    if (pos_args.size() < 2) {
        std::println(stderr, "chmod: missing operand");
        return 1;
    }

    const std::string_view mode_spec = pos_args[0];
    int status = 0;

    auto apply_one = [&](const fs::path& p) {
        std::error_code ec;
        const auto st = fs::status(p, ec);
        if (ec || !fs::exists(st)) {
            std::println(stderr, "chmod: cannot access '{}': No such file or directory", p.string());
            status = 1;
            return;
        }
        auto next = parse_mode(mode_spec, st.permissions());
        if (!next) {
            std::println(stderr, "chmod: {}", next.error());
            status = 1;
            return;
        }
        fs::permissions(p, *next, fs::perm_options::replace, ec);
        if (ec) {
            std::println(stderr, "chmod: changing permissions of '{}': {}", p.string(), ec.message());
            status = 1;
        } else if (verbose) {
            std::println("mode of '{}' changed to {:04o}", p.string(), static_cast<unsigned>(*next) & 07777U);
        }
    };

    for (std::size_t i = 1; i < pos_args.size(); ++i) {
        const fs::path target(pos_args[i]);
        apply_one(target);
        if (recursive) {
            std::error_code ec;
            for (const auto& entry : fs::recursive_directory_iterator(target, ec)) {
                apply_one(entry.path());
            }
        }
    }
    return status;
}
