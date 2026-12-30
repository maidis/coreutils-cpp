# Modern C++26 & Systems Programming Guide (`coreutils-cpp`)

`coreutils-cpp` is designed not only as a drop-in cross-platform replacement for all **107 GNU Core Utilities 9.x**, but also as a clean, readable **educational reference** for Modern C++26 and systems programming across Linux, macOS, and Windows.

---

## 1. Architecture Overview

Every utility links against a single modular static library (`coreutils_common`) with **zero mandatory third-party dependencies**:

| Module | Files | Key Responsibility |
| --- | --- | --- |
| **CLI Parser** | `include/coreutils/args.hpp`, `src/coreutils/args.cpp` | Declarative GNU `getopt_long`-compatible parser (short clusters, `--opt=val`, unambiguous abbreviations, `--` end-of-options, `stop_at_first_operand`). |
| **Buffered I/O** | `include/coreutils/io.hpp`, `src/coreutils/io.cpp` | RAII `UniqueFile` (`std::unique_ptr<std::FILE, FileCloser>`), 64 KiB streaming I/O, `read_record` for arbitrary delimiters (`\n` / `\0`), Windows binary mode setup. |
| **Parsing** | `include/coreutils/parse.hpp`, `src/coreutils/parse.cpp` | Locale-independent `std::from_chars` integer/float parsing, GNU size suffixes (`K`, `KiB`, `kB`), `chmod` symbolic/octal parser, `<chrono>` ISO-8601 date parser. |
| **Platform HAL** | `platform_common.cpp`, `platform_posix.cpp`, `platform_win32.cpp` | Clean OS separation: `stat_file`, permissions, ownership, links, symlinks, FIFOs, `fast_copy_file` (`clonefile` / `copy_file_range` / `CopyFileExW`), `sync`, process/signal APIs, `COREUTILS_TEST_SANDBOX=1` failsafes. |
| **Unicode** | `include/coreutils/unicode.hpp`, `src/coreutils/unicode.cpp` | UTF-8 decoder & East Asian / Emoji / Combining-Mark terminal display width (`codepoint_width`, `utf8_display_width`). |
| **Cryptography & Checksums** | `include/coreutils/hash.hpp`, `src/coreutils/hash.cpp`, `include/coreutils/digest_cli.hpp` | Pure C++26 MD5, SHA-1, SHA-224, SHA-256, SHA-384, SHA-512, BLAKE2b (RFC 7693), POSIX CRC-32, BSD/SysV `sum`, and shared GNU checksum CLI engine. |
| **Arbitrary Precision** | `include/coreutils/bigint.hpp` | Optional `Boost.Multiprecision` (`cpp_int`) with seamless pure C++26 `BigInt` fallback for `expr`, `factor`, and `test`. |
| **Multicall Dispatch** | `src/coreutils/multicall_main.cpp` | Compile-time sorted `constexpr` table with `std::ranges::lower_bound` $O(\log N)$ dispatch across all 107 utilities + `[`. |

---

## 2. Where to Learn Modern C++26 Features in This Codebase

| C++20/23/26 Feature | Where to Read It | Why It Was Used |
| --- | --- | --- |
| **`std::expected<T, E>`** | `args.hpp`, `io.hpp`, `parse.hpp`, `platform.hpp`, `cp/cp.cpp` | Zero-overhead, explicit error propagation without exceptions on hot paths. |
| **`std::print` / `std::println` / `std::format`** | All 107 utilities (`ls`, `df`, `stat`, `printf`, `numfmt`, `od`) | Type-safe, fast formatting replacing error-prone `printf` / verbose `iostream` manipulators. |
| **`std::span` & `std::string_view`** | `io.hpp`, `hash.cpp`, `sort/sort.cpp`, `cut/cut.cpp`, `tr/tr.cpp` | Non-owning contiguous views eliminating unnecessary copies and heap allocations. |
| **Concepts & `if constexpr`** | `include/coreutils/bigint.hpp`, `src/coreutils/parse.cpp`, `sort/sort.cpp` | Compile-time feature detection (`HasFloatFromChars`), constrained integral constructors, zero-overhead fallbacks. |
| **`std::ranges` algorithms** | `sort/sort.cpp`, `uniq/uniq.cpp`, `comm/comm.cpp`, `multicall_main.cpp` | Expressive, bounds-safe sorting, searching (`ranges::lower_bound`), and filtering. |
| **`std::bit` (`std::rotl`, `std::rotr`, `std::byteswap`)** | `src/coreutils/hash.cpp` | Portable single-instruction bit rotations in MD5, SHA-1, SHA-256, SHA-512, and BLAKE2b. |
| **`std::chrono` (`sys_days`, `year_month_day`)** | `src/coreutils/parse.cpp`, `date/date.cpp`, `sleep/sleep.cpp`, `touch/touch.cpp` | Type-safe calendar arithmetic and monotonic durations without manual leap-year tables. |
| **`std::jthread`** | `sort/sort.cpp` (`--parallel=N`), `timeout/timeout.cpp` | RAII threads that automatically join on scope exit for parallel merge sort. |
| **`std::from_chars`** | `src/coreutils/parse.cpp`, `sort/sort.cpp`, `seq/seq.cpp` | Fast, allocation-free, locale-independent numeric parsing. |
| **`constexpr` tables & lookup** | `src/coreutils/hash.cpp` (CRC-32, SHA constants), `src/coreutils/multicall_main.cpp`, `basenc/basenc.cpp` | Compile-time precomputation with zero runtime initialization cost. |

---

## 3. Classic Computer Science Algorithms by Utility

| Algorithm / Data Structure | Utility | Highlights |
| --- | --- | --- |
| **Pollard's Rho + Deterministic Miller-Rabin** | `factor/factor.cpp` | Exact 64-bit factorization in microseconds plus arbitrary-precision `BigInt` factorization. |
| **Kahn's Topological Sort + Cycle Detection** | `tsort/tsort.cpp` | Directed graph adjacency lists, in-degree tracking, deterministic cycle breaking. |
| **Knuth-Plass-style Dynamic Programming Line Breaking** | `fmt/fmt.cpp` | Minimum-cost paragraph formatting matching GNU `fmt` cost heuristics. |
| **External K-Way Merge Sort + Parallel Merge Sort** | `sort/sort.cpp` | Multi-threaded `std::jthread` merge sort (`--parallel=N`), min-heap K-way merge (`-m`), temp-file spillover (`-S`), `filevercmp` version sorting (`-V`). |
| **Reservoir Sampling & Fisher-Yates Shuffle** | `shuf/shuf.cpp` | $O(k)$ memory streaming reservoir sampling (`-n`) and unbiased Fisher-Yates permutation. |
| **Recursive-Descent Expression Parsers** | `expr/expr.cpp`, `test/test.cpp` | POSIX precedence grammars (`\|`, `&`, comparisons, arithmetic, regex `:` in `expr`; `-a`/`-o`/`!`/`()` and file/int/string tests in `test` & `[`). |
| **Cryptographic Compression Functions (Merkle-Damgård & HAIFA)** | `src/coreutils/hash.cpp` | Pure C++26 MD5 (RFC 1321), SHA-1 (FIPS 180-4), SHA-224/256/384/512, and BLAKE2b (RFC 7693). |
| **Two-Pointer Merge Join & Diff** | `join/join.cpp`, `comm/comm.cpp` | Streaming $O(N + M)$ sorted file join with Cartesian group expansion and 3-column set diff. |
| **Ring Buffer & Backward Seek** | `tail/tail.cpp` | $O(1)$-seek backward chunk scanning on regular files + circular line buffer for non-seekable pipes. |
| **OS Zero-Copy File Cloning** | `src/coreutils/platform_posix.cpp`, `platform_win32.cpp`, `cp/cp.cpp` | APFS CoW `clonefile()` on macOS, kernel `copy_file_range()` on Linux, `CopyFileExW()` on Windows. |
| **Incremental UTF-8 State Machine & East Asian Width** | `src/coreutils/unicode.cpp`, `wc/wc.cpp`, `fold/fold.cpp` | Cross-buffer-boundary UTF-8 decoding and terminal column width accounting for CJK/Emoji/combining marks. |

---

## 4. Safety & Testing Architecture

Because Core Utilities include privileged and destructive tools (`rm`, `shred`, `dd`, `chmod`, `chown`, `chroot`, `kill`, `mknod`, `hostname`, `sync`), the test suite uses a **6-layer defense-in-depth sandbox**:

1. **Root / Administrator refusal** (cannot run locally as root/Admin).
2. **macOS Seatbelt kernel sandbox** (`sandbox-exec`: denies all writes outside the temp jail, denies outbound signals, denies network).
3. **POSIX `setrlimit` & process-group isolation** (`RLIMIT_FSIZE=32 MiB`, `RLIMIT_CPU=15 s`, `RLIMIT_CORE=0`, `os.setsid()` + `os.killpg()`).
4. **Canonical Path Jail** (`resolve()` verification before every path operation).
5. **Minimal sanitized environment** with `COREUTILS_TEST_SANDBOX=1`.
6. **Compiled-in library failsafes** in `platform_posix.cpp` / `platform_win32.cpp` blocking `sethostname`, `chroot`, `kill(-1/0/1)`, `mknod`, and `sync` when `COREUTILS_TEST_SANDBOX=1`.
