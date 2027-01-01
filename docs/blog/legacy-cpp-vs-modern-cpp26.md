# Legacy C++ vs. Modern C++26: 6 Real-World Transformations from UNIX Core Utilities

When people debate "Modern C++", examples are often abstract toy classes (`Shape`, `Animal`, `Widget`). Classic UNIX Core Utilities are a much better laboratory: every tool solves a concrete, familiar systems problem in 50–250 lines.

All six before/after transformations below come directly from [`coreutils-cpp`](https://github.com/maidis/coreutils-cpp) — 66 standalone single-file utilities written with **0 `#ifdef`**, **0 OS headers**, **0 external libraries**, and **0 `reinterpret_cast`**.

---

## 1. Lookup Tables & Tests: Runtime `init()` → `consteval` + `static_assert` (`cksum`)

### Before (C++98 / C-style)
Tables were either hardcoded as 256 magic hex numbers (impossible to audit) or initialized at startup with mutable global state, and verified only by running an external test binary:

```cpp
static uint32_t crc_table[256];
static bool crc_initialized = false;

void init_crc_table() {
    if (crc_initialized) return;
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t crc = i << 24;
        for (int b = 0; b < 8; ++b)
            crc = (crc & 0x80000000U) ? ((crc << 1) ^ 0x04C11DB7U) : (crc << 1);
        crc_table[i] = crc;
    }
    crc_initialized = true;
}
```

### After (Modern C++26 — [`cksum/cksum.cpp`](../../cksum/cksum.cpp))
The table is generated *strictly at compile time* (`consteval`), baked into `.rodata`, and the entire POSIX CRC-32 engine is self-verified by the compiler before linking:

```cpp
consteval std::array<std::uint32_t, 256> make_posix_crc32_table() {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t crc = i << 24;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x80000000U) ? ((crc << 1) ^ 0x04C11DB7U) : (crc << 1);
        }
        table[i] = crc;
    }
    return table;
}

constexpr auto kCrcTable = make_posix_crc32_table();

// Verified by the compiler on every build:
static_assert(crc32_of("")       == std::pair<std::uint32_t, std::uint64_t>{4294967295U, 0ULL});
static_assert(crc32_of("hello\n") == std::pair<std::uint32_t, std::uint64_t>{3015617425U, 6ULL});
```

**What improved:** Zero startup cost, zero mutable globals, zero magic lookup tables, and broken polynomial logic becomes a *compile error*.

---

## 2. Binary Buffers & Endianness: `reinterpret_cast` + `#ifdef` → `std::as_bytes` + `<bit>` (`sha256sum`)

### Before (Legacy C++)
Reading raw bytes from an `istream` into a hash engine and decoding big-endian 32-bit words typically meant `reinterpret_cast`, manual shifts, or platform byte-order macros:

```cpp
uint32_t load_be32(const unsigned char* p) {
#if defined(_WIN32)
    return _byteswap_ulong(*reinterpret_cast<const uint32_t*>(p)); // UB: unaligned + strict aliasing!
#else
    return be32toh(*reinterpret_cast<const uint32_t*>(p));
#endif
}

char buf[65536];
while (in.read(buf, sizeof(buf)) || in.gcount() > 0) {
    sha_update(&ctx, reinterpret_cast<const unsigned char*>(buf), in.gcount());
}
```

### After (Modern C++26 — [`sha256sum/sha256sum.cpp`](../../sha256sum/sha256sum.cpp))
Standard `<bit>` + `std::as_bytes` eliminates undefined behavior, `#ifdef`, and `reinterpret_cast` — and still compiles to a single `bswap` instruction *and* works inside `constexpr`:

```cpp
constexpr std::uint32_t load_be32(const std::byte* p) noexcept {
    const auto v = std::bit_cast<std::uint32_t>(std::array{p[0], p[1], p[2], p[3]});
    return (std::endian::native == std::endian::little) ? std::byteswap(v) : v;
}

std::array<char, 65536> buf{};
while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
    sha.update(std::as_bytes(std::span(buf).first(static_cast<std::size_t>(in.gcount()))));
}
```

**What improved:** Alignment-safe, strict-aliasing-safe, `constexpr`-capable, endianness-portable, and zero `reinterpret_cast`.

---

## 3. Calendar & Date Math: `gmtime` + `#ifdef` → `<chrono>` + `std::expected` (`date`)

### Before (Legacy C++)
`std::gmtime()` returns a pointer to a shared static `std::tm` (not thread-safe), while its safe replacements diverge by OS (`gmtime_r` on POSIX vs. `gmtime_s` with reversed arguments on Windows):

```cpp
std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &epoch);
#else
    gmtime_r(&epoch, &utc);
#endif
char out[128];
std::strftime(out, sizeof(out), "%Y-%m-%d %H:%M:%S", &utc);
```

### After (Modern C++26 — [`date/date.cpp`](../../date/date.cpp))
`<chrono>` calendar types provide pure value-semantics date math with compile-time unit safety and zero global state:

```cpp
const year_month_day ymd{year{y} / month{static_cast<unsigned>(m)} / day{static_cast<unsigned>(d)}};
if (!ymd.ok()) return std::unexpected(std::format("invalid calendar date '{}'", s));
const sys_seconds tp = sys_days{ymd} + hours{hh} + minutes{mm} + seconds{ss};

const auto dp = floor<days>(tp);
const year_month_day out_ymd{dp};
const weekday wd{dp};
const hh_mm_ss hms{tp - dp};
```

**What improved:** Thread-safe by design, validates leap years/invalid dates with `ymd.ok()`, eliminates `1900` and `0..11` month off-by-one bugs, and works identically on all four OS targets.

---

## 4. Dynamic Formatting: `snprintf` → `std::vformat` (`printf`)

### Before (Legacy C++)
Implementing runtime format strings meant forwarding to `std::snprintf` with fixed-size stack buffers, manual truncation retries, and format-specifier type-mismatch risks:

```cpp
char buf[1024];
int n = std::snprintf(buf, sizeof(buf), spec.c_str(), value); // wrong specifier = UB
if (n < 0 || static_cast<size_t>(n) >= sizeof(buf)) { /* reallocate and retry */ }
std::cout << buf;
```

### After (Modern C++26 — [`printf/printf.cpp`](../../printf/printf.cpp))
`std::vformat` + `std::make_format_args` handles arbitrary-length output cleanly and throws `std::format_error` instead of invoking undefined behavior:

```cpp
const std::string spec = build_std_spec(flags, width, prec, conv);
out += std::vformat(spec, std::make_format_args(val));
```

**What improved:** Zero fixed buffer limits, zero `printf`-style UB, and clean integration with `std::string` and `std::print`.

---

## 5. Filesystem Disk Usage: `statvfs` / `GetDiskFreeSpaceExW` → `std::filesystem::space` (`df`)

### Before (Legacy C++)
Querying free disk space required completely separate OS APIs, wide-string conversion on Windows, and manual block-size multiplication:

```cpp
#ifdef _WIN32
    ULARGE_INTEGER avail, total, free_bytes;
    GetDiskFreeSpaceExW(wpath.c_str(), &avail, &total, &free_bytes);
#else
    struct statvfs st{};
    statvfs(path.c_str(), &st);
    uint64_t total = static_cast<uint64_t>(st.f_blocks) * st.f_frsize;
    uint64_t avail = static_cast<uint64_t>(st.f_bavail) * st.f_frsize;
#endif
```

### After (Modern C++26 — [`df/df.cpp`](../../df/df.cpp))
Three standard lines — identical on Linux, macOS, Windows, and Haiku OS:

```cpp
std::error_code ec;
const fs::space_info sp = fs::space(path, ec);
if (ec) {
    std::println(stderr, "df: '{}': {}", path.string(), ec.message());
    continue;
}
std::println("{:>10} {:>10} {:>10} {:>4}%  {}", format_size(sp.capacity), ...);
```

**What improved:** Zero OS headers, zero `#ifdef`, zero exceptions on bad paths (`std::error_code`), and aligned tabular output in a single `std::println`.

---

## 6. Safe Number Parsing & Feature Detection: `stoull` / `#ifdef` → `std::from_chars` + `concept` (`factor` & `sleep`)

### Before (Legacy C++)
`std::stoull` and `std::stod` required constructing a heap `std::string` (from a `string_view`), depended on the global C locale, and reported errors via exceptions:

```cpp
try {
    size_t pos = 0;
    uint64_t n = std::stoull(std::string(token), &pos);
    if (pos != token.size()) return false;
} catch (const std::exception&) {
    return false;
}
```

### After (Modern C++26 — [`factor/factor.cpp`](../../factor/factor.cpp) & [`sleep/sleep.cpp`](../../sleep/sleep.cpp))
`std::from_chars` parses directly from a `std::string_view` with zero heap allocations, zero locale overhead, and zero exceptions — and when a standard library lacks floating-point `from_chars`, a C++20 `concept` replaces `#ifdef`:

```cpp
std::uint64_t n = 0;
auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), n);
if (ec != std::errc{} || ptr != token.data() + token.size()) {
    std::println(stderr, "factor: '{}' is not a valid positive integer", token);
    return false;
}
```

And in [`sleep/sleep.cpp`](../../sleep/sleep.cpp), compile-time capability detection replaces platform macros:

```cpp
template <typename T>
concept HasFloatFromChars = requires(const char* p, T& v) {
    std::from_chars(p, p, v, std::chars_format::general);
};
```

---

## Summary: What Disappeared Across All 66 Utilities

| Legacy Pattern | Modern C++26 Replacement | Count in `coreutils-cpp` |
| --- | --- | ---: |
| `#ifdef _WIN32` / `#ifdef __linux__` | `std::filesystem`, `<chrono>`, `<bit>`, `concept` | **0** |
| `reinterpret_cast<...>` | `std::as_bytes`, `std::bit_cast`, `std::byte` | **0** |
| `new` / `delete` / `malloc` / `fopen` | RAII (`std::vector`, `std::array`, `std::ifstream`) | **0** |
| `printf` / `snprintf` / `iostream` manipulators | `std::print`, `std::println`, `std::format`, `std::vformat` | **0** |
| `gmtime` / `gmtime_r` / `gmtime_s` | `std::chrono::year_month_day`, `hh_mm_ss` | **0** |
| `atoi` / `strtol` / `stoull` | `std::from_chars` | **0** *(except `strtod` fallback behind `HasFloatFromChars`)* |

Want to read the full source files side by side with syntax highlighting and Compiler Explorer links?
* **Interactive C++26 Book:** https://maidis.github.io/coreutils-cpp/
* **Full Field Report:** [I Built 66 UNIX Coreutils in Pure Standard C++26](pure-cpp26-coreutils-field-report.md)
