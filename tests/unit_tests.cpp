// Unit tests for coreutils_common (C++26 shared library)
#include "coreutils/args.hpp"
#include "coreutils/bigint.hpp"
#include "coreutils/hash.hpp"
#include "coreutils/human.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"

#include <cmath>
#include <cstdlib>
#include <print>
#include <span>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void check(bool cond, std::string_view expr, int line) {
    if (!cond) {
        std::println(stderr, "FAIL (line {}): {}", line, expr);
        ++g_failures;
    }
}

#define CHECK(expr) check(static_cast<bool>(expr), #expr, __LINE__)

void test_args() {
    using namespace coreutils::args;
    constexpr OptionSpec specs[] = {
        {'a', "all", ArgRequirement::None, 0},
        {'l', "long", ArgRequirement::None, 0},
        {'n', "lines", ArgRequirement::Required, 0},
        {'\0', "color", ArgRequirement::Optional, 1000},
    };
    const std::string_view argv1[] = {"-la", "-n10", "--color=always", "--", "-not-an-opt", "file.txt"};
    auto res = parse(argv1, specs);
    CHECK(res.has_value());
    CHECK(res->has('a'));
    CHECK(res->has('l'));
    CHECK(res->last_value('n') == "10");
    CHECK(res->last_value_id(1000) == "always");
    CHECK(res->operands.size() == 2);
    CHECK(res->operands[0] == "-not-an-opt");
    CHECK(res->operands[1] == "file.txt");

    // Abbreviated long option
    const std::string_view argv2[] = {"--lin", "25", "-"};
    auto res2 = parse(argv2, specs);
    CHECK(res2.has_value());
    CHECK(res2->last_value('n') == "25");
    CHECK(res2->operands.size() == 1 && res2->operands[0] == "-");

    // stop_at_first_operand (e.g., env / timeout)
    const std::string_view argv3[] = {"-a", "cmd", "-l", "--unknown"};
    auto res3 = parse(argv3, specs, {.stop_at_first_operand = true});
    CHECK(res3.has_value());
    CHECK(res3->has('a'));
    CHECK(!res3->has('l'));
    CHECK(res3->operands.size() == 3);
}

void test_parse() {
    using namespace coreutils::parse;
    CHECK(parse_int64("-42") == -42);
    CHECK(!parse_int64("42abc").has_value());
    CHECK(parse_uint64("18446744073709551615") == 18446744073709551615ULL);

    CHECK(parse_size("10") == 10ULL);
    CHECK(parse_size("2K") == 2048ULL);
    CHECK(parse_size("2kB") == 2000ULL);
    CHECK(parse_size("3M") == 3ULL * 1024 * 1024);
    CHECK(parse_size("4b") == 2048ULL);
    CHECK(!parse_size("10Z").has_value());

    auto d1 = parse_duration_seconds("1.5s");
    CHECK(d1 && std::abs(*d1 - 1.5) < 1e-9);
    auto d2 = parse_duration_seconds("2m");
    CHECK(d2 && std::abs(*d2 - 120.0) < 1e-9);
    CHECK(!parse_duration_seconds("-5").has_value());
    CHECK(!parse_duration_seconds("10xs").has_value());

    // chmod symbolic and octal modes
    CHECK(apply_chmod_mode("0755", 0644, false) == 0755U);
    CHECK(apply_chmod_mode("u+x,go-w", 0666, false) == 0744U);
    CHECK(apply_chmod_mode("a=rX", 0644, false) == 0444U);
    CHECK(apply_chmod_mode("a=rX", 0644, true) == 0555U);
    CHECK(apply_chmod_mode("a=rX", 0744, false) == 0555U);

    // Floating point std::from_chars (decimal, hex float, inf, rejection)
    auto f1 = parse_double("  -3.25 ");
    CHECK(f1 && std::abs(*f1 - (-3.25)) < 1e-12);
    auto f2 = parse_double("+0x1.8p+1");
    CHECK(f2 && std::abs(*f2 - 3.0) < 1e-12);
    auto f3 = parse_double("inf");
    CHECK(f3 && std::isinf(*f3) && *f3 > 0);
    CHECK(!parse_double("1.5xyz").has_value());

    // Date parsing (<chrono> sys_days + std::from_chars)
    auto ts = parse_date_string("2025-01-15T12:30:45Z");
    CHECK(ts && ts->seconds == 1736944245LL);
    auto ts_tz = parse_date_string("2025-01-15T15:30:45+03:00");
    CHECK(ts_tz && ts_tz->seconds == 1736944245LL);
    auto ts_epoch = parse_date_string("@1700000000");
    CHECK(ts_epoch && ts_epoch->seconds == 1700000000LL);

    // Unescape
    bool stopped = false;
    CHECK(unescape_string("a\\nb\\tc\\x41", false, &stopped) == "a\nb\tcA");
    CHECK(!stopped);
    CHECK(unescape_string("hi\\cworld", false, &stopped) == "hi");
    CHECK(stopped);
}

void test_hash() {
    using namespace coreutils::hash;
    // RFC 1321 test vectors for MD5
    {
        Md5 h;
        CHECK(h.finalize_hex() == "d41d8cd98f00b204e9800998ecf8427e");
    }
    {
        Md5 h;
        std::string_view msg = "abc";
        h.update(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(msg.data()), msg.size()));
        CHECK(h.finalize_hex() == "900150983cd24fb0d6963f7d28e17f72");
    }
    {
        Md5 h;
        std::string_view msg = "The quick brown fox jumps over the lazy dog";
        h.update(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(msg.data()), msg.size()));
        CHECK(h.finalize_hex() == "9e107d9d372bb6826bd81d3542a419d6");
    }

    // POSIX cksum CRC-32 ("hello\n" -> 3015617425 6)
    {
        PosixCrc32 crc;
        std::string_view msg = "hello\n";
        crc.update(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(msg.data()), msg.size()));
        CHECK(crc.finalize() == 3015617425U);
        CHECK(crc.byte_count() == 6ULL);
    }

    // BSD & SysV sum
    {
        BsdSum16 bsd;
        SysVSum16 sysv;
        std::string_view msg = "hello\n";
        auto sp = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(msg.data()), msg.size());
        bsd.update(sp);
        sysv.update(sp);
        CHECK(bsd.blocks_1024() == 1ULL);
        CHECK(sysv.checksum() == static_cast<std::uint16_t>('h' + 'e' + 'l' + 'l' + 'o' + '\n'));
    }
}

void test_human_and_bigint() {
    using namespace coreutils::human;
    CHECK(format_size(512) == "512");
    CHECK(format_size(1024) == "1.0K");
    CHECK(format_size(1536) == "1.5K");
    CHECK(format_size(1000, {.si = true}) == "1.0k");

    using namespace coreutils::math;
    auto a = parse_bigint("123456789012345678901234567890");
    auto b = parse_bigint("987654321098765432109876543210");
    CHECK(a && b);
    CHECK(to_string(*a + *b) == "1111111110111111111011111111100");
    CHECK(to_string((*b) / (*a)) == "8");
}

void test_platform() {
    using namespace coreutils::platform;
    CHECK(format_mode_string(kModeReg | 0755) == "-rwxr-xr-x");
    CHECK(format_mode_string(kModeDir | 01777) == "drwxrwxrwt");
    CHECK(available_processors(false) >= 1);
    CHECK(!get_system_info().sysname.empty());
    CHECK(signal_from_name("SIGTERM").has_value());
    CHECK(signal_from_name("TERM").has_value());

    // Verify COREUTILS_TEST_SANDBOX=1 failsafes block host-mutating OS calls
    CHECK(set_env_var("COREUTILS_TEST_SANDBOX", "1"));
    CHECK(!set_hostname("sandbox-blocked-host").has_value());
    CHECK(!change_root("/tmp").has_value());
    CHECK(!send_signal(-1, 15).has_value());
    CHECK(!send_signal(0, 15).has_value());
    CHECK(!send_signal(1, 15).has_value());
    CHECK(unset_env_var("COREUTILS_TEST_SANDBOX"));
}

} // namespace

int main() {
    test_args();
    test_parse();
    test_hash();
    test_human_and_bigint();
    test_platform();

    if (g_failures == 0) {
        std::println("All coreutils_common unit tests passed!");
        return EXIT_SUCCESS;
    }
    std::println(stderr, "{} unit test assertion(s) failed.", g_failures);
    return EXIT_FAILURE;
}
