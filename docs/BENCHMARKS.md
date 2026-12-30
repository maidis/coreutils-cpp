# Performance Benchmarks (`coreutils-cpp` v2.1.0)

Measured on **Apple Silicon (macOS arm64)** using `benchmarks/bench.py --bin-dir build/bin --repeats 5 --size-mb 16` (16 MiB deterministic payloads, 200,000-line random dataset for `sort`, median of 5 runs after 1 warmup).

| Workload | `coreutils-cpp` (ms) | Reference (ms) | Speedup | Key Optimization |
| --- | ---: | ---: | ---: | --- |
| `tr a-z A-Z` (16 MiB) | **10.06** | 708.64 | **70.42x** | 256-entry O(1) LUT + 64 KiB streaming I/O |
| `sort` (200k lines) | **27.03** | 293.03 | **10.84x** | Contiguous Line Arena + zero-copy `std::string_view` + parallel ping-pong merge |
| `sort --parallel=4` (200k lines) | **28.66** | 294.63 | **10.28x** | Multi-threaded sort + parallel merge tree (`std::jthread`) |
| `seq 1 1000000` | **27.75** | 150.29 | **5.42x** | Fast `std::to_chars` integer formatting + 64 KiB output buffer |
| `cp` (16 MiB) | **3.08** | 9.72 | **3.15x** | OS zero-copy (`clonefile` on APFS / `copy_file_range` on Linux / `CopyFileExW` on Windows) |
| `wc -l` (16 MiB) | **7.66** | 20.97 | **2.74x** | `std::memchr` SIMD-accelerated newline scan |
| `wc -lwc` (16 MiB) | **27.78** | 48.01 | **1.73x** | Single-pass ASCII fast path + incremental UTF-8 scanner |
| `sha256sum` (16 MiB) | **12.95** | 14.28 | **1.10x** | Hardware ARMv8 Crypto (`vsha256*`) / x86-64 SHA-NI with pure C++26 fallback |
| `cksum` CRC-32 (16 MiB) | **49.49** | 48.80 | **0.99x** | Compile-time `constexpr` CRC-32 lookup table |
| `cat` (16 MiB) | **5.08** | 4.45 | **0.88x** | 64 KiB raw binary copy (plus Linux `sendfile()` zero-copy fast path) |
| `b2sum` (16 MiB) | **22.97** | — | — | Pure C++26 RFC 7693 BLAKE2b (`std::rotr`) |
| `base64 -d` (16 MiB) | **35.05** | — | — | 256-entry decode LUT |
| `base64` encode (16 MiB) | **55.34** | — | — | Streaming RFC 4648 encoder |
| `sha512sum` (16 MiB) | **58.54** | 19.43 | **0.33x** | Pure C++26 FIPS 180-4 64-bit compression |
| `md5sum` (16 MiB) | **76.24** | 33.37 | **0.44x** | Pure C++26 RFC 1321 compression |
| `factor` (3× 16-digit primes) | **3.25** | — | — | Deterministic Miller-Rabin + Brent's Pollard's rho |

## Reproducing Locally

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
python3 benchmarks/bench.py --bin-dir build/bin --repeats 5 --size-mb 16
```
