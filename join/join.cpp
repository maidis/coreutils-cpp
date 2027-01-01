// join — join lines of two sorted files on a common field.
// C++26 showcase: relational merge-join with Cartesian group expansion, std::optional, std::string_view.

#include <charconv>
#include <fstream>
#include <iostream>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct Record {
    std::string raw;
    std::vector<std::string> fields;
};

std::vector<Record> read_records(std::istream& in, std::optional<char> sep) {
    std::vector<Record> out;
    std::string line;
    while (std::getline(in, line)) {
        Record rec{std::move(line), {}};
        const std::string_view sv(rec.raw);
        if (sep) {
            std::size_t pos = 0;
            while (true) {
                const auto hit = sv.find(*sep, pos);
                if (hit == std::string_view::npos) { rec.fields.emplace_back(sv.substr(pos)); break; }
                rec.fields.emplace_back(sv.substr(pos, hit - pos));
                pos = hit + 1;
            }
        } else {
            std::size_t pos = 0;
            while (pos < sv.size()) {
                while (pos < sv.size() && (sv[pos] == ' ' || sv[pos] == '\t')) ++pos;
                const std::size_t start = pos;
                while (pos < sv.size() && sv[pos] != ' ' && sv[pos] != '\t') ++pos;
                if (pos > start) rec.fields.emplace_back(sv.substr(start, pos - start));
            }
        }
        out.push_back(std::move(rec));
    }
    return out;
}

std::string_view key_of(const Record& r, std::size_t field_1based) noexcept {
    return (field_1based >= 1 && field_1based <= r.fields.size()) ? r.fields[field_1based - 1] : std::string_view{};
}

void emit_joined(const Record& a, const Record& b, std::size_t f1, std::size_t f2, char delim) {
    std::print("{}", key_of(a, f1));
    for (std::size_t i = 0; i < a.fields.size(); ++i) {
        if (i + 1 != f1) std::print("{}{}", delim, a.fields[i]);
    }
    for (std::size_t i = 0; i < b.fields.size(); ++i) {
        if (i + 1 != f2) std::print("{}{}", delim, b.fields[i]);
    }
    std::println("");
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    std::size_t f1 = 1, f2 = 1;
    std::optional<char> sep;
    bool unpair1 = false, unpair2 = false;
    std::vector<std::string_view> files;

    bool opts_done = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (!opts_done && arg == "--") { opts_done = true; continue; }
        if (!opts_done && arg == "--help") {
            std::println("Usage: join [-1 FIELD] [-2 FIELD] [-t CHAR] [-a 1|2] FILE1 FILE2");
            return 0;
        }
        if (!opts_done && arg == "--version") { std::println("join (coreutils-cpp C++26)"); return 0; }
        if (!opts_done && (arg == "-1" || arg == "-2") && i + 1 < args.size()) {
            const std::string_view v(args[++i]);
            std::size_t& dst = (arg == "-1") ? f1 : f2;
            auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), dst);
            if (ec != std::errc{} || dst == 0) { std::println(stderr, "join: invalid field '{}'", v); return 1; }
            continue;
        }
        if (!opts_done && arg == "-t" && i + 1 < args.size()) {
            const std::string_view s(args[++i]);
            if (s.size() != 1) { std::println(stderr, "join: multi-character tab"); return 1; }
            sep = s[0];
            continue;
        }
        if (!opts_done && arg == "-a" && i + 1 < args.size()) {
            const std::string_view s(args[++i]);
            if (s == "1") unpair1 = true;
            else if (s == "2") unpair2 = true;
            else { std::println(stderr, "join: invalid file number '{}'", s); return 1; }
            continue;
        }
        files.push_back(arg);
    }

    if (files.size() != 2) {
        std::println(stderr, "join: expected two file operands");
        return 1;
    }

    std::ifstream in1{std::string(files[0])}, in2{std::string(files[1])};
    if (!in1) { std::println(stderr, "join: {}: No such file", files[0]); return 1; }
    if (!in2) { std::println(stderr, "join: {}: No such file", files[1]); return 1; }

    const auto left = read_records(in1, sep);
    const auto right = read_records(in2, sep);
    const char out_delim = sep.value_or(' ');

    std::size_t i = 0, j = 0;
    while (i < left.size() && j < right.size()) {
        const auto ka = key_of(left[i], f1);
        const auto kb = key_of(right[j], f2);
        if (ka < kb) {
            if (unpair1) std::println("{}", left[i].raw);
            ++i;
        } else if (kb < ka) {
            if (unpair2) std::println("{}", right[j].raw);
            ++j;
        } else {
            // Cartesian product of matching key groups.
            std::size_t ie = i, je = j;
            while (ie < left.size() && key_of(left[ie], f1) == ka) ++ie;
            while (je < right.size() && key_of(right[je], f2) == kb) ++je;
            for (std::size_t a = i; a < ie; ++a) {
                for (std::size_t b = j; b < je; ++b) {
                    emit_joined(left[a], right[b], f1, f2, out_delim);
                }
            }
            i = ie;
            j = je;
        }
    }
    while (unpair1 && i < left.size()) std::println("{}", left[i++].raw);
    while (unpair2 && j < right.size()) std::println("{}", right[j++].raw);
    return 0;
}
