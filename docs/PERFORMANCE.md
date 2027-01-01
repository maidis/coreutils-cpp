# How Fast Is Pure Standard C++26?

A common misconception is that readable, zero-dependency, textbook-style Standard C++ must sacrifice real-world speed. Every utility in `coreutils-cpp` is **14–284 lines of pure ISO C++26** with **zero SIMD intrinsics, zero assembly, zero `mmap`, and zero OS syscalls** — yet modern optimizing compilers turn idiomatic `std` code into remarkably fast native binaries.

---

## Measured Results (macOS Apple Silicon `arm64`, Apple Clang 21, `-O2`)

Measured with [tests/benchmark.py](../tests/benchmark.py) (median of 5 runs on temporary synthetic 16 MiB inputs):

| Benchmark | `coreutils-cpp` (Pure C++26) | Throughput | System Utility (macOS) | Notes |
| --- | ---: | ---: | ---: | --- |
| **`cat`** (16 MiB binary) | **7.5 ms** | **2,134 MiB/s** | 5.4 ms | 64 KiB `std::array` streaming |
| **`b2sum`** (16 MiB binary) | **25.0 ms** | **640 MiB/s** | — | Scalar `constexpr` BLAKE2b + `std::rotr` / `std::byteswap` |
| **`wc -l -w -c`** (16 MiB text) | **33.5 ms** | **477 MiB/s** | 48.7 ms | **1.5× faster** than system `wc` |
| **`cut -d' ' -f1,3`** (16 MiB text) | **37.0 ms** | **433 MiB/s** | 161.1 ms | **4.4× faster** than system `cut` (64 KiB buffered output) |
| **`base64`** (16 MiB binary) | **43.4 ms** | **369 MiB/s** | — | Single-pass wrapped encoder + 64 KiB buffered input |
| **`expand -t4`** (16 MiB text) | **45.7 ms** | **350 MiB/s** | 739.5 ms | **16× faster** than system `expand` (64 KiB line buffer) |
| **`cksum`** (16 MiB binary) | **55.5 ms** | **288 MiB/s** | 50.6 ms | `consteval` CRC-32 LUT — near parity with system `cksum` |
| **`sha256sum`** (16 MiB binary) | **82.8 ms** | **193 MiB/s** | 69.9 ms | Pure scalar C++26 (zero SHA hardware intrinsics) |
| **`sort`** (100,000 lines) | **41.5 ms** | **55 MiB/s** | 97.2 ms | **2.3× faster** than system `sort` (`std::ranges::sort`) |
| **`factor`** (64-bit semiprimes) | **3.1 ms** | — | — | Deterministic Miller-Rabin + Pollard's rho (no `__int128`) |

*(Additionally, `tr a-z A-Z` runs at **670 MiB/s** via an in-place branchless 256-byte LUT on 64 KiB chunks, `nl` at **332 MiB/s**, and `fold -w40` at **244 MiB/s**.)*

> **Key Standard C++26 Performance Lessons Demonstrated:**
> * **Batch I/O in 64 KiB buffers** (`std::array<char, 65536>` / `std::string::reserve(65536)` + `std::format_to`) instead of per-character `std::print` or `std::istreambuf_iterator` (gave **80–99×** speedup in `expand`/`unexpand`, **16×** in `tr`, **12×** in `cut`, and **3×** in `base64`).
> * **`consteval` lookup tables** (`cksum`, `base64`, `base32`) compile straight into `.rodata` with zero startup cost.
> * **`<bit>` primitives** (`std::rotl`, `std::rotr`, `std::byteswap`, `std::bit_cast`) lower to single hardware instructions on x86-64 and ARM64.
> * **`std::string_view`, `std::span`, and `std::from_chars`** eliminate allocations and locale overhead completely.

---

## Reproduce on Your Machine

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
python3 tests/benchmark.py --bin-dir build/bin --runs 5
```
