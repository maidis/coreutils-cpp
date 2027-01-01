// df — report file system space usage using std::filesystem::space.
// C++26 showcase: std::filesystem::space_info, std::format, std::println (zero OS APIs!).

#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::string format_size(std::uint64_t bytes, bool human, bool si) {
    if (!human && !si) return std::to_string(bytes / 1024ULL);
    const double base = si ? 1000.0 : 1024.0;
    constexpr std::array units{"B", "K", "M", "G", "T", "P"};
    double val = static_cast<double>(bytes);
    std::size_t idx = 0;
    while (val >= base && idx + 1 < units.size()) {
        val /= base;
        ++idx;
    }
    if (idx == 0) return std::format("{}", bytes);
    return (val < 10.0) ? std::format("{:.1f}{}", val, units[idx])
                        : std::format("{:.0f}{}", val, units[idx]);
}

} // namespace

int main(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    const std::span args(argv, static_cast<std::size_t>(argc));

    bool human = false;
    bool si = false;
    std::vector<fs::path> targets;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: df [-hH] [PATH]...\nReport filesystem space usage via std::filesystem::space.");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("df (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg == "-h") { human = true; si = false; continue; }
        if (!opts_done && (arg == "-H" || arg == "--si")) { si = true; human = false; continue; }
        if (!opts_done && arg == "-k") { human = false; si = false; continue; }
        targets.emplace_back(arg);
    }

    if (targets.empty()) targets.emplace_back(".");

    std::println("{:>10} {:>10} {:>10} {:>5}  {}", (human || si) ? "Size" : "1K-blocks", "Used", "Avail", "Use%", "Path");

    int status = 0;
    for (const auto& path : targets) {
        std::error_code ec;
        const fs::space_info sp = fs::space(path, ec);
        if (ec) {
            std::println(stderr, "df: '{}': {}", path.string(), ec.message());
            status = 1;
            continue;
        }
        const std::uint64_t used = (sp.capacity >= sp.free) ? (sp.capacity - sp.free) : 0;
        const std::uint64_t pct = (sp.capacity > 0) ? ((used * 100ULL + sp.capacity / 2) / sp.capacity) : 0;
        std::println("{:>10} {:>10} {:>10} {:>4}%  {}",
                     format_size(sp.capacity, human, si),
                     format_size(used, human, si),
                     format_size(sp.available, human, si),
                     pct, path.string());
    }
    return status;
}
