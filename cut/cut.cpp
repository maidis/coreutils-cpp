// cut — remove sections from each line of files.
// C++26 showcase: interval merging, std::ranges::sort, std::expected, UTF-8 character slicing.

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <expected>
#include <format>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::uint64_t kInf = std::numeric_limits<std::uint64_t>::max();

struct Range {
    std::uint64_t lo = 1;
    std::uint64_t hi = kInf;
};

enum class Mode { None, Bytes, Chars, Fields };

std::expected<std::vector<Range>, std::string> parse_ranges(std::string_view spec, bool complement) {
    std::vector<Range> raw;
    std::size_t pos = 0;
    auto parse_u64 = [](std::string_view s) -> std::optional<std::uint64_t> {
        std::uint64_t v = 0;
        auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
        if (ec != std::errc{} || ptr != s.data() + s.size() || v == 0) return std::nullopt;
        return v;
    };

    while (pos <= spec.size()) {
        const std::size_t comma = spec.find(',', pos);
        const std::string_view tok = (comma == std::string_view::npos) ? spec.substr(pos) : spec.substr(pos, comma - pos);
        const std::size_t dash = tok.find('-');
        if (dash == std::string_view::npos) {
            auto v = parse_u64(tok);
            if (!v) return std::unexpected(std::format("invalid position '{}'", tok));
            raw.push_back({*v, *v});
        } else {
            const std::string_view l = tok.substr(0, dash), r = tok.substr(dash + 1);
            if (l.empty() && r.empty()) return std::unexpected("invalid range '-'");
            const auto lo = l.empty() ? std::optional<std::uint64_t>(1) : parse_u64(l);
            const auto hi = r.empty() ? std::optional<std::uint64_t>(kInf) : parse_u64(r);
            if (!lo || !hi || *lo > *hi) return std::unexpected(std::format("invalid range '{}'", tok));
            raw.push_back({*lo, *hi});
        }
        if (comma == std::string_view::npos) break;
        pos = comma + 1;
    }

    std::ranges::sort(raw, [](const Range& a, const Range& b) { return a.lo < b.lo; });
    std::vector<Range> merged;
    for (const auto& r : raw) {
        if (!merged.empty() && (merged.back().hi == kInf || r.lo <= merged.back().hi + 1)) {
            merged.back().hi = std::max(merged.back().hi, r.hi);
        } else {
            merged.push_back(r);
        }
    }

    if (!complement) return merged;

    std::vector<Range> comp;
    std::uint64_t cur = 1;
    for (const auto& r : merged) {
        if (r.lo > cur) comp.push_back({cur, r.lo - 1});
        if (r.hi == kInf) return comp;
        cur = r.hi + 1;
    }
    comp.push_back({cur, kInf});
    return comp;
}

bool in_ranges(std::uint64_t pos, const std::vector<Range>& ranges) noexcept {
    return std::ranges::any_of(ranges, [&](const Range& r) { return pos >= r.lo && pos <= r.hi; });
}

std::size_t utf8_len(std::string_view s, std::size_t i) noexcept {
    const unsigned char b = static_cast<unsigned char>(s[i]);
    if (b < 0x80) return 1;
    std::size_t w = ((b & 0xE0) == 0xC0) ? 2 : ((b & 0xF0) == 0xE0) ? 3 : ((b & 0xF8) == 0xF0) ? 4 : 1;
    return (i + w <= s.size()) ? w : 1;
}

void process(std::istream& in, Mode mode, const std::vector<Range>& ranges,
             char delim, bool only_delim, std::optional<std::string_view> out_delim) {
    const std::string def_sep(1, delim);
    const std::string_view sep = out_delim.value_or(def_sep);
    std::string line;
    std::string out;
    out.reserve(65536);

    while (std::getline(in, line)) {
        if (mode == Mode::Bytes) {
            for (std::size_t i = 0; i < line.size(); ++i) {
                if (in_ranges(i + 1, ranges)) out.push_back(line[i]);
            }
            out.push_back('\n');
        } else if (mode == Mode::Chars) {
            std::uint64_t idx = 1;
            for (std::size_t i = 0; i < line.size();) {
                const std::size_t w = utf8_len(line, i);
                if (in_ranges(idx, ranges)) out.append(line.data() + i, w);
                i += w;
                ++idx;
            }
            out.push_back('\n');
        } else {
            if (line.find(delim) == std::string::npos) {
                if (!only_delim) { out.append(line); out.push_back('\n'); }
            } else {
                std::size_t pos = 0;
                std::uint64_t field = 1;
                bool first = true;
                while (true) {
                    const std::size_t next = line.find(delim, pos);
                    const std::string_view sv = (next == std::string_view::npos)
                        ? std::string_view(line).substr(pos)
                        : std::string_view(line).substr(pos, next - pos);
                    if (in_ranges(field, ranges)) {
                        if (!first) out.append(sep);
                        out.append(sv);
                        first = false;
                    }
                    if (next == std::string_view::npos) break;
                    pos = next + 1;
                    ++field;
                }
                out.push_back('\n');
            }
        }
        if (out.size() >= 65536) {
            std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
            out.clear();
        }
    }
    if (!out.empty()) std::cout.write(out.data(), static_cast<std::streamsize>(out.size()));
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    Mode mode = Mode::None;
    std::string_view list_spec;
    char delim = '\t';
    bool only_delim = false;
    bool complement = false;
    std::optional<std::string_view> out_delim;
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: cut (-b|-c|-f) LIST [-d DELIM] [-s] [--complement] [FILE]...");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("cut (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && arg == "--complement") { complement = true; continue; }
        if (!opts_done && arg.starts_with("--output-delimiter=")) { out_delim = arg.substr(19); continue; }
        if (!opts_done && arg == "-s") { only_delim = true; continue; }
        if (!opts_done && (arg == "-b" || arg == "-c" || arg == "-f") && i + 1 < args.size()) {
            mode = (arg == "-b") ? Mode::Bytes : (arg == "-c" ? Mode::Chars : Mode::Fields);
            list_spec = args[++i];
            continue;
        }
        if (!opts_done && arg.size() > 2 && (arg.starts_with("-b") || arg.starts_with("-c") || arg.starts_with("-f"))) {
            mode = (arg[1] == 'b') ? Mode::Bytes : (arg[1] == 'c' ? Mode::Chars : Mode::Fields);
            list_spec = arg.substr(2);
            continue;
        }
        if (!opts_done && arg == "-d" && i + 1 < args.size()) {
            const std::string_view d(args[++i]);
            delim = d.empty() ? '\0' : d[0];
            continue;
        }
        if (!opts_done && arg.starts_with("-d") && arg.size() >= 3) {
            delim = arg[2];
            continue;
        }
        files.push_back(arg);
    }

    if (mode == Mode::None) {
        std::println(stderr, "cut: you must specify a list of bytes (-b), characters (-c), or fields (-f)");
        return 1;
    }
    auto ranges = parse_ranges(list_spec, complement);
    if (!ranges) {
        std::println(stderr, "cut: {}", ranges.error());
        return 1;
    }
    if (files.empty()) files.push_back("-");
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    int status = 0;
    for (std::string_view path : files) {
        if (path == "-") {
            process(std::cin, mode, *ranges, delim, only_delim, out_delim);
        } else {
            std::ifstream in{std::string(path)};
            if (!in) {
                std::println(stderr, "cut: {}: No such file or directory", path);
                status = 1;
                continue;
            }
            process(in, mode, *ranges, delim, only_delim, out_delim);
        }
    }
    std::cout.flush();
    if (!std::cout) { std::println(stderr, "cut: write error"); return 1; }
    return status;
}
