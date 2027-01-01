# coreutils-cpp

[![CI (Pure C++26)](https://github.com/maidis/coreutils-cpp/actions/workflows/ci.yml/badge.svg)](https://github.com/maidis/coreutils-cpp/actions/workflows/ci.yml)
[![Interactive Book](https://img.shields.io/badge/Book-GitHub%20Pages-blueviolet.svg)](https://maidis.github.io/coreutils-cpp/)
[![Release](https://img.shields.io/github/v/release/maidis/coreutils-cpp)](https://github.com/maidis/coreutils-cpp/releases)
[![C++26](https://img.shields.io/badge/C%2B%2B-26%20Pure%20STD-blue.svg)](docs/CPP26_GUIDE.md)
[![License: BSL-1.0](https://img.shields.io/badge/License-BSL%201.0-brightgreen.svg)](LICENSE)

**A textbook showcase of Modern C++26 and the C++ Standard Library (`std`), expressed through classic UNIX Core Utilities.**

This repository is **not** a bloated drop-in GNU clone. Every utility here is a **completely self-contained, single `.cpp` file** (14–284 lines, average ~128 lines) written using **only the C++26 Standard Library** — with:

* **Zero external libraries** (no Boost, no third-party dependencies)
* **Zero OS-specific headers** (no `<unistd.h>`, no `<windows.h>`, no `<sys/*>`)
* **Zero `#ifdef` platform hacks** (identical code compiles on Linux, macOS, Windows, and Haiku OS)
* **Zero `reinterpret_cast` & zero manual memory management** (`std::as_bytes`, `std::bit_cast`, RAII — enforced in CI)
* **Zero shared framework boilerplate** — open any `.cpp` file and compile it directly in one command!
* **43 compile-time `static_assert` self-tests** — CRC-32, MD5, SHA-256, BLAKE2b, Base64, Base32, POSIX path rules, overflow-checked `expr` arithmetic, and 64-bit Mersenne primality proofs run at *compile time*!

> Utilities that genuinely require OS-specific syscalls (`chown`, `kill`, `stty`, `who`, `uname`, `tty`, `chroot`, `mknod`, etc.) are intentionally left out until future C++ standards provide clean standard abstractions for them.
>
> **Honest note on ISO C++ boundaries:** Idioms used here span C++17 (`std::filesystem`, `std::from_chars`), C++20 (`std::ranges`, `std::format`, `consteval`, `<chrono>` calendars, `concept`, `std::as_bytes`), and C++23 (`std::print`, `std::expected`, `std::byteswap`), compiled strictly under **`-std=c++26`** (MSVC `/std:c++latest`) across all 4 platforms — while tracking C++26 library features awaiting cross-stdlib convergence (such as `P2497R0`, `P0843R14`, `P2918R2`, `P0543R3`) in [docs/CPP26_GUIDE.md](docs/CPP26_GUIDE.md). Also note that ISO C++ still lacks a standard API to switch pre-opened `std::cin`/`std::cout` to binary mode on Windows (where `\n` translates to `\r\n` on pipes; file operands use `std::ios::binary` and are unaffected — see [ADR-006 & ADR-007](docs/DESIGN.md)).

---

## A Taste of Modern C++26

Compile-time FIPS 180-4 SHA-256 & portable endianness in [sha256sum/sha256sum.cpp](sha256sum/sha256sum.cpp):

```cpp
constexpr std::uint32_t load_be32(const std::uint8_t* p) noexcept {
    const auto v = std::bit_cast<std::uint32_t>(std::array{p[0], p[1], p[2], p[3]});
    return (std::endian::native == std::endian::little) ? std::byteswap(v) : v;
}

// Verified by the compiler itself before the binary is even linked:
static_assert(sha256_of("")    == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
static_assert(sha256_of("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
```

Compile-time `consteval` CRC-32 lookup table & self-test in [cksum/cksum.cpp](cksum/cksum.cpp):

```cpp
consteval std::array<std::uint32_t, 256> make_posix_crc32_table() { /* ... */ }
constexpr auto kCrcTable = make_posix_crc32_table();

static_assert(crc32_of("hello\n") == std::pair<std::uint32_t, std::uint64_t>{3015617425U, 6ULL});
```

---

## Try Any Utility in One Command

Because every utility is a standalone single file with zero internal dependencies, you don't even need CMake to study or compile one:

```bash
# GCC 15+ / Clang 19+ / Apple Clang 21+
g++ -std=c++26 -O2 wc/wc.cpp -o wc
clang++ -std=c++26 -O2 factor/factor.cpp -o factor

# MSVC (Windows)
cl /std:c++latest /EHsc /O2 sha256sum\sha256sum.cpp

# Haiku OS (x86_64 cross-compilation via CMake toolchain — zero code changes!)
cmake -S . -B build-haiku -DCMAKE_TOOLCHAIN_FILE=cmake/haiku-x86_64-toolchain.cmake -DCOREUTILS_BUILD_TESTS=OFF
cmake --build build-haiku --parallel 4
```

> Native HaikuPorts packaging template is also provided in [packaging/haiku/coreutils_cpp.recipe](packaging/haiku/coreutils_cpp.recipe).

Or build and test all **66 utilities** at once with CMake:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
```

### Guides, Articles & Documentation
* **Interactive C++26 Book & Live WebAssembly Playground (GitHub Pages):** https://maidis.github.io/coreutils-cpp/ *(all 66 unmodified C++26 utilities compiled to Wasm + MEMFS virtual filesystem, 7 themes, feature filters & Compiler Explorer links)*
* **Field Report:** [I Built 66 UNIX Coreutils in Pure Standard C++26 — Where `std` Shines and Where It Still Hurts](docs/blog/pure-cpp26-coreutils-field-report.md)
* **Comparison Guide:** [Legacy C++ vs. Modern C++26: 6 Real-World Transformations](docs/blog/legacy-cpp-vs-modern-cpp26.md)
* **3-Level Learning Path & C++26 Convergence Matrix:** [docs/CPP26_GUIDE.md](docs/CPP26_GUIDE.md)
* **Measured Performance vs System Tools:** [docs/PERFORMANCE.md](docs/PERFORMANCE.md) *(reproducible via [tests/benchmark.py](tests/benchmark.py))*
* **Architectural Design Decisions (ADRs):** [docs/DESIGN.md](docs/DESIGN.md)
* **Contributing & Purity Rules:** [CONTRIBUTING.md](CONTRIBUTING.md)

---

## GNU Coreutils Compatibility Overview

| Metric | Value | Notes |
| --- | --- | --- |
| **Suite Coverage** | **66 / 107 (~62%)** | Pure Standard C++26 utilities; 41 OS-dependent/alias tools intentionally deferred |
| **Average GNU Compatibility (Implemented 66)** | **~78%** | Estimated option & behavior parity against GNU Coreutils 9.x (everyday flags vs full GNU spec) |
| **Standard Purity** | **100%** | 0 `#ifdef`, 0 OS headers, 0 external deps, 0 `reinterpret_cast` across all 8,451 lines (enforced in CI) |

> *How `GNU Compat.` is estimated:* Each percentage reflects how much of the original GNU Coreutils 9.x command's option surface and behavior is covered by the standalone C++26 example. Core everyday POSIX/GNU flags are implemented; exotic OS-specific or GNU-only flags (e.g., SELinux `--context`, `--reflink`, `--backup=numbered`, `tail -f`, local timezone DB) are intentionally omitted to keep every file concise and readable.

---

## Implemented Pure C++26 Utilities (66)

### Shell & Control (7 — Avg. ~94% GNU Compat.)

| Utility | Lines | GNU Compat. | Key C++26 / `std` Features Demonstrated |
| --- | ---: | ---: | --- |
| [true](true/true.cpp) | 14 | 100% | Minimal `<print>`, `<cstdlib>` |
| [false](false/false.cpp) | 14 | 100% | Minimal `<print>`, `<cstdlib>` |
| [yes](yes/yes.cpp) | 36 | 100% | `std::span`, `std::views::drop`, page-buffered output |
| [echo](echo/echo.cpp) | 111 | 95% | `std::span`, `std::string_view`, escape sequence decoding (`-n`, `-e`, `-E`) |
| [sleep](sleep/sleep.cpp) | 89 | 95% | `std::chrono::duration<double>`, `std::this_thread::sleep_for`, C++26 `concept` + dependent `if constexpr` |
| [nproc](nproc/nproc.cpp) | 41 | 90% | `std::thread::hardware_concurrency`, `std::from_chars` (`--all`, `--ignore`) |
| [printf](printf/printf.cpp) | 260 | 75% | Pure `std::vformat` + `std::make_format_args` (zero `snprintf`), `std::from_chars`, `%s/%d/%u/%o/%x/%f/%c/%b` |

### Path & Filesystem (`std::filesystem`) (23 — Avg. ~75% GNU Compat.)

| Utility | Lines | GNU Compat. | Key C++26 / `std` Features Demonstrated |
| --- | ---: | ---: | --- |
| [basename](basename/basename.cpp) | 86 | 100% | Zero-allocation `std::string_view` path slicing (`-a`, `-s`, `-z`) |
| [dirname](dirname/dirname.cpp) | 60 | 100% | Zero-allocation `std::string_view` POSIX path parsing (`-z`) |
| [link](link/link.cpp) | 30 | 100% | `std::filesystem::create_hard_link` |
| [unlink](unlink/unlink.cpp) | 44 | 100% | `std::filesystem::{symlink_status, remove}` |
| [rmdir](rmdir/rmdir.cpp) | 81 | 95% | `std::filesystem::{is_directory, is_empty, remove}` (`-p`, `-v`, `--ignore-fail-on-non-empty`) |
| [pathchk](pathchk/pathchk.cpp) | 122 | 95% | `std::ranges::all_of`, `constexpr` POSIX filename checks (`-p`, `-P`, `--portability`) |
| [test](test/test.cpp) | 156 | 85% | Recursive-descent parser, `std::expected`, `std::filesystem`, `std::from_chars` |
| [pwd](pwd/pwd.cpp) | 28 | 80% | `std::filesystem::current_path`, `std::error_code` |
| [readlink](readlink/readlink.cpp) | 71 | 80% | `std::filesystem::{read_symlink, canonical, weakly_canonical}` (`-f`, `-e`, `-m`, `-n`) |
| [mkdir](mkdir/mkdir.cpp) | 63 | 80% | `std::filesystem::{create_directory, create_directories}` (`-p`, `-v`) |
| [mktemp](mktemp/mktemp.cpp) | 87 | 80% | `std::filesystem::temp_directory_path`, `std::random_device`, `std::mt19937_64` (`-d`, `-u`, `-p`) |
| [realpath](realpath/realpath.cpp) | 64 | 75% | `std::filesystem::{canonical, weakly_canonical, proximate}` (`-e`, `-m`, `-z`, `--relative-to`) |
| [rm](rm/rm.cpp) | 116 | 75% | `std::filesystem::{symlink_status, remove, remove_all}` (`-f`, `-d`, `-r`/`-R`, `-v`, root guard) |
| [truncate](truncate/truncate.cpp) | 137 | 75% | `std::filesystem::resize_file`, `std::expected`, `std::from_chars` (`-c`, `-r`, `-s [+-]SIZE`) |
| [mv](mv/mv.cpp) | 100 | 70% | `std::filesystem::rename` + cross-device `copy`/`remove_all` fallback (`-f`, `-n`, `-v`) |
| [chmod](chmod/chmod.cpp) | 145 | 70% | `std::filesystem::{perms, permissions, perm_options}`, `std::expected` (octal + symbolic, `-R`, `-v`) |
| [ln](ln/ln.cpp) | 91 | 65% | `std::filesystem::{create_hard_link, create_symlink, create_directory_symlink}` (`-s`, `-f`, `-v`) |
| [cp](cp/cp.cpp) | 108 | 55% | `std::filesystem::{copy, copy_file, copy_options}` (`-r`/`-R`, `-n`, `-u`, `-f`, `-v`) |
| [touch](touch/touch.cpp) | 72 | 55% | `std::filesystem::last_write_time`, `std::ofstream` (`-c`, `-r`) |
| [du](du/du.cpp) | 127 | 55% | Recursive `std::filesystem::directory_iterator`, `std::format` (`-s`, `-a`, `-h`, `-b`, `-d`) |
| [df](df/df.cpp) | 78 | 45% | `std::filesystem::space_info` (`-h`, `-H`, `-k` — zero OS APIs!) |
| [ls](ls/ls.cpp) | 244 | 40% | `std::filesystem::{directory_iterator, perms}`, `<chrono>`, `std::ranges::sort` (`-aA1lhFrRSt`) |
| [stat](stat/stat.cpp) | 145 | 40% | `std::filesystem::{status, file_size, hard_link_count, last_write_time}`, `<chrono>` (`-L`, `-c`) |

### Text, Streams & Sorting (`std::ranges`, `std::fstream`) (22 — Avg. ~76% GNU Compat.)

| Utility | Lines | GNU Compat. | Key C++26 / `std` Features Demonstrated |
| --- | ---: | ---: | --- |
| [fold](fold/fold.cpp) | 145 | 95% | Space-aware line wrapping (`-b`, `-s`, `-w`), column tracking |
| [paste](paste/paste.cpp) | 110 | 90% | `std::unique_ptr<std::ifstream>` multi-stream parallel & serial merge (`-s`, `-d`) |
| [head](head/head.cpp) | 155 | 85% | `std::deque` $O(K)$ sliding window for negative counts, `std::expected` (`-n`, `-c`, `-q`, `-v`) |
| [cut](cut/cut.cpp) | 225 | 85% | Interval merging (`std::ranges::sort`), UTF-8 `-c` slicing, `std::expected` (`-b`, `-c`, `-f`, `-d`, `-s`, `--complement`) |
| [expand](expand/expand.cpp) | 114 | 85% | `std::from_chars`, column-stop tab expansion (`-i`, `-t`) |
| [unexpand](unexpand/unexpand.cpp) | 145 | 85% | Column-aligned space-to-tab compression (`-a`, `-t`) |
| [tee](tee/tee.cpp) | 54 | 85% | `std::array` 64 KiB fan-out streaming to stdout + $N$ files (`-a`) |
| [tac](tac/tac.cpp) | 82 | 80% | `std::ranges::views::reverse`, `std::string_view` (`-s`) |
| [wc](wc/wc.cpp) | 171 | 80% | Single-pass streaming counter, UTF-8 codepoint counting, `std::format` (`-l`, `-w`, `-m`, `-c`, `-L`) |
| [tr](tr/tr.cpp) | 171 | 80% | `std::array<unsigned char, 256>` $O(1)$ LUT, `std::iota`, POSIX classes (`-c`, `-d`, `-s`) |
| [uniq](uniq/uniq.cpp) | 128 | 80% | `std::ranges::equal`, `std::string_view` key extraction, `std::format` (`-c`, `-d`, `-u`, `-i`, `-f`, `-s`) |
| [comm](comm/comm.cpp) | 78 | 80% | $O(N + M)$ two-pointer sorted stream diff (`-1`, `-2`, `-3`) |
| [shuf](shuf/shuf.cpp) | 101 | 80% | `std::ranges::shuffle`, `std::mt19937_64`, `std::uniform_int_distribution` (`-e`, `-r`, `-n`, `-i`) |
| [cat](cat/cat.cpp) | 136 | 75% | `std::array` 64 KiB streaming, `std::ifstream`, `std::print` (`-n`, `-b`, `-s`, `-E`, `-T`) |
| [nl](nl/nl.cpp) | 122 | 75% | `std::from_chars`, `std::println` aligned formatting (`-b`, `-w`, `-v`, `-i`, `-s`) |
| [tail](tail/tail.cpp) | 179 | 65% | `std::deque` $O(K)$ ring buffer, `std::from_chars` (`-n [+]N`, `-c [+]N`, `-q`, `-v`) |
| [join](join/join.cpp) | 146 | 65% | Sorted relational merge-join with Cartesian group expansion (`-1`, `-2`, `-t`, `-a`) |
| [split](split/split.cpp) | 100 | 65% | Suffix odometer generation, `std::from_chars`, line/byte chunking (`-l`, `-b`, `-d`, `-a`) |
| [fmt](fmt/fmt.cpp) | 129 | 60% | Knuth-Plass dynamic programming optimal paragraph wrapping (`-w`) |
| [sort](sort/sort.cpp) | 284 | 60% | `std::ranges::{sort, stable_sort}`, natural version sort, field keys (`-n`, `-h`, `-V`, `-f`, `-b`, `-r`, `-u`, `-c`, `-t`, `-k`, `-o`) |
| [csplit](csplit/csplit.cpp) | 223 | 65% | Context/regex file splitting with `std::regex`, `std::format` zero-padded names, `{N}`/`{*}` (`-f`, `-n`, `-s`, `-z`) |
| [pr](pr/pr.cpp) | 170 | 50% | Multi-column text pagination with `<chrono>` UTC headers & `std::format` alignment (`-t`, `-n`, `-d`, `-h`, `-l`, `-w`, `-COLUMN`) |

### Math, Graphs, Time, Encoding & Checksums (`std::bit`, `std::chrono`, `consteval`) (14 — Avg. ~78% GNU Compat.)

| Utility | Lines | GNU Compat. | Key C++26 / `std` Features Demonstrated |
| --- | ---: | ---: | --- |
| [sum](sum/sum.cpp) | 120 | 100% | `constexpr` `std::rotr` (`<bit>`) + `static_assert` vectors, BSD (`-r`) & SysV (`-s`) checksums |
| [tsort](tsort/tsort.cpp) | 98 | 95% | Kahn's topological sort + cycle detection (`std::unordered_map`, `std::deque`) |
| [base64](base64/base64.cpp) | 245 | 95% | `consteval` LUT, `constexpr` `std::string`/`std::expected` self-tests, $O(1)$-memory streaming (`-d`, `-i`, `-w`) |
| [base32](base32/base32.cpp) | 248 | 95% | `consteval` LUT, `constexpr` `std::string`/`std::expected` self-tests, $O(1)$-memory streaming bit-packer (`-d`, `-i`, `-w`) |
| [expr](expr/expr.cpp) | 252 | 90% | Recursive-descent parser, `std::expected`, `std::regex`, `std::from_chars` |
| [seq](seq/seq.cpp) | 123 | 85% | `std::from_chars`, dynamic `std::format` width/precision (`-w`, `-s`) |
| [factor](factor/factor.cpp) | 164 | 85% | `constexpr` deterministic Miller-Rabin (`static_assert` Mersenne $M_{61}$) + Pollard's rho, `std::gcd` (`-h`) |
| [cksum](cksum/cksum.cpp) | 123 | 75% | `consteval` POSIX CRC-32 LUT + `constexpr` streaming engine + `static_assert` vectors |
| [b2sum](b2sum/b2sum.cpp) | 243 | 75% | `constexpr` RFC 7693 BLAKE2b + `static_assert` vectors, `std::as_bytes`, `std::rotr`, `std::bit_cast`, `std::byteswap` (`-l`, `-c`) |
| [md5sum](md5sum/md5sum.cpp) | 206 | 70% | `constexpr` RFC 1321 MD5 + `static_assert` vectors, `std::as_bytes`, `std::bit_cast`, `std::byteswap`, `std::rotl` (`-c`) |
| [sha256sum](sha256sum/sha256sum.cpp) | 205 | 70% | `constexpr` FIPS 180-4 SHA-256 + `static_assert` vectors, `std::as_bytes`, `std::bit_cast`, `std::byteswap`, `std::rotr` (`-c`) |
| [numfmt](numfmt/numfmt.cpp) | 156 | 55% | SI/IEC human-readable scaling, `std::expected`, `std::format` (`--from`, `--to`, `--padding`) |
| [od](od/od.cpp) | 133 | 55% | Hex/octal/decimal/char binary dumper with `std::format` (`-A`, `-t`, `-j`, `-N`) |
| [date](date/date.cpp) | 147 | 40% | Pure `<chrono>` (`sys_days`, `year_month_day`, `weekday`, `hh_mm_ss`) + monadic `std::expected` |

---

## Intentionally Deferred (Awaiting Future C++ Standards)

These 41 utilities rely on OS-specific syscalls, kernel subsystems, or specialized domains outside the current C++26 Standard Library and are intentionally left unimplemented to preserve 100% standard purity.

If you **do** want to build them in C++ today using third-party libraries (prioritizing **Boost**, alongside widely-used C++ alternatives), here is the recommended mapping:

### 1. Process, Environment & Signal Management
* **Commands:** `env`, `kill`, `nice`, `nohup`, `printenv`, `stdbuf`, `timeout`
* **Why deferred:** No `std::process`, POSIX signal handling, or full environment enumeration in C++26 yet.
* **Boost (Primary):**
  * [Boost.Process v2](https://www.boost.org/doc/libs/release/libs/process/) — `boost::process::v2::process`, `process_environment`, `environment::current()`, `process::terminate()`, `process::request_exit()`, `process::interrupt()` (`env`, `printenv`, `kill`, `timeout`, `nohup`).
  * [Boost.Asio](https://www.boost.org/doc/libs/release/libs/asio/) — `boost::asio::steady_timer`, `boost::asio::signal_set` (`SIGHUP` ignore for `nohup`, deadlines for `timeout`), `boost::asio::readable_pipe` / `writable_pipe` (piped buffering control).
* **Popular Alternatives:**
  * [reproc](https://github.com/DaanDeMeyer/reproc) — `reproc::process::start()`, `reproc::process::stop()`, `reproc::options::env` (`env`, `timeout`, `kill`).
  * [Qt Core (`QProcess`)](https://doc.qt.io/qt-6/qprocess.html) — `QProcess::start()`, `QProcess::setProcessEnvironment()`, `QProcessEnvironment::systemEnvironment()`, `QProcess::terminate()` / `kill()`.
  * [POCO Foundation](https://pocoproject.org/docs/Poco.Process.html) — `Poco::Process::launch()`, `Poco::Process::kill()`, `Poco::Environment::get()`.

### 2. Users, Groups & Login Sessions
* **Commands:** `chgrp`, `chown`, `groups`, `id`, `logname`, `pinky`, `users`, `who`, `whoami`
* **Why deferred:** Standard C++ has no portable OS user/group account or login-session database (`passwd`/`group`/`utmp`/Windows SID/ACL).
* **Boost & Ecosystem:**
  * Boost does not wrap OS user/group databases directly; [Boost.Filesystem](https://www.boost.org/doc/libs/release/libs/filesystem/) covers POSIX/Win32 permissions only, not ownership (`uid`/`gid`).
* **Popular Alternatives:**
  * [libuv](https://libuv.org/) — `uv_os_get_passwd()` (cross-platform username, `uid`, `gid`, home directory for `whoami`, `id`, `logname`).
  * [glibmm (GLib C++)](https://gtkmm.gnome.org/) — `Glib::get_user_name()`, `Glib::get_real_name()`, `Glib::get_home_dir()`.
  * [POCO Foundation](https://pocoproject.org/docs/Poco.Environment.html) — `Poco::Environment::nodeName()`, `Poco::Environment::osName()` (paired with POSIX `chown`/`getpwuid`/`getgrgid`/`getutxent` or Win32 `SetNamedSecurityInfoW`/`WTSEnumerateSessionsW` for `chown`, `chgrp`, `who`, `users`, `pinky`).

### 3. Terminal, Kernel & Hardware Info
* **Commands:** `arch`, `hostid`, `hostname`, `stty`, `tty`, `uname`, `uptime`
* **Why deferred:** No standard `termios`, TTY detection, `uname`, or system uptime API in C++26.
* **Boost (Primary):**
  * [Boost.Asio](https://www.boost.org/doc/libs/release/libs/asio/) — `boost::asio::ip::host_name()` (`hostname`), `boost::asio::serial_port` & `serial_port_base::{baud_rate, character_size, flow_control}` (serial/line settings for `stty`).
  * [Boost.Predef](https://www.boost.org/doc/libs/release/libs/predef/) — `BOOST_ARCH_*`, `BOOST_OS_*` (compile-time architecture/OS identification for `arch`, `uname`).
* **Popular Alternatives:**
  * [libuv](https://libuv.org/) — `uv_os_uname()`, `uv_os_gethostname()`, `uv_uptime()`, `uv_guess_handle()` (`uname`, `arch`, `hostname`, `uptime`, `tty`).
  * [Qt Core (`QSysInfo`)](https://doc.qt.io/qt-6/qsysinfo.html) — `QSysInfo::currentCpuArchitecture()`, `QSysInfo::kernelType()`, `QSysInfo::kernelVersion()`, `QSysInfo::machineHostName()`.
  * [FTXUI](https://github.com/ArthurSonzogni/FTXUI) / [ncurses](https://invisible-island.net/ncurses/) / [replxx](https://github.com/AmokHuginnsson/replxx) — terminal raw/cooked mode, TTY checks, and window dimensions (`stty`, `tty`).

### 4. Low-Level Filesystem Sync, Pipes, Device Nodes & SELinux
* **Commands:** `chcon`, `chroot`, `mkfifo`, `mknod`, `runcon`, `sync`
* **Why deferred:** Kernel-level storage barriers (`fsync`/`sync`), special filesystem nodes, root-jailing, and Linux SELinux xattrs are outside `std::filesystem`.
* **Boost (Primary):**
  * [Boost.Interprocess](https://www.boost.org/doc/libs/release/libs/interprocess/) — `boost::interprocess::message_queue`, `mapped_region::flush()` (portable IPC and flush primitives analogous to `mkfifo` and `sync`).
  * [Boost.IOStreams](https://www.boost.org/doc/libs/release/libs/iostreams/) — `boost::iostreams::file_descriptor_sink`, `mapped_file_sink`.
* **Popular Alternatives:**
  * [LLFIO (Low-Level File I/O, P1031)](https://ned14.github.io/llfio/) — `llfio::file_handle::barrier()` (`fsync`/`fdatasync`/`FlushFileBuffers` for `sync`) and `llfio::pipe_handle::pipe()` (`mkfifo`).
  * [libuv](https://libuv.org/) — `uv_fs_fsync()`, `uv_fs_fdatasync()` (`sync`).
  * [libselinux](https://github.com/SELinuxProject/selinux) — `getfilecon()`, `setfilecon()`, `getcon()`, `setexeccon()` (`chcon`, `runcon`).

### 5. Additional Cryptographic Hashes & Encodings *(plus arbitrary-precision math)*
* **Commands:** `sha1sum`, `sha224sum`, `sha384sum`, `sha512sum`, `basenc` *(omitted as specialized variants alongside our `md5sum`, `sha256sum`, `b2sum`, `base32`, `base64` examples)*
* **Boost (Primary):**
  * [Boost.UUID](https://www.boost.org/doc/libs/release/libs/uuid/) — `boost::uuids::detail::sha1` (`sha1sum`).
  * [Boost.Beast](https://www.boost.org/doc/libs/release/libs/beast/) — `boost::beast::detail::base64::encode()` / `decode()` (`basenc`).
  * [Boost.Multiprecision](https://www.boost.org/doc/libs/release/libs/multiprecision/) — `boost::multiprecision::cpp_int`, `miller_rabin_test()` (extends `factor` and `expr` beyond 64-bit).
* **Popular Alternatives:**
  * [Botan](https://botan.randombit.net/) — `Botan::HashFunction::create("SHA-512")` / `"BLAKE2b"`, `Botan::base32_encode()`, `Botan::hex_encode()`.
  * [Crypto++](https://www.cryptopp.com/) — `CryptoPP::SHA1`, `SHA224`, `SHA384`, `SHA512`, `BLAKE2b`, `Base32Encoder`, `HexEncoder`.
  * [OpenSSL (`libcrypto`)](https://www.openssl.org/) — `EVP_DigestInit_ex()`, `EVP_sha512()`, `EVP_blake2b512()`, `EVP_EncodeBlock()`.
  * [libsodium](https://libsodium.gitbook.io/doc/) — `crypto_generichash_blake2b_init()` / `update()` / `final()`, `sodium_bin2base64()`.

### 6. Specialized Text, Block I/O & Formatting Tools
* **Commands:** `dd`, `dir`, `dircolors`, `install`, `ptx`, `shred`, `vdir`
* **Boost (Primary):**
  * [Boost.Regex](https://www.boost.org/doc/libs/release/libs/regex/) — `boost::regex`, `boost::regex_search()` (full POSIX BRE/ERE & high-speed matching for `csplit`, `ptx`).
  * [Boost.Filesystem](https://www.boost.org/doc/libs/release/libs/filesystem/) & [Boost.Random](https://www.boost.org/doc/libs/release/libs/random/) — `boost::filesystem::copy_file()`, `permissions()` (`dir`, `vdir`, `install`), `boost::random::random_device` (multi-pass overwrite data for `shred`).
* **Popular Alternatives:**
  * [RE2](https://github.com/google/re2) (`re2::RE2::PartialMatch()`, `RE2::FindAndConsume()`) or [PCRE2](https://github.com/PCRE2Project/pcre2) — linear-time regex engines for `csplit` and `ptx`.
  * [LLFIO](https://ned14.github.io/llfio/) — `llfio::file_handle::read()` / `write()` with `caching::none` (`O_DIRECT`) and `barrier()` (`dd`, `shred`).
  * [{fmt}](https://github.com/fmtlib/fmt) — `fmt::styled()`, `fmt::fg()`, `fmt::print()` (ANSI color styling & layout for `dir`, `vdir`, `dircolors`, `pr`).

---

## Future C++ Standards: What WG21 Proposals Could Unlock

Several currently deferred utilities (or limitations in our pure-`std` implementations) map directly to active or notable **ISO C++ (WG21)** proposals. As these land in **C++29 and beyond**, more utilities can be implemented in 100% pure standard C++:

| WG21 Proposal / Study Group | Capability | Commands Unlocked / Improved | Current Status |
| --- | --- | --- | --- |
| [**P1750**](https://wg21.link/p1750) (*Process Management*) | Standard cross-platform child process spawning, pipes, termination & exit status (`std::process`) | `env`, `timeout`, `kill`, `nohup`, `nice` | In discussion / proposal pipeline |
| [**P1275**](https://wg21.link/p1275) & [**P3474**](https://wg21.link/p3474) (*Hostile Environment / `std::environment`*) | Safe, portable environment variable enumeration and UTF-8 command-line arguments | `printenv`, `env` (and cleaner UTF-8 `argv` across all tools) | Exploratory / LEWG evolution |
| [**P0260**](https://wg21.link/p0260) & Networking on C++26 `std::execution` ([P2300](https://wg21.link/p2300)) | Standard asynchronous networking, host resolution & system host name | `hostname` | Targeted for C++29+ on top of C++26 senders/receivers |
| [**P0539**](https://wg21.link/p0539) / [**P1889**](https://wg21.link/p1889) (*Wide & Arbitrary-Precision Integers*) | Standard `wide_int` / arbitrary-precision numeric types | Arbitrary-precision `factor`, `expr`, `seq` | Exploratory / SG6 Numerics |
| **SG16** (*Unicode Study Group* — Unicode text & modern regex) | Grapheme segmentation, Unicode display width, locale-aware collation, modern regex replacing `std::regex` | `csplit`, `ptx`, plus full Unicode `wc -L`, `fold`, `cut -c`, `tr`, `sort` | Active multi-release roadmap (C++29+) |
| [**P3391**](https://wg21.link/p3391) (*`constexpr std::format`*) & `<chrono>` `tzdb` rollout | Compile-time formatting & universal `std::chrono::current_zone()` support across all stdlibs | Full local-timezone `date`, `stat`, `ls` | Active in C++26/C++29 & stdlib implementations |
| [**P1031**](https://wg21.link/p1031) (*LLFIO — Low-Level File I/O*) | Storage barriers (`fsync`), direct/unbuffered I/O, named pipes | `sync`, `mkfifo`, `dd`, `shred` | Standardization wound down; available standalone as [LLFIO](https://ned14.github.io/llfio/) |

> **Unlikely to ever be standardized:** Kernel- or OS-specific administration tools such as `chcon`/`runcon` (Linux SELinux), `chroot`, `mknod`, `stty` (`termios`), and OS account/session databases (`chown`, `chgrp`, `id`, `groups`, `who`, `users`, `pinky`) will almost certainly remain outside the ISO C++ standard.

---

## License

Licensed under the [Boost Software License 1.0](LICENSE).
