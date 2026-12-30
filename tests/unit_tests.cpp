// Unit tests for coreutils_common (C++26 shared library)
#include "coreutils/args.hpp"
#include "coreutils/bigint.hpp"
#include "coreutils/hash.hpp"
#include "coreutils/human.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/unicode.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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
    auto ts_rel = parse_date_string("next friday", Timestamp{1736944245LL, 0});
    CHECK(ts_rel && ts_rel->seconds > 1736944245LL);
    auto ts_last = parse_date_string("last monday", Timestamp{1736944245LL, 0});
    CHECK(ts_last && ts_last->seconds < 1736944245LL);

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

    // FIPS 180-4 SHA-1 / SHA-224 / SHA-256 / SHA-384 / SHA-512 & RFC 7693 BLAKE2b
    auto bytes_of = [](std::string_view s) {
        return std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
    };
    {
        Sha1 s1;
        s1.update(bytes_of("abc"));
        CHECK(s1.finalize_hex() == "a9993e364706816aba3e25717850c26c9cd0d89d");

        Sha256 s224(true);
        s224.update(bytes_of("abc"));
        CHECK(s224.finalize_hex() == "23097d223405d8228642a477bda255b32aadbce4bda0b3f7e36c9da7");

        Sha256 s256(false);
        s256.update(bytes_of("abc"));
        CHECK(s256.finalize_hex() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

        // FIPS 180-4 multi-block SHA-256 vector (exercises ARMv8/SHA-NI & scalar message schedule across blocks)
        Sha256 s256_multi(false);
        s256_multi.update(bytes_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"));
        CHECK(s256_multi.finalize_hex() == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

        // Large 1000-byte 'a' vector (16 consecutive 64-byte blocks)
        Sha256 s256_1000(false);
        const std::string thousand_a(1000, 'a');
        s256_1000.update(bytes_of(thousand_a));
        CHECK(s256_1000.finalize_hex() == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");

        Sha512 s384(true);
        s384.update(bytes_of("abc"));
        CHECK(s384.finalize_hex() ==
              "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7");

        Sha512 s512(false);
        s512.update(bytes_of("abc"));
        CHECK(s512.finalize_hex() ==
              "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
              "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");

        Blake2b b2_empty(64);
        CHECK(b2_empty.finalize_hex() ==
              "786a02f742015903c6c6fd852552d272912f4740e15847618a86e217f71f5419"
              "d25e1031afee585313896444934eb04b903a685b1448b755d56f701afe9be2ce");

        Blake2b b2_abc(64);
        b2_abc.update(bytes_of("abc"));
        CHECK(b2_abc.finalize_hex() ==
              "ba80a53f981c4d0d6a2797b69f12f6e94c212f14685ac4b74b12bb6fdbffa2d1"
              "7d87c5392aab792dc252d5de4533cc9518d38aa8dbf1925ab92386edd4009923");

        Blake2b b2_16(16);
        b2_16.update(bytes_of("abc"));
        CHECK(b2_16.finalize_hex().size() == 32);
    }
}

void test_unicode() {
    using namespace coreutils::unicode;
    CHECK(utf8_char_count("hello") == 5);
    CHECK(utf8_display_width("hello") == 5);
    // Turkish UTF-8 characters (multi-byte, narrow display width = 1 each)
    CHECK(utf8_char_count("şğüöçıİ") == 7);
    CHECK(utf8_display_width("şğüöçıİ") == 7);
    // Combining acute accent (e + U+0301 -> 2 codepoints, width 1)
    CHECK(utf8_char_count("e\xCC\x81") == 2);
    CHECK(utf8_display_width("e\xCC\x81") == 1);
    // East Asian Wide CJK characters (2 columns each)
    CHECK(utf8_char_count("\xE4\xB8\xAD\xE6\x96\x87") == 2);
    CHECK(utf8_display_width("\xE4\xB8\xAD\xE6\x96\x87") == 4);
    // Emoji (2 columns)
    CHECK(codepoint_width(U'\U0001F680') == 2);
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
    test_unicode();
    test_human_and_bigint();
    test_platform();

    if (g_failures == 0) {
        std::println("All coreutils_common unit tests passed!");
        return EXIT_SUCCESS;
    }
    std::println(stderr, "{} unit test assertion(s) failed.", g_failures);
    return EXIT_FAILURE;
}
