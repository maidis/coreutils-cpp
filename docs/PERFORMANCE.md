# How Fast Is Pure Standard C++26?

A common misconception is that readable, zero-dependency, textbook-style Standard C++ must sacrifice real-world speed. Every utility in `coreutils-cpp` is **13–242 lines of pure ISO C++26** with **zero SIMD intrinsics, zero assembly, zero `mmap`, and zero OS syscalls** — yet modern optimizing compilers turn idiomatic `std` code into surprisingly fast native binaries.

---

## Measured Results (macOS Apple Silicon `arm64`, Apple Clang 21, `-O2`)

Measured with [tests/benchmark.py](../tests/benchmark.py) (median of 5 runs on temporary synthetic inputs):

| Benchmark | `coreutils-cpp` (Pure C++26) | Throughput | System Utility (macOS) | Notes |
| --- | ---: | ---: | ---: | --- |
| **`wc -l -w -c`** (16 MiB text) | **35.2 ms** | **455 MiB/s** | 47.0 ms | 157 lines of pure C++26, faster than system `wc` |
| **`sort`** (100,000 lines) | **36.8 ms** | **62 MiB/s** | 89.4 ms | 204 lines using `std::ranges::sort` (2.4× faster than system `sort`) |
| **`cksum`** (16 MiB binary) | **49.1 ms** | **326 MiB/s** | 48.8 ms | 109 lines with `consteval` CRC-32 LUT — parity with system `cksum` |
| **`b2sum`** (16 MiB binary) | **24.2 ms** | **660 MiB/s** | — | 200 lines of scalar `constexpr` BLAKE2b + `std::rotr` / `std::byteswap` |
| **`sha256sum`** (16 MiB binary) | **82.9 ms** | **193 MiB/s** | 65.4 ms | 186 lines of pure scalar C++26 (no SHA hardware intrinsics) |
| **`base64`** (16 MiB binary) | **124.0 ms** | **129 MiB/s** | — | 139 lines with `consteval` 256-entry decode LUT |
| **`factor`** (64-bit primes & semiprimes) | **3.1 ms** | — | — | 161 lines, deterministic Miller-Rabin + Pollard's rho (no `__int128`) |

> **Why is pure C++26 this fast?**
> * `consteval` lookup tables (`cksum`, `base64`, `base32`) compile directly into read-only `.rodata` with zero startup cost.
> * `<bit>` primitives (`std::rotl`, `std::rotr`, `std::byteswap`, `std::bit_cast`) lower to single hardware rotate/byte-swap instructions on x86-64 and ARM64.
> * `std::string_view`, `std::span`, and `std::from_chars` avoid allocations and locale overhead completely.

---

## Reproduce on Your Machine

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
python3 tests/benchmark.py --bin-dir build/bin --runs 5
```
