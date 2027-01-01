# coreutils-cpp

**A textbook showcase of Modern C++26 and the C++ Standard Library (`std`), expressed through classic UNIX Core Utilities.**

This repository is **not** a bloated drop-in GNU clone. Every utility here is a **completely self-contained, single `.cpp` file** (13–232 lines, average ~107 lines) written using **only the C++26 Standard Library** — with:

* **Zero external libraries** (no Boost, no third-party dependencies)
* **Zero OS-specific headers** (no `<unistd.h>`, no `<windows.h>`, no `<sys/*>`)
* **Zero `#ifdef` platform hacks** (identical code compiles on Linux, macOS, and Windows)
* **Zero shared framework boilerplate** — open any `.cpp` file and compile it directly in one command!

> Utilities that genuinely require OS-specific syscalls (`chown`, `kill`, `stty`, `who`, `uname`, `tty`, `chroot`, `mknod`, etc.) are intentionally left out until future C++ standards provide clean standard abstractions for them.
>
> *(Looking for the earlier 107-utility GNU-compatibility experiment? It remains preserved in git tag [`v2.1.0`](https://github.com/maidis/coreutils-cpp/tree/v2.1.0).)*

---

## Try Any Utility in One Command

Because every utility is a standalone single file with zero internal dependencies, you don't even need CMake to study or compile one:

```bash
# GCC 15+ / Clang 19+ / Apple Clang 21+
g++ -std=c++26 -O2 wc/wc.cpp -o wc
clang++ -std=c++26 -O2 factor/factor.cpp -o factor

# MSVC (Windows)
cl /std:c++latest /EHsc /O2 sha256sum\sha256sum.cpp
```

Or build and test all **63 utilities** at once with CMake:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
```

Read the feature-by-feature learning map in **[docs/CPP26_GUIDE.md](docs/CPP26_GUIDE.md)**.

---

## GNU Coreutils Compatibility Overview

| Metric | Value | Notes |
| --- | --- | --- |
| **Suite Coverage** | **63 / 107 (~59%)** | Pure Standard C++26 utilities; 44 OS-dependent/alias tools intentionally deferred |
| **Average GNU Compatibility (Implemented 63)** | **~78%** | Estimated option & behavior parity against GNU Coreutils 9.x (everyday flags vs full GNU spec) |
| **Standard Purity** | **100%** | 0 `#ifdef`, 0 OS headers, 0 external dependencies across all 6,768 lines |

> *How `GNU Compat.` is estimated:* Each percentage reflects how much of the original GNU Coreutils 9.x command's option surface and behavior is covered by the standalone C++26 example. Core everyday POSIX/GNU flags are implemented; exotic OS-specific or GNU-only flags (e.g., SELinux `--context`, `--reflink`, `--backup=numbered`, `tail -f`, local timezone DB) are intentionally omitted to keep every file concise and readable.

---

## Implemented Pure C++26 Utilities (63)

### Shell & Control (7 — Avg. ~94% GNU Compat.)

| Utility | Lines | GNU Compat. | Key C++26 / `std` Features Demonstrated |
| --- | ---: | ---: | --- |
| [true](true/true.cpp) | 13 | 100% | Minimal `<print>`, `<cstdlib>` |
| [false](false/false.cpp) | 13 | 100% | Minimal `<print>`, `<cstdlib>` |
| [yes](yes/yes.cpp) | 35 | 100% | `std::span`, `std::views::drop`, page-buffered output |
| [echo](echo/echo.cpp) | 110 | 95% | `std::span`, `std::string_view`, escape sequence decoding (`-n`, `-e`, `-E`) |
| [sleep](sleep/sleep.cpp) | 84 | 95% | `std::chrono::duration<double>`, `std::this_thread::sleep_for`, C++26 `concept` + `if constexpr` |
| [nproc](nproc/nproc.cpp) | 40 | 90% | `std::thread::hardware_concurrency`, `std::from_chars` (`--all`, `--ignore`) |
| [printf](printf/printf.cpp) | 203 | 75% | `std::from_chars`, `std::string_view`, format-string reuse (`%s/%d/%u/%o/%x/%f/%c/%b`) |

### Path & Filesystem (`std::filesystem`) (23 — Avg. ~75% GNU Compat.)

| Utility | Lines | GNU Compat. | Key C++26 / `std` Features Demonstrated |
| --- | ---: | ---: | --- |
| [basename](basename/basename.cpp) | 78 | 100% | Zero-allocation `std::string_view` path slicing (`-a`, `-s`, `-z`) |
| [dirname](dirname/dirname.cpp) | 53 | 100% | Zero-allocation `std::string_view` POSIX path parsing (`-z`) |
| [link](link/link.cpp) | 28 | 100% | `std::filesystem::create_hard_link` |
| [unlink](unlink/unlink.cpp) | 37 | 100% | `std::filesystem::{symlink_status, remove}` |
| [rmdir](rmdir/rmdir.cpp) | 79 | 95% | `std::filesystem::{is_directory, is_empty, remove}` (`-p`, `-v`, `--ignore-fail-on-non-empty`) |
| [pathchk](pathchk/pathchk.cpp) | 100 | 95% | `std::ranges::all_of`, `constexpr` POSIX filename checks (`-p`, `-P`, `--portability`) |
| [test](test/test.cpp) | 155 | 85% | Recursive-descent parser, `std::expected`, `std::filesystem`, `std::from_chars` |
| [pwd](pwd/pwd.cpp) | 23 | 80% | `std::filesystem::current_path`, `std::error_code` |
| [readlink](readlink/readlink.cpp) | 66 | 80% | `std::filesystem::{read_symlink, canonical, weakly_canonical}` (`-f`, `-e`, `-m`, `-n`) |
| [mkdir](mkdir/mkdir.cpp) | 61 | 80% | `std::filesystem::{create_directory, create_directories}` (`-p`, `-v`) |
| [mktemp](mktemp/mktemp.cpp) | 86 | 80% | `std::filesystem::temp_directory_path`, `std::random_device`, `std::mt19937_64` (`-d`, `-u`, `-p`) |
| [realpath](realpath/realpath.cpp) | 62 | 75% | `std::filesystem::{canonical, weakly_canonical, proximate}` (`-e`, `-m`, `-z`, `--relative-to`) |
| [rm](rm/rm.cpp) | 105 | 75% | `std::filesystem::{symlink_status, remove, remove_all}` (`-f`, `-d`, `-r`/`-R`, `-v`, root guard) |
| [truncate](truncate/truncate.cpp) | 136 | 75% | `std::filesystem::resize_file`, `std::expected`, `std::from_chars` (`-c`, `-r`, `-s [+-]SIZE`) |
| [mv](mv/mv.cpp) | 87 | 70% | `std::filesystem::rename` + cross-device `copy`/`remove_all` fallback (`-f`, `-n`, `-v`) |
| [chmod](chmod/chmod.cpp) | 144 | 70% | `std::filesystem::{perms, permissions, perm_options}`, `std::expected` (octal + symbolic, `-R`, `-v`) |
| [ln](ln/ln.cpp) | 90 | 65% | `std::filesystem::{create_hard_link, create_symlink, create_directory_symlink}` (`-s`, `-f`, `-v`) |
| [cp](cp/cp.cpp) | 97 | 55% | `std::filesystem::{copy, copy_file, copy_options}` (`-r`/`-R`, `-n`, `-u`, `-f`, `-v`) |
| [touch](touch/touch.cpp) | 70 | 55% | `std::filesystem::last_write_time`, `std::ofstream` (`-c`, `-r`) |
| [du](du/du.cpp) | 126 | 55% | Recursive `std::filesystem::directory_iterator`, `std::format` (`-s`, `-a`, `-h`, `-b`, `-d`) |
| [df](df/df.cpp) | 77 | 45% | `std::filesystem::space_info` (`-h`, `-H`, `-k` — zero OS APIs!) |
| [ls](ls/ls.cpp) | 232 | 40% | `std::filesystem::{directory_iterator, perms}`, `<chrono>`, `std::ranges::sort` (`-aA1lhFrRSt`) |
| [stat](stat/stat.cpp) | 134 | 40% | `std::filesystem::{status, file_size, hard_link_count, last_write_time}`, `<chrono>` (`-L`, `-c`) |

### Text, Streams & Sorting (`std::ranges`, `std::fstream`) (20 — Avg. ~78% GNU Compat.)

| Utility | Lines | GNU Compat. | Key C++26 / `std` Features Demonstrated |
| --- | ---: | ---: | --- |
| [fold](fold/fold.cpp) | 108 | 95% | Space-aware line wrapping (`-b`, `-s`, `-w`), column tracking |
| [paste](paste/paste.cpp) | 107 | 90% | `std::unique_ptr<std::ifstream>` multi-stream parallel & serial merge (`-s`, `-d`) |
| [head](head/head.cpp) | 138 | 85% | `std::deque` $O(K)$ sliding window for negative counts, `std::expected` (`-n`, `-c`, `-q`, `-v`) |
| [cut](cut/cut.cpp) | 212 | 85% | Interval merging (`std::ranges::sort`), UTF-8 `-c` slicing, `std::expected` (`-b`, `-c`, `-f`, `-d`, `-s`, `--complement`) |
| [expand](expand/expand.cpp) | 81 | 85% | `std::from_chars`, column-stop tab expansion (`-i`, `-t`) |
| [unexpand](unexpand/unexpand.cpp) | 112 | 85% | Column-aligned space-to-tab compression (`-a`, `-t`) |
| [tee](tee/tee.cpp) | 51 | 85% | `std::array` 64 KiB fan-out streaming to stdout + $N$ files (`-a`) |
| [tac](tac/tac.cpp) | 77 | 80% | `std::ranges::views::reverse`, `std::string_view` (`-s`) |
| [wc](wc/wc.cpp) | 157 | 80% | Single-pass streaming counter, UTF-8 codepoint counting, `std::format` (`-l`, `-w`, `-m`, `-c`, `-L`) |
| [tr](tr/tr.cpp) | 157 | 80% | `std::array<unsigned char, 256>` $O(1)$ LUT, `std::iota`, POSIX classes (`-c`, `-d`, `-s`) |
| [uniq](uniq/uniq.cpp) | 125 | 80% | `std::ranges::equal`, `std::string_view` key extraction, `std::format` (`-c`, `-d`, `-u`, `-i`, `-f`, `-s`) |
| [comm](comm/comm.cpp) | 77 | 80% | $O(N + M)$ two-pointer sorted stream diff (`-1`, `-2`, `-3`) |
| [shuf](shuf/shuf.cpp) | 95 | 80% | `std::ranges::shuffle`, `std::mt19937_64`, `std::uniform_int_distribution` (`-e`, `-r`, `-n`, `-i`) |
| [cat](cat/cat.cpp) | 113 | 75% | `std::array` 64 KiB streaming, `std::ifstream`, `std::print` (`-n`, `-b`, `-s`, `-E`, `-T`) |
| [nl](nl/nl.cpp) | 106 | 75% | `std::from_chars`, `std::println` aligned formatting (`-b`, `-w`, `-v`, `-i`, `-s`) |
| [tail](tail/tail.cpp) | 132 | 65% | `std::deque` $O(K)$ ring buffer, `std::from_chars` (`-n [+]N`, `-c [+]N`, `-q`, `-v`) |
| [join](join/join.cpp) | 144 | 65% | Sorted relational merge-join with Cartesian group expansion (`-1`, `-2`, `-t`, `-a`) |
| [split](split/split.cpp) | 99 | 65% | Suffix odometer generation, `std::from_chars`, line/byte chunking (`-l`, `-b`, `-d`, `-a`) |
| [fmt](fmt/fmt.cpp) | 127 | 60% | Knuth-Plass dynamic programming optimal paragraph wrapping (`-w`) |
| [sort](sort/sort.cpp) | 204 | 60% | `std::ranges::{sort, stable_sort}`, natural version sort, field keys (`-n`, `-V`, `-f`, `-b`, `-r`, `-u`, `-c`, `-t`, `-k`, `-o`) |

### Math, Graphs, Time, Encoding & Checksums (`std::bit`, `std::chrono`, `consteval`) (13 — Avg. ~78% GNU Compat.)

| Utility | Lines | GNU Compat. | Key C++26 / `std` Features Demonstrated |
| --- | ---: | ---: | --- |
| [sum](sum/sum.cpp) | 85 | 100% | `std::rotr` (`<bit>`), exact BSD (`-r`) & SysV (`-s`) 16-bit checksums |
| [tsort](tsort/tsort.cpp) | 88 | 95% | Kahn's topological sort + cycle detection (`std::unordered_map`, `std::deque`) |
| [base64](base64/base64.cpp) | 127 | 95% | `consteval` 256-entry decode LUT, `std::expected`, RFC 4648 (`-d`, `-i`, `-w`) |
| [base32](base32/base32.cpp) | 125 | 95% | `consteval` decode LUT, bit-stream packing, RFC 4648 (`-d`, `-i`, `-w`) |
| [expr](expr/expr.cpp) | 210 | 90% | Recursive-descent parser, `std::expected`, `std::regex`, `std::from_chars` |
| [seq](seq/seq.cpp) | 108 | 85% | `std::from_chars`, dynamic `std::format` width/precision (`-w`, `-s`) |
| [factor](factor/factor.cpp) | 156 | 85% | Deterministic 64-bit Miller-Rabin + Pollard's rho, `std::gcd`, portable 64-bit `mul_mod` (`-h`) |
| [cksum](cksum/cksum.cpp) | 86 | 75% | `consteval` compile-time POSIX CRC-32 table generation |
| [md5sum](md5sum/md5sum.cpp) | 166 | 70% | `std::rotl` (`<bit>`), `constexpr` constants, pure RFC 1321 MD5 (`-c`) |
| [sha256sum](sha256sum/sha256sum.cpp) | 167 | 70% | `std::rotr` (`<bit>`), `constexpr` constants, pure FIPS 180-4 SHA-256 (`-c`) |
| [numfmt](numfmt/numfmt.cpp) | 132 | 55% | SI/IEC human-readable scaling, `std::expected`, `std::format` (`--from`, `--to`, `--padding`) |
| [od](od/od.cpp) | 130 | 55% | Hex/octal/decimal/char binary dumper with `std::format` (`-A`, `-t`, `-j`, `-N`) |
| [date](date/date.cpp) | 142 | 40% | Pure `<chrono>` (`sys_days`, `year_month_day`, `weekday`, `hh_mm_ss` — zero `localtime`/`timegm`!) |

---

## Intentionally Deferred (Awaiting Future C++ Standards)

These utilities rely on OS-specific syscalls or kernel subsystems that are outside the current C++26 Standard Library and are therefore intentionally left unimplemented to preserve 100% standard purity:

* **Process & Signal Management:** `env`, `kill`, `nice`, `nohup`, `printenv`, `stdbuf`, `timeout` *(no `std::process` / POSIX signals yet)*
* **Users, Groups & Login Sessions:** `chgrp`, `chown`, `groups`, `id`, `logname`, `pinky`, `users`, `who`, `whoami` *(no standard user/session database)*
* **Terminal, Kernel & Security Subsystems:** `arch`, `chcon`, `chroot`, `hostid`, `hostname`, `mkfifo`, `mknod`, `runcon`, `stty`, `sync`, `tty`, `uname`, `uptime` *(no standard `termios`/`uname`/SELinux/device APIs)*
* **Aliases / Specialized Duplicates:** `dir`, `dircolors`, `vdir`, `sha1sum`, `sha224sum`, `sha384sum`, `sha512sum`, `b2sum`, `basenc`, `csplit`, `dd`, `install`, `pr`, `ptx`, `shred`

---

## License

Licensed under the [Boost Software License 1.0](LICENSE).
