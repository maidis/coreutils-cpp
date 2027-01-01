# I Built 66 UNIX Coreutils in Pure Standard C++26 — Where `std` Shines and Where It Still Hurts

*A real-world field report from writing 66 standalone, single-file UNIX utilities with **0 `#ifdef`**, **0 OS headers**, **0 external dependencies**, and **0 `reinterpret_cast`** — compiled identically on Linux, macOS, Windows, and Haiku OS.*

* **Repository:** https://github.com/maidis/coreutils-cpp
* **Interactive C++26 Book:** https://maidis.github.io/coreutils-cpp/

---

## The Experiment

Most C++ utility projects either wrap POSIX/Win32 syscalls behind `#ifdef _WIN32` layers or pull in Boost, OpenSSL, and third-party CLI frameworks. I wanted to ask a different question:

> **How far can you get building classic UNIX Core Utilities using *exclusively* the ISO C++26 Standard Library — with zero preprocessor conditionals, zero OS headers, zero external libraries, and zero shared framework boilerplate?**

To keep the experiment honest and readable like a textbook, every utility had to obey five strict rules enforced in CI:

1. **One utility = one self-contained `.cpp` file** (14–284 lines, average ~128 lines) that compiles directly without CMake:
   ```bash
   g++ -std=c++26 -O2 -Wall -Wextra -Wpedantic -Werror sha256sum/sha256sum.cpp -o sha256sum
   ```
2. **Zero `#if` / `#ifdef` / `#ifndef` / `#pragma`** anywhere in `*/*.cpp`.
3. **Zero OS headers** (`<unistd.h>`, `<windows.h>`, `<sys/*>`, `<fcntl.h>`, `<dirent.h>`, etc.).
4. **Zero external dependencies** (no Boost, no OpenSSL, no `{fmt}`, no PCRE2).
5. **Zero `reinterpret_cast`** and zero manual `new`/`delete`/`malloc`/`free`/`fopen`.

Today, **66 of 107 GNU Coreutils** (~62% of the suite, 8,451 lines total) live under these rules, backed by **43 compile-time `static_assert` self-tests**, **427 automated tests**, **AddressSanitizer + UndefinedBehaviorSanitizer**, and CI builds across **4 operating systems**:

* **Linux** (`ubuntu-24.04`, GCC 15 `-std=c++26 -Werror`)
* **macOS** (`macos-15`, Apple Clang)
* **Windows** (`windows-2025`, MSVC `/std:c++latest`)
* **Haiku OS** (`x86_64`, cross-compiled with GCC 15.3 — zero source edits!)

Here is an honest field report of what worked wonderfully, what broke across standard libraries, and where ISO C++ still hits hard walls.

---

## 1. Where the C++ Standard Library Genuinely Shines

### Compile-Time Verified Algorithms (`consteval` + `constexpr` + `static_assert`)

The biggest delight of Modern C++ in systems utilities is moving algorithm verification *into compilation itself*. Across `cksum`, `sum`, `md5sum`, `sha256sum`, `b2sum`, `base64`, `base32`, `factor`, `basename`, `dirname`, `pathchk`, and `expr`, the core algorithms execute at compile time:

```cpp
// Verified by the compiler before the binary is even linked (sha256sum/sha256sum.cpp):
static_assert(sha256_of("")    == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
static_assert(sha256_of("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
```

In [`factor/factor.cpp`](../../factor/factor.cpp), our deterministic 64-bit Miller-Rabin primality test proves at compile time that `561` (the smallest Carmichael number) is composite and that the Mersenne prime $M_{61} = 2^{61} - 1$ is prime — using completely portable 64-bit modular multiplication (no `__int128`, no `#ifdef`).

In [`expr/expr.cpp`](../../expr/expr.cpp), signed 64-bit overflow edge cases (`INT64_MAX + 1`, `INT64_MIN / -1`, `INT64_MIN * -1`) are checked by `constexpr` `std::expected` helpers and locked down with `static_assert`.

### Portable Binary & Endianness Code with Zero `reinterpret_cast`

Historically, writing MD5, SHA-256, or BLAKE2b in C++ meant `reinterpret_cast<const uint8_t*>` and platform endianness macros. With C++20/23 `<bit>` and `std::as_bytes`, the entire cryptographic load path becomes portable, `constexpr`, and cast-free:

```cpp
constexpr std::uint32_t load_be32(const std::byte* p) noexcept {
    const auto v = std::bit_cast<std::uint32_t>(std::array{p[0], p[1], p[2], p[3]});
    return (std::endian::native == std::endian::little) ? std::byteswap(v) : v;
}

// Streaming from std::istream with zero reinterpret_cast:
std::array<char, 65536> buf{};
while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount() > 0) {
    sha.update(std::as_bytes(std::span(buf).first(static_cast<std::size_t>(in.gcount()))));
}
```

Our CI purity gate now enforces `! grep -rnE '\breinterpret_cast\s*<' */*.cpp` across all 66 files.

### `std::filesystem` Covers 23 Utilities Without One `#ifdef`

`df`, `du`, `ls`, `stat`, `chmod`, `cp`, `mv`, `rm`, `rmdir`, `mkdir`, `ln`, `link`, `unlink`, `readlink`, `realpath`, `touch`, `truncate`, `mktemp`, `test`, `pwd`, `basename`, `dirname`, and `pathchk` all run from identical source on Linux, macOS, Windows, and Haiku.

Seeing [`df/df.cpp`](../../df/df.cpp) report filesystem capacity and usage in 78 lines via `std::filesystem::space(path, ec)` — with neither `statvfs` nor `GetDiskFreeSpaceExW` — is one of the strongest demonstrations of how far the standard library has come.

### Pure `std::chrono` Calendar Math & Pure `std::vformat`

* [`date/date.cpp`](../../date/date.cpp) parses ISO-8601 dates and Unix epochs and formats UTC output using `sys_days`, `year_month_day`, `weekday`, and `hh_mm_ss` — completely thread-safe, avoiding both `std::gmtime` (static buffer) and the `gmtime_r` / `gmtime_s` platform split.
* [`printf/printf.cpp`](../../printf/printf.cpp) translates POSIX format strings into `std::format` specs and dispatches via `std::vformat` + `std::make_format_args` — zero `snprintf`.

### Performance: Pure Scalar `std` Is Fast (Once You Fix I/O Mistakes)

With zero SIMD intrinsics, zero assembly, and zero `mmap`, idiomatic C++26 hits real throughput on macOS (Apple Silicon, `-O2`):

| Utility | Workload | `coreutils-cpp` | Throughput |
| --- | --- | ---: | ---: |
| `tr` | 16 MiB lowercase → uppercase | **23.9 ms** | **670 MiB/s** |
| `cut` | 10.6 MiB CSV field extraction | **22.3 ms** | **476 MiB/s** |
| `base64` | 12 MiB binary encode | **32.5 ms** | **369 MiB/s** |
| `sha256sum` | 16 MiB binary hash (pure scalar) | **82.8 ms** | **193 MiB/s** |
| `wc` | 10.5 MiB line/word/byte count | **49.8 ms** | **211 MiB/s** |

Two sharp performance lessons came straight out of benchmarking ([docs/PERFORMANCE.md](../PERFORMANCE.md)):

1. **Never call `std::print` per character.** Early `expand` and `unexpand` emitted characters with `std::print(" ")` inside inner loops — buffering into a `std::string` per line sped them up by **99×** and **80×**.
2. **Never use `std::istreambuf_iterator<char>` for bulk reads.** Switching `base64`, `base32`, `head`, `tail`, and `tac` to 64 KiB `std::array<char, 65536>` chunks delivered **3×–16×** speedups and $O(1)$ streaming memory.

---

## 2. The Cross-Stdlib C++26 Reality Check

Compiling the exact same source under `-std=c++26` across GCC (`libstdc++`), Apple Clang (`libc++`), and MSVC (`MSVC STL`) revealed an uncomfortable truth: **C++26 library support is currently fragmented across the three major standard libraries.**

Every single entry in this table was hit live during development or CI:

| Feature / Paper | GCC 15/16 (`libstdc++`) | Apple Clang (`libc++`) | MSVC STL (`windows-2025`) | What Happened in CI |
| --- | :---: | :---: | :---: | --- |
| `std::from_chars(double)` (C++17!) | Yes | **Missing in Xcode 16.4** | Yes | Broke macOS CI (`call to deleted function`). Solved without `#ifdef` via a `HasFloatFromChars` concept + dependent `if constexpr` inside a function template. |
| **P2497R0** (`from_chars_result::operator bool()`) | GCC 14+ | LLVM 18+ | **Pending** | Passed Linux & macOS cleanly; failed Windows CI (`error C2678: binary '!'`). Reverted to portable `ec == std::errc{}`. |
| **P2918R2** (`std::runtime_format`) | **Pending** | LLVM 18+ | 19.40+ | Could simplify `printf/printf.cpp`, blocked on `libstdc++`. |
| **P0543R3** (`std::add_sat` / `std::mul_sat`) | **Pending** | LLVM 18+ | 19.41+ | Blocked on `libstdc++`. |
| **P0843R14** (`std::inplace_vector`) | GCC 15+ | **Pending** | **Pending** | Blocked on `libc++` & MSVC STL. |
| **P3168R2** (`std::optional` as a range) | GCC 15+ | **Pending** | **Pending** | Blocked on `libc++` & MSVC STL. |

The `HasFloatFromChars` trick is worth highlighting because it replaces `#ifdef __APPLE__` with standard C++20 concepts:

```cpp
template <typename T>
concept HasFloatFromChars = requires(const char* p, T& v) {
    std::from_chars(p, p, v, std::chars_format::general);
};

template <std::floating_point T>
bool parse_float(std::string_view s, T& value) {
    if constexpr (HasFloatFromChars<T>) {
        auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value, std::chars_format::general);
        return ec == std::errc{} && ptr == s.data() + s.size();
    } else {
        const std::string tmp(s);
        char* end = nullptr;
        value = static_cast<T>(std::strtod(tmp.c_str(), &end));
        return !tmp.empty() && end == tmp.c_str() + tmp.size();
    }
}
```

Making `parse_float` a function template ensures the discarded `if constexpr` branch is dependent and never instantiated on standard libraries that lack floating-point `from_chars`.

---

## 3. Where ISO C++ Still Hurts

Even in 2026/2027, hitting the boundary of `std` exposes clear gaps:

1. **No standard way to put `std::cin` / `std::cout` into binary mode.**
   File operands opened with `std::ios::binary` are byte-exact everywhere, but pre-opened standard streams on Windows translate `\n` to `\r\n` on pipes — and switching them requires `<io.h>` + `_setmode(_fileno(stdout), _O_BINARY)`. There is still no ISO C++ API for this.
2. **No `std::process` or `std::environment`.**
   `env`, `printenv`, `timeout`, `kill`, `nice`, `nohup`, and `stdbuf` are impossible without OS APIs (tracked by WG21 [P1750](https://wg21.link/p1750), [P1275](https://wg21.link/p1275), [P3474](https://wg21.link/p3474)).
3. **No Unicode display width / grapheme clustering & aging `std::regex`.**
   `wc -L`, `fold`, `cut -c`, and `sort` can count UTF-8 code points cleanly, but true Unicode grapheme clusters, East Asian display width, and locale collation await SG16 work in C++29+.
4. **No standard TTY / terminal query (`isatty`, `termios`).**
   Tools like `ls` (auto color / multi-column on TTY vs single-column on pipes), `stty`, and `tty` cannot even ask *"is `stdout` connected to a terminal?"* in pure ISO C++.
5. **No `import std;` out of the box yet across all 4 toolchains.**
   Every utility still carries 8–14 `#include <...>` lines so `g++ -std=c++26 file.cpp` works with zero build-system setup. Once `import std;` ships enabled-by-default across GCC, Clang, and MSVC, every file's header block will collapse to one line.

Altogether, **41 utilities** (process control, users/groups, kernel/TTY info, SELinux, `fsync`/`mkfifo`, and hash aliases) were intentionally deferred rather than smuggling in `#ifdef` hacks.

---

## 4. What Surprised Me Most

* **Porting to Haiku OS required literally zero source changes.** Once a GCC 15.3 cross-toolchain was built against Haiku's `x86_64` sysroot, all 66 utilities compiled on the first pass — proof that pure `std` portability is real, not theoretical.
* **Constraint breeds clarity.** Refusing to build a shared `libcoreutils` framework forced every file to stay small (average ~128 lines) and readable top-to-bottom. You can paste almost any file into Compiler Explorer and watch `static_assert` run live.
* **Honesty beats hype.** Most idioms in the repo come from C++17 (`std::filesystem`, `std::from_chars`), C++20 (`std::ranges`, `std::format`, `consteval`, `<chrono>`, `concept`, `std::as_bytes`), and C++23 (`std::print`, `std::expected`, `std::byteswap`), compiled strictly under C++26 while tracking cross-stdlib convergence for C++26/29 additions.

---

## Try It Yourself

Browse all 66 utilities with syntax highlighting, C++26 feature filters, and one-click Compiler Explorer links in the interactive book:

* **Interactive Book:** https://maidis.github.io/coreutils-cpp/
* **Source & C++26 Learning Guide:** https://github.com/maidis/coreutils-cpp
* **Companion Post:** [Legacy C++ vs. Modern C++26: 6 Real-World Transformations](legacy-cpp-vs-modern-cpp26.md)
