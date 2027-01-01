# Architectural Design Decisions (`coreutils-cpp`)

This document explains *why* `coreutils-cpp` is structured the way it is — and why certain features are deliberately omitted.

---

## ADR-001: One Utility = One Self-Contained `.cpp` File (No Shared Library)

* **Decision:** Every utility lives in `<util>/<util>.cpp` with zero shared `include/` or `src/` files.
* **Why:**
  * Readers learning Modern C++26 can open *any* file on GitHub (or paste it into Compiler Explorer) and read the entire working program without jumping across 10 abstraction headers.
  * Any utility compiles with a single compiler invocation (`g++ -std=c++26 wc/wc.cpp -o wc`) — no CMake or package manager required.
  * Small code duplication (such as a 10-line CLI loop) is an intentional trade-off for **total self-containment**.

## ADR-002: Zero `#ifdef`, Zero OS Headers, Zero External Dependencies

* **Decision:** All 66 utilities use *exclusively* ISO C++26 standard headers. CI enforces zero preprocessor conditionals (`#if`, `#ifdef`, `#ifndef`, `#pragma`) and zero OS/third-party includes.
* **Why:**
  * Cross-platform portability via `#ifdef _WIN32` teaches platform quirks, not Modern C++.
  * When a standard feature varies slightly across standard libraries (e.g., floating-point `std::from_chars` on older `libc++`), we solve it in **pure C++** with `concept` + dependent `if constexpr` (see [sleep/sleep.cpp](../sleep/sleep.cpp)) rather than preprocessor macros.
  * The same unmodified source code compiles cleanly on **Linux (GCC 15)**, **macOS (Apple Clang)**, **Windows (MSVC)**, and **Haiku OS (GCC 15.3 cross-compiled)**.

## ADR-003: Stopping at the Boundary of the C++26 Standard Library

* **Decision:** 41 GNU Coreutils tools that require OS syscalls or kernel subsystems (`chown`, `kill`, `stty`, `who`, `uname`, `tty`, `chroot`, `mknod`, `chcon`, `timeout`, `env`, etc.) are intentionally deferred rather than emulated via POSIX/Win32 wrappers.
* **Why:**
  * This project measures and showcases what the **ISO C++ Standard Library itself** can cleanly express today.
  * As future ISO C++ standards (C++29+) standardize `std::process` ([P1750](https://wg21.link/p1750)), `std::environment` ([P1275](https://wg21.link/p1275)/[P3474](https://wg21.link/p3474)), or networking on `std::execution`, deferred utilities can be implemented cleanly without OS hacks.
  * For engineers who need those 41 tools in C++ *today*, [README.md](../README.md) documents Boost-first and ecosystem library alternatives alongside the WG21 standardization roadmap.
  * *(The earlier 107-utility OS-abstraction experiment remains preserved at git tag [`v2.1.0`](https://github.com/maidis/coreutils-cpp/tree/v2.1.0).)*

## ADR-004: Compile-Time Self-Verification (`consteval` + `constexpr` + `static_assert`)

* **Decision:** Pure algorithmic cores (CRC-32, BSD/SysV checksum, Base64, Base32, MD5, SHA-256, BLAKE2b, Miller-Rabin primality, `basename`, `dirname`, `pathchk`) are implemented as `constexpr` and verified at compile time with `static_assert` against official RFC/FIPS/POSIX test vectors.
* **Why:**
  * Demonstrates Modern C++'s unique superpower: running real cryptographic hashes, encoders, and 64-bit primality proofs inside the compiler itself with zero runtime cost.
  * Guarantees algorithmic correctness before a binary is even linked.

## ADR-005: Portable Endianness & Arithmetic Without Compiler Extensions

* **Decision:** Never rely on GNU `__int128`, unaligned pointer casts, or `memcpy`-based endian hacks.
* **Why:**
  * Use `std::bit_cast` + `std::byteswap` + `std::endian::native` (`<bit>`) for zero-cost, `constexpr`-safe, UB-free endian loads (`md5sum`, `sha256sum`, `b2sum`).
  * Use overflow-free portable 64-bit modular multiplication in `factor` so `-Wpedantic` and MSVC compile identically with zero UB under UBSan.
