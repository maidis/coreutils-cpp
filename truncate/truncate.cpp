// truncate — shrink or extend the size of a file to the specified size.
// C++26 showcase: std::filesystem::resize_file, std::from_chars, std::expected.

#include <charconv>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct SizeSpec {
    char op = '='; // '=', '+', '-'
    std::uint64_t bytes = 0;
};

std::expected<SizeSpec, std::string> parse_size(std::string_view sv) {
    if (sv.empty()) return std::unexpected("empty size");
    SizeSpec spec{};
    if (sv[0] == '+' || sv[0] == '-') {
        spec.op = sv[0];
        sv.remove_prefix(1);
    }

    std::uint64_t mult = 1;
    if (!sv.empty()) {
        switch (sv.back()) {
            case 'K': case 'k': mult = 1024ULL; sv.remove_suffix(1); break;
            case 'M': mult = 1024ULL * 1024ULL; sv.remove_suffix(1); break;
            case 'G': mult = 1024ULL * 1024ULL * 1024ULL; sv.remove_suffix(1); break;
            default: break;
        }
    }

    std::uint64_t val = 0;
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), val);
    if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
        return std::unexpected(std::format("invalid number '{}'", sv));
    }
    spec.bytes = val * mult;
    return spec;
}

} // namespace

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));

    bool no_create = false;
    std::optional<SizeSpec> size_spec;
    std::optional<fs::path> ref_file;
    std::vector<fs::path> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: truncate [-c] (-s [+-]SIZE | -r RFILE) FILE...");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("truncate (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-c" || arg == "--no-create")) { no_create = true; continue; }
        if (!opts_done && (arg == "-s" || arg == "--size") && i + 1 < args.size()) {
            auto parsed = parse_size(args[++i]);
            if (!parsed) {
                std::println(stderr, "truncate: {}", parsed.error());
                return 1;
            }
            size_spec = *parsed;
            continue;
        }
        if (!opts_done && (arg == "-r" || arg == "--reference") && i + 1 < args.size()) {
            ref_file = args[++i];
            continue;
        }
        files.emplace_back(arg);
    }

    if ((!size_spec && !ref_file) || files.empty()) {
        std::println(stderr, "truncate: missing size or file operand");
        return 1;
    }

    std::uint64_t ref_size = 0;
    if (ref_file) {
        std::error_code ec;
        ref_size = fs::file_size(*ref_file, ec);
        if (ec) {
            std::println(stderr, "truncate: cannot stat '{}': {}", ref_file->string(), ec.message());
            return 1;
        }
    }

    int status = 0;
    for (const auto& path : files) {
        std::error_code ec;
        if (!fs::exists(path, ec)) {
            if (no_create) continue;
            std::ofstream create(path, std::ios::binary);
            if (!create) {
                std::println(stderr, "truncate: cannot open '{}'", path.string());
                status = 1;
                continue;
            }
        }

        const std::uint64_t current = fs::file_size(path, ec);
        if (ec) {
            std::println(stderr, "truncate: cannot stat '{}': {}", path.string(), ec.message());
            status = 1;
            continue;
        }

        std::uint64_t target = ref_file ? ref_size : current;
        if (size_spec) {
            if (size_spec->op == '=') target = size_spec->bytes;
            else if (size_spec->op == '+') target = current + size_spec->bytes;
            else if (size_spec->op == '-') target = (size_spec->bytes > current) ? 0 : (current - size_spec->bytes);
        }

        fs::resize_file(path, target, ec);
        if (ec) {
            std::println(stderr, "truncate: failed to resize '{}': {}", path.string(), ec.message());
            status = 1;
        }
    }
    return status;
}
