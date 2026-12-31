# coreutils-cpp

**A textbook showcase of Modern C++26 and the C++ Standard Library (`std`), expressed through classic UNIX Core Utilities.**

This repository is **not** a bloated drop-in GNU clone. Every utility here is a **completely self-contained, single `.cpp` file** (~15 to ~195 lines) written using **only the C++26 Standard Library** — with:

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

## Implemented Pure C++26 Utilities (63)

### Shell & Control (7)

| Utility | Key C++26 / `std` Features Demonstrated |
| --- | --- |
| [true](true/true.cpp) | Minimal `<print>`, `<cstdlib>` |
| [false](false/false.cpp) | Minimal `<print>`, `<cstdlib>` |
| [yes](yes/yes.cpp) | `std::span`, `std::views::drop`, page-buffered output |
| [echo](echo/echo.cpp) | `std::span`, `std::string_view`, escape sequence decoding |
| [printf](printf/printf.cpp) | `std::from_chars`, `std::string_view`, format-string reuse |
| [sleep](sleep/sleep.cpp) | `std::chrono::duration<double>`, `std::this_thread::sleep_for`, C++26 `concept` + `if constexpr` |
| [nproc](nproc/nproc.cpp) | `std::thread::hardware_concurrency`, `std::from_chars` |

### Path & Filesystem (`std::filesystem`) (23)

| Utility | Key C++26 / `std` Features Demonstrated |
| --- | --- |
| [pwd](pwd/pwd.cpp) | `std::filesystem::current_path`, `std::error_code` |
| [basename](basename/basename.cpp) | Zero-allocation `std::string_view` path slicing |
| [dirname](dirname/dirname.cpp) | Zero-allocation `std::string_view` POSIX path parsing |
| [realpath](realpath/realpath.cpp) | `std::filesystem::{canonical, weakly_canonical, proximate}` |
| [readlink](readlink/readlink.cpp) | `std::filesystem::{read_symlink, canonical, weakly_canonical}` |
| [mkdir](mkdir/mkdir.cpp) | `std::filesystem::{create_directory, create_directories}` |
| [rmdir](rmdir/rmdir.cpp) | `std::filesystem::{is_directory, is_empty, remove}` |
| [rm](rm/rm.cpp) | `std::filesystem::{symlink_status, remove, remove_all}` |
| [unlink](unlink/unlink.cpp) | `std::filesystem::{symlink_status, remove}` |
| [cp](cp/cp.cpp) | `std::filesystem::{copy, copy_file, copy_options}` |
| [mv](mv/mv.cpp) | `std::filesystem::rename` + cross-device `copy`/`remove_all` fallback |
| [ln](ln/ln.cpp) | `std::filesystem::{create_hard_link, create_symlink, create_directory_symlink}` |
| [link](link/link.cpp) | `std::filesystem::create_hard_link` |
| [touch](touch/touch.cpp) | `std::filesystem::last_write_time`, `std::ofstream` |
| [truncate](truncate/truncate.cpp) | `std::filesystem::resize_file`, `std::expected`, `std::from_chars` |
| [ls](ls/ls.cpp) | `std::filesystem::{directory_iterator, perms}`, `<chrono>` calendar formatting, `std::ranges::sort` |
| [du](du/du.cpp) | Recursive `std::filesystem::directory_iterator`, `std::format` |
| [df](df/df.cpp) | `std::filesystem::space_info` (zero OS APIs!) |
| [chmod](chmod/chmod.cpp) | `std::filesystem::{perms, permissions, perm_options}`, `std::expected` |
| [stat](stat/stat.cpp) | `std::filesystem::{status, file_size, hard_link_count, last_write_time}`, `<chrono>` |
| [mktemp](mktemp/mktemp.cpp) | `std::filesystem::temp_directory_path`, `std::random_device`, `std::mt19937_64` |
| [pathchk](pathchk/pathchk.cpp) | `std::ranges::all_of`, `constexpr` POSIX filename checks |
| [test](test/test.cpp) | Recursive-descent parser, `std::expected`, `std::filesystem`, `std::from_chars` |

### Text, Streams & Sorting (`std::ranges`, `std::fstream`) (20)

| Utility | Key C++26 / `std` Features Demonstrated |
| --- | --- |
| [cat](cat/cat.cpp) | `std::array` 64 KiB streaming, `std::ifstream`, `std::print` |
| [tac](tac/tac.cpp) | `std::ranges::views::reverse`, `std::string_view` |
| [head](head/head.cpp) | `std::deque` $O(K)$ sliding window for negative counts, `std::expected` |
| [tail](tail/tail.cpp) | `std::deque` $O(K)$ ring buffer, `std::from_chars` |
| [wc](wc/wc.cpp) | Single-pass streaming counter, UTF-8 codepoint counting, `std::format` |
| [nl](nl/nl.cpp) | `std::from_chars`, `std::println` aligned formatting |
| [cut](cut/cut.cpp) | Interval merging (`std::ranges::sort`), UTF-8 character slicing, `std::expected` |
| [paste](paste/paste.cpp) | `std::unique_ptr<std::ifstream>` multi-stream parallel & serial merge |
| [tr](tr/tr.cpp) | `std::array<unsigned char, 256>` $O(1)$ LUT, `std::iota`, POSIX char classes |
| [expand](expand/expand.cpp) | `std::from_chars`, column-stop tab expansion |
| [unexpand](unexpand/unexpand.cpp) | Column-aligned space-to-tab compression |
| [fold](fold/fold.cpp) | Space-aware line wrapping (`-s`), column tracking |
| [fmt](fmt/fmt.cpp) | Knuth-Plass dynamic programming optimal paragraph wrapping |
| [sort](sort/sort.cpp) | `std::ranges::{sort, stable_sort}`, natural version sort (`-V`), field keys (`-k`/`-t`) |
| [uniq](uniq/uniq.cpp) | `std::ranges::equal`, `std::string_view` key extraction, `std::format` |
| [comm](comm/comm.cpp) | $O(N + M)$ two-pointer sorted stream diff |
| [join](join/join.cpp) | Sorted relational merge-join with Cartesian group expansion |
| [tee](tee/tee.cpp) | `std::array` 64 KiB fan-out streaming to stdout + $N$ files |
| [split](split/split.cpp) | Suffix odometer generation, `std::from_chars`, line/byte chunking |
| [shuf](shuf/shuf.cpp) | `std::ranges::shuffle`, `std::mt19937_64`, `std::uniform_int_distribution` |

### Math, Graphs, Time, Encoding & Checksums (`std::bit`, `std::chrono`, `consteval`) (13)

| Utility | Key C++26 / `std` Features Demonstrated |
| --- | --- |
| [seq](seq/seq.cpp) | `std::from_chars`, dynamic `std::format` width/precision |
| [factor](factor/factor.cpp) | Deterministic 64-bit Miller-Rabin + Pollard's rho, `std::gcd`, portable 64-bit `mul_mod` |
| [expr](expr/expr.cpp) | Recursive-descent parser, `std::expected`, `std::regex`, `std::from_chars` |
| [numfmt](numfmt/numfmt.cpp) | SI/IEC human-readable scaling, `std::expected`, `std::format` |
| [tsort](tsort/tsort.cpp) | Kahn's topological sort + cycle detection (`std::unordered_map`, `std::deque`) |
| [od](od/od.cpp) | Hex/octal/decimal/char binary dumper with `std::format` |
| [date](date/date.cpp) | Pure `<chrono>` (`sys_days`, `year_month_day`, `weekday`, `hh_mm_ss`) — zero `localtime`/`timegm`! |
| [base64](base64/base64.cpp) | `consteval` 256-entry decode LUT, `std::expected`, RFC 4648 |
| [base32](base32/base32.cpp) | `consteval` decode LUT, bit-stream packing, RFC 4648 |
| [cksum](cksum/cksum.cpp) | `consteval` compile-time POSIX CRC-32 table generation |
| [sum](sum/sum.cpp) | `std::rotr` (`<bit>`), BSD & SysV 16-bit checksums |
| [md5sum](md5sum/md5sum.cpp) | `std::rotl` (`<bit>`), `constexpr` constants, pure RFC 1321 MD5 |
| [sha256sum](sha256sum/sha256sum.cpp) | `std::rotr` (`<bit>`), `constexpr` constants, pure FIPS 180-4 SHA-256 |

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
