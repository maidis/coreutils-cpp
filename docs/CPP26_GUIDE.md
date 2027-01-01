# Learning Modern C++26 Through Core Utilities

Every `.cpp` file in `coreutils-cpp` is a **standalone, single-file textbook example** written exclusively in **ISO Standard C++26** — zero `#ifdef`, zero OS headers, zero external dependencies.

Compile and experiment with any single file directly — no CMake or build system required:

```bash
g++ -std=c++26 -O2 -Wall -Wextra -Wpedantic factor/factor.cpp -o factor
clang++ -std=c++26 -O2 -Wall -Wextra -Wpedantic sha256sum/sha256sum.cpp -o sha256sum
```

---

## 3-Level Learning Path

### Level 1 — Foundations (15–50 lines)
*Best starting point for `std::span`, `std::string_view`, `std::print`/`std::println`, `std::ranges`, and `std::filesystem`.*

| Utility | Lines | Key C++26 / STD Concepts |
| --- | ---: | --- |
| [true/true.cpp](../true/true.cpp) & [false/false.cpp](../false/false.cpp) | ~18 | Minimal `std::span` over `argv`, `std::println` |
| [yes/yes.cpp](../yes/yes.cpp) | ~26 | `std::views::drop`, buffered output loop |
| [pwd/pwd.cpp](../pwd/pwd.cpp) | ~25 | `std::filesystem::current_path`, `std::error_code` |
| [basename/basename.cpp](../basename/basename.cpp) & [dirname/dirname.cpp](../dirname/dirname.cpp) | ~45 | Zero-copy `std::string_view` slicing |
| [nproc/nproc.cpp](../nproc/nproc.cpp) | ~44 | `std::thread::hardware_concurrency`, `std::from_chars` |
| [link/link.cpp](../link/link.cpp) & [unlink/unlink.cpp](../unlink/unlink.cpp) | ~30 | `std::filesystem::create_hard_link`, `remove` |
| [mkdir/mkdir.cpp](../mkdir/mkdir.cpp) & [rmdir/rmdir.cpp](../rmdir/rmdir.cpp) | ~55 | `create_directories`, recursive cleanup without exceptions |
| [tac/tac.cpp](../tac/tac.cpp) | ~50 | `std::views::reverse` |

### Level 2 — Streams, Tables & Functional Error Handling (50–125 lines)
*Idiomatic streaming I/O, compile-time lookup tables, `constexpr` self-tests, concepts, and `std::expected`.*

| Utility | Lines | Key C++26 / STD Concepts |
| --- | ---: | --- |
| [sleep/sleep.cpp](../sleep/sleep.cpp) | ~88 | `concept` + dependent `if constexpr` for portable `std::from_chars`, `std::chrono::duration<double>` |
| [cksum/cksum.cpp](../cksum/cksum.cpp) | ~109 | `consteval` 256-entry CRC-32 LUT + `constexpr` engine + `static_assert` vectors |
| [sum/sum.cpp](../sum/sum.cpp) | ~109 | `constexpr` `std::rotr` (`<bit>`) + `static_assert` verification |
| [head/head.cpp](../head/head.cpp) & [tail/tail.cpp](../tail/tail.cpp) | ~125 | $O(K)$ `std::deque` sliding window & ring buffer, `std::expected` |
| [tsort/tsort.cpp](../tsort/tsort.cpp) | ~90 | Kahn's topological sort with `std::queue` & cycle detection |
| [comm/comm.cpp](../comm/comm.cpp) | ~100 | Classic two-pointer sorted merge diff |
| [base64/base64.cpp](../base64/base64.cpp) & [base32/base32.cpp](../base32/base32.cpp) | ~140 | `consteval` decode LUT, `constexpr` `std::string` & `std::expected` self-tests, `.transform`/`.or_else` |
| [shuf/shuf.cpp](../shuf/shuf.cpp) & [mktemp/mktemp.cpp](../mktemp/mktemp.cpp) | ~95 | `<random>` (`random_device`, `mt19937_64`), `std::ranges::shuffle`, `temp_directory_path` |

### Level 3 — Deep Algorithms, Parsers & Cryptography (125–245 lines)
*Complete, self-contained classic algorithms expressed in clean, zero-dependency C++26.*

| Utility | Lines | Algorithm & Complexity | Key C++26 / STD Concepts |
| --- | ---: | --- | --- |
| [factor/factor.cpp](../factor/factor.cpp) | ~161 | Deterministic 64-bit Miller-Rabin + Pollard's rho ($O(n^{1/4})$) | `constexpr` primality with `static_assert` proof of Mersenne $M_{61}$, `std::gcd` |
| [fmt/fmt.cpp](../fmt/fmt.cpp) | ~125 | Knuth-Plass DP optimal paragraph breaking ($O(N \cdot W)$) | `std::vector` DP table, `std::from_chars` |
| [md5sum/md5sum.cpp](../md5sum/md5sum.cpp) | ~187 | RFC 1321 streaming MD5 ($O(N)$) | `constexpr` MD5 + `static_assert` vectors, `std::bit_cast`, `std::byteswap`, `std::rotl` |
| [sha256sum/sha256sum.cpp](../sha256sum/sha256sum.cpp) | ~186 | FIPS 180-4 streaming SHA-256 ($O(N)$) | `constexpr` SHA-256 + `static_assert` vectors, `std::bit_cast`, `std::byteswap`, `std::rotr` |
| [b2sum/b2sum.cpp](../b2sum/b2sum.cpp) | ~228 | RFC 7693 streaming BLAKE2b ($O(N)$) | `constexpr` BLAKE2b + `static_assert` vectors, `std::rotr`, `std::bit_cast`, `std::byteswap` |
| [csplit/csplit.cpp](../csplit/csplit.cpp) | ~211 | Regex/context file splitter ($O(N \cdot P)$) | `std::regex`, dynamic `std::format` names, `std::expected` |
| [pr/pr.cpp](../pr/pr.cpp) | ~158 | Multi-column text paginator ($O(N)$) | `<chrono>` UTC headers, `std::format` column alignment |
| [date/date.cpp](../date/date.cpp) | ~144 | ISO-8601 & Unix epoch UTC calendar engine ($O(1)$) | `<chrono>` (`sys_days`, `year_month_day`, `weekday`, `hh_mm_ss`), monadic `std::expected` |
| [printf/printf.cpp](../printf/printf.cpp) | ~242 | POSIX format string interpreter | Pure `std::vformat` + `std::make_format_args` (zero `snprintf`!) |
| [expr/expr.cpp](../expr/expr.cpp) & [test/test.cpp](../test/test.cpp) | ~160–210 | Recursive-descent expression parsers ($O(N)$) | `std::expected`, `std::regex`, `std::filesystem` |
| [cut/cut.cpp](../cut/cut.cpp) | ~212 | Interval merging & range complement ($O(R \log R + N)$) | `std::ranges::sort`, `std::expected` |
| [sort/sort.cpp](../sort/sort.cpp) | ~204 | Multi-mode comparator (numeric, human, version, key field) ($O(N \log N)$) | `std::ranges::sort`, `std::ranges::stable_sort` |
| [ls/ls.cpp](../ls/ls.cpp) | ~232 | Directory listing & metadata formatter ($O(N \log N)$) | Full `std::filesystem` tour + `<chrono>` + `std::format` |

---

## C++20 / C++23 / C++26 Feature Index

| Feature | Where to Read It |
| --- | --- |
| **`std::print` & `std::println`** | Used across all 66 utilities (e.g., [true.cpp](../true/true.cpp), [ls.cpp](../ls/ls.cpp), [df.cpp](../df/df.cpp)) |
| **C++26 `P2497R0` (`std::from_chars_result::operator bool()`)** | All 29 numeric-parsing utilities (e.g., [date.cpp](../date/date.cpp), [factor.cpp](../factor/factor.cpp), [seq.cpp](../seq/seq.cpp), [head.cpp](../head/head.cpp), [shuf.cpp](../shuf/shuf.cpp)) |
| **`std::as_bytes` & `std::span<const std::byte>` (zero `reinterpret_cast`)** | [md5sum.cpp](../md5sum/md5sum.cpp), [sha256sum.cpp](../sha256sum/sha256sum.cpp), [b2sum.cpp](../b2sum/b2sum.cpp) |
| **`std::vformat` & `std::make_format_args`** | [printf/printf.cpp](../printf/printf.cpp) (runtime POSIX format translation without `snprintf`) |
| **`constexpr` algorithms + `static_assert` self-tests** | [cksum.cpp](../cksum/cksum.cpp), [sum.cpp](../sum/sum.cpp), [base64.cpp](../base64/base64.cpp), [base32.cpp](../base32/base32.cpp), [md5sum.cpp](../md5sum/md5sum.cpp), [sha256sum.cpp](../sha256sum/sha256sum.cpp), [b2sum.cpp](../b2sum/b2sum.cpp), [factor.cpp](../factor/factor.cpp), [basename.cpp](../basename/basename.cpp), [dirname.cpp](../dirname/dirname.cpp), [pathchk.cpp](../pathchk/pathchk.cpp) |
| **Monadic `std::expected` (`.transform` / `.or_else`)** | [date.cpp](../date/date.cpp), [base64.cpp](../base64/base64.cpp), [base32.cpp](../base32/base32.cpp) |
| **`consteval` compile-time tables** | [cksum.cpp](../cksum/cksum.cpp), [base64.cpp](../base64/base64.cpp), [base32.cpp](../base32/base32.cpp) |
| **`<bit>` (`std::rotl`, `std::rotr`, `std::bit_cast`, `std::byteswap`, `std::endian`)** | [sum.cpp](../sum/sum.cpp), [md5sum.cpp](../md5sum/md5sum.cpp), [sha256sum.cpp](../sha256sum/sha256sum.cpp), [b2sum.cpp](../b2sum/b2sum.cpp) |
| **`std::chrono` calendar types** | [date.cpp](../date/date.cpp), [ls.cpp](../ls/ls.cpp), [stat.cpp](../stat/stat.cpp), [sleep.cpp](../sleep/sleep.cpp) |
| **`std::filesystem` (full tour)** | [df.cpp](../df/df.cpp), [ls.cpp](../ls/ls.cpp), [chmod.cpp](../chmod/chmod.cpp), [cp.cpp](../cp/cp.cpp), [mv.cpp](../mv/mv.cpp), [realpath.cpp](../realpath/realpath.cpp), [truncate.cpp](../truncate/truncate.cpp), [mktemp.cpp](../mktemp/mktemp.cpp) |
| **`std::ranges` & views** | [yes.cpp](../yes/yes.cpp), [tac.cpp](../tac/tac.cpp), [sort.cpp](../sort/sort.cpp), [uniq.cpp](../uniq/uniq.cpp), [shuf.cpp](../shuf/shuf.cpp), [pathchk.cpp](../pathchk/pathchk.cpp) |
| **Concepts & dependent `if constexpr`** | [sleep.cpp](../sleep/sleep.cpp) (`HasFloatFromChars`) |
| **`std::from_chars`** | [seq.cpp](../seq/seq.cpp), [factor.cpp](../factor/factor.cpp), [head.cpp](../head/head.cpp), [tail.cpp](../tail/tail.cpp), [cut.cpp](../cut/cut.cpp), [date.cpp](../date/date.cpp) |
| **`std::span` & `std::string_view`** | Zero-copy `argv` & text slicing in every utility |

---

## C++26 Features: Used Today vs. Awaiting Cross-Stdlib Convergence

Because every utility compiles identically under **GCC 15/16 (`libstdc++`)**, **Apple Clang (`libc++`)**, **MSVC STL**, and **Haiku GCC 15.3**, we adopt a C++26 feature as soon as all 4 target toolchains support it, and explicitly track features that are currently split across standard libraries:

| C++26 Proposal / Feature | GCC (`libstdc++`) | Apple Clang (`libc++`) | MSVC STL | Status in `coreutils-cpp` |
| --- | :---: | :---: | :---: | --- |
| [**P2497R0**](https://wg21.link/p2497) (`std::from_chars_result::operator bool()`) | GCC 14+ | LLVM 18+ | 19.39+ | **Adopted everywhere** (all 29 parsing utilities — zero `.ec != std::errc{}` boilerplate) |
| **`std::as_bytes` / `std::span<const std::byte>`** | Yes | Yes | Yes | **Adopted everywhere** (0 `reinterpret_cast` across all 66 files, enforced in CI) |
| [**P2591R5**](https://wg21.link/p2591) (`std::string + std::string_view`) | GCC 14+ | LLVM 19+ | 19.40+ | **Available** on all 4 targets |
| [**P2169R4**](https://wg21.link/p2169) (Placeholder `_` for unused bindings) | GCC 14+ | LLVM 18+ | 19.39+ | **Available** on all 4 targets |
| [**P2918R2**](https://wg21.link/p2918) (`std::runtime_format` for `std::format`) | Pending | LLVM 18+ | 19.40+ | **Waiting for `libstdc++`** — would simplify `printf/printf.cpp` |
| [**P0543R3**](https://wg21.link/p0543) (Saturation arithmetic: `std::add_sat`, `std::mul_sat`) | Pending | LLVM 18+ | 19.41+ | **Waiting for `libstdc++`** — `expr/expr.cpp` uses `constexpr` checked arithmetic (which also reports overflow errors as POSIX requires) |
| [**P0843R14**](https://wg21.link/p0843) (`std::inplace_vector`) | GCC 15+ | Pending | Pending | **Waiting for `libc++` & MSVC** — ideal for fixed-capacity buffers without heap allocation |
| [**P3168R2**](https://wg21.link/p3168) (`std::optional` as a 0-or-1 range) | GCC 15+ | Pending | Pending | **Waiting for `libc++` & MSVC** — enables clean range pipelines over optional operands |
| [**P1383R2**](https://wg21.link/p1383) (More `constexpr <cmath>`) | Partial | Pending | Pending | **Waiting for cross-stdlib parity** — would unlock `constexpr` tests in `seq`, `numfmt`, `sleep` |
| [**P2900R14**](https://wg21.link/p2900) (Contracts: `pre` / `post` / `contract_assert`) | Experimental | Pending | Pending | **Waiting for compiler rollout** — future precondition checks on core algorithmic helpers |

---

## Looking Ahead: C++23/26 `import std;`

Today each utility includes only the standard headers it needs so that `g++ -std=c++26 file.cpp` works everywhere out of the box without prebuilding BMI module caches. Once `import std;` ships enabled-by-default across GCC, Clang, and MSVC toolchains, every utility's `#include` block collapses to a single line:

```cpp
import std;

int main(int argc, char* argv[]) {
    const std::span args(argv, static_cast<std::size_t>(argc));
    const std::string line = (args.size() > 1)
        ? std::ranges::to<std::string>(args | std::views::drop(1) | std::views::join_with(' '))
        : "y";
    while (std::cout.good()) std::println("{}", line);
}
```

You can already experiment with `import std;` on modern toolchains (e.g., MSVC `/std:c++latest`, Clang `libc++` with `std.cppm`, or GCC 15+ with `-fmodules`).
