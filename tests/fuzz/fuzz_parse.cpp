// LibFuzzer target for coreutils::parse and coreutils::unicode
#include "coreutils/parse.hpp"
#include "coreutils/unicode.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size > 4096) return 0;
    const std::string_view sv(reinterpret_cast<const char*>(data), size);

    (void)coreutils::parse::parse_int64(sv);
    (void)coreutils::parse::parse_uint64(sv);
    (void)coreutils::parse::parse_double(sv);
    (void)coreutils::parse::parse_size(sv);
    (void)coreutils::parse::parse_duration_seconds(sv);
    (void)coreutils::parse::apply_chmod_mode(sv, 0644U, false);
    (void)coreutils::parse::apply_chmod_mode(sv, 0755U, true);
    (void)coreutils::parse::parse_date_string(sv);
    bool stopped = false;
    (void)coreutils::parse::unescape_string(sv, true, &stopped);
    (void)coreutils::unicode::utf8_display_width(sv);
    (void)coreutils::unicode::utf8_char_count(sv);
    return 0;
}
