# coreutils-cpp

[The GNU Core Utilities](https://www.gnu.org/software/coreutils/) are the basic file, shell, and text manipulation utilities of the GNU operating system. [Mirror of coreutils' repository](https://github.com/coreutils/coreutils).

**coreutils-cpp** is a complete, cross-platform reimplementation of all **107 GNU Core Utilities 9.x** in **Modern C++26** targeting **Linux**, **macOS**, and **Windows** — written with drop-in GNU/POSIX compatibility, high performance, zero mandatory third-party dependencies (optional header-only `Boost.Multiprecision`), and educational clarity.

> Read the companion docs: **[Modern C++26 & Systems Programming Guide](docs/CPP26_GUIDE.md)** · **[Performance Benchmarks](docs/BENCHMARKS.md)**

---

## Highlights & Educational Architecture

* **Modern C++26 throughout:** `std::print` / `std::println`, `std::expected`, `std::format`, `std::ranges`, `std::span`, `std::string_view`, `std::from_chars`, `std::filesystem`, `std::chrono`, `std::bit` (`std::rotl` / `std::rotr`), `std::jthread`, concepts & `if constexpr`, and `constexpr` lookup tables.
* **Clean modular shared core (`include/coreutils/` + `src/coreutils/`):**
  * `args.hpp` — GNU `getopt_long`-compatible CLI option parser (short clusters `-la`, `-n5`, `--long=val`, unambiguous abbreviations, optional args, `--`, `POSIXLY_CORRECT` / stop-at-first-operand).
  * `io.hpp` — 64 KiB buffered binary/text streaming I/O, Windows `_setmode(..., _O_BINARY)` handling, RAII `UniqueFile`, record reading (`\n` / `\0`).
  * `parse.hpp` — Strict `std::from_chars` numeric parsing, GNU size suffixes (`K`/`KiB`/`kB`..`E`), floating-point durations (`s`/`m`/`h`/`d`), full octal & symbolic `chmod` mode evaluation (`u+rwx,go-w,a=rX`), `<chrono>` date parsing (`@epoch`, ISO-8601, RFC 2822), escape sequence decoding.
  * `platform.hpp` (`platform_common.cpp` + `platform_posix.cpp` + `platform_win32.cpp`) — Cleanly separated POSIX / Win32 HAL for `stat`/`lstat`, permissions, ownership, timestamps, signals, process execution & timeouts, `df` mounts, `uname`, `uptime`, login sessions, links/FIFOs/nodes, Linux SELinux xattrs, **OS zero-copy `fast_copy_file`** (`clonefile` on macOS APFS, `copy_file_range` on Linux, `CopyFileExW` on Windows), `sync`, and `COREUTILS_TEST_SANDBOX=1` failsafes.
  * `unicode.hpp` — UTF-8 decoder and East Asian Wide / Fullwidth / Emoji / Combining-Mark display width (`wc -L`, `fold -w`).
  * `hash.hpp` & `digest_cli.hpp` — Pure C++26 MD5 (RFC 1321), SHA-1, SHA-224, SHA-256, SHA-384, SHA-512 (FIPS 180-4), BLAKE2b (RFC 7693), POSIX CRC-32 (`cksum`), and BSD/SysV `sum`.
  * `human.hpp` — GNU human-readable binary/SI size formatting (`ls`, `df`, `du`, `numfmt`).
  * `bigint.hpp` — Arbitrary-precision integer (`Boost.Multiprecision` when installed, with a self-contained pure C++26 fallback) powering `factor`, `expr`, and `test`.
* **Standalone OR Single Multicall Binary:** Build all 107 standalone executables, a single BusyBox/uutils-style `coreutils` multicall binary (`-DCOREUTILS_MULTICALL=ON`), or both.
* **Performance:** Contiguous Line Arena + parallel ping-pong merge `sort --parallel=N` (**10.8x** faster than reference), hardware-accelerated SHA-256 (ARMv8 Crypto / x86-64 SHA-NI with pure C++26 fallback, **1.10x** vs system `sha256sum`), OS zero-copy `cp` (**3.15x**) & Linux `sendfile()` `cat`, `std::memchr` `wc -l` (**2.74x**), and `tr` (**70.4x**). See [docs/BENCHMARKS.md](docs/BENCHMARKS.md).
* **Defense-in-Depth Testing & Quality:** 6-layer sandboxed CTest suite, automated GNU Coreutils differential reports on Linux/macOS/Windows (`reports/gnu-diff-*.md`), ASan + UBSan, ThreadSanitizer (TSan), code coverage (`gcovr`), Clang LibFuzzer targets + seed corpus (`tests/fuzz/`), `.clang-format` & `.clang-tidy`.
* **Packaging & Distribution:** CMake `install` + multicall symlinks (`-DCOREUTILS_INSTALL_SYMLINKS=ON`), real POSIX `libstdbuf.{so,dylib}`, CPack (`DEB`/`RPM`/`TGZ`/`ZIP`), Nix (`flake.nix`), Homebrew (`packaging/homebrew/`), Arch AUR (`packaging/arch/`), Windows Scoop (`packaging/scoop/`), and SLSA Build Provenance attestations on GitHub Releases.

---

## Building, Testing & Packaging

### Requirements
* **CMake** ≥ 3.25
* A **C++26-capable compiler**: Apple Clang 21+, LLVM Clang 20+, GCC 15/16+, or MSVC 19.40+
* *(Optional)* **Boost** (header-only `Boost.Multiprecision`; builds with zero external dependencies when omitted)
* *(Optional)* **Python 3.10+** for sandboxed integration tests, GNU diff reports, benchmarks, and man/completion generation

### Standard & Multicall Build

```bash
# Build all 107 standalone utilities + single multicall 'coreutils' binary
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCOREUTILS_MULTICALL=ON
cmake --build build --parallel 4

# Run unit tests, 107-utility sandboxed integration tests, and GNU diff suite
ctest --test-dir build --output-on-failure

# Use the multicall binary directly or via symlinks
./build/bin/coreutils --list
./build/bin/coreutils sha256sum README.md
./build/bin/coreutils [ 2 -lt 3 ] && echo "true"
```

### Pure C++26 (Zero Dependencies), Sanitizers, Fuzzers, Benchmarks & Man Pages

```bash
# Zero-dependency mode (without Boost)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCOREUTILS_USE_BOOST=OFF
cmake --build build --parallel 4

# AddressSanitizer + UndefinedBehaviorSanitizer build
cmake -S . -B build-san -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCOREUTILS_ENABLE_SANITIZERS=ON
cmake --build build-san --parallel 4 && ctest --test-dir build-san -R "unit|integration"

# Clang LibFuzzer targets (fuzz_args, fuzz_parse, fuzz_hash)
cmake -S . -B build-fuzz -DCMAKE_CXX_COMPILER=clang++ -DCOREUTILS_BUILD_FUZZERS=ON -DCOREUTILS_BUILD_STANDALONE=OFF
cmake --build build-fuzz --parallel 4

# Run benchmark suite vs system/GNU coreutils
python3 benchmarks/bench.py --bin-dir build/bin

# Generate man(1) pages + bash/zsh/fish shell completions
python3 scripts/gen_manpages.py --bin-dir build/bin --out-dir build/share

# Install multicall binary + 108 symlinks + libstdbuf
cmake -S . -B build-mc -DCMAKE_BUILD_TYPE=Release -DCOREUTILS_BUILD_STANDALONE=OFF \
  -DCOREUTILS_MULTICALL=ON -DCOREUTILS_INSTALL_SYMLINKS=ON
cmake --build build-mc --parallel 4
cmake --install build-mc --prefix /usr/local

# Build DEB / RPM / TGZ / ZIP packages with CPack
cpack --config build/CPackConfig.cmake -G TGZ
```

### Package Managers
* **Nix Flake:** `nix run github:maidis/coreutils-cpp -- --list`
* **Homebrew:** `brew install --build-from-source packaging/homebrew/coreutils-cpp.rb`
* **Arch Linux (AUR):** `packaging/arch/PKGBUILD`
* **Windows (Scoop):** `scoop install packaging/scoop/coreutils-cpp.json`

---

## Utilities Matrix (107 / 107 GNU Coreutils 9.x Implemented)

| Utility | Definition | Completeness | Purity |
| ------- | ---------- | ------------ | ------ |
| [arch](arch/arch.cpp) | Prints machine hardware name (same as `uname -m`) | Full | POSIX & Win32 |
| [b2sum](b2sum/b2sum.cpp) | Computes and checks BLAKE2b message digests | Full (`-l/--length`, `-b`, `-t`, `-c`, `--tag`, `-z`, `--strict`, `-w`) | Pure C++26 |
| [base32](base32/base32.cpp) | Encodes/decodes data using RFC 4648 base32 | Full (`-d`, `-i`, `-w`) | Pure C++26 |
| [base64](base64/base64.cpp) | Encodes/decodes binary data using RFC 4648 base64 | Full (`-d`, `-i`, `-w`) | Pure C++26 |
| [basename](basename/basename.cpp) | Strips directory and suffix from filenames | Full (`-a`, `-s`, `-z`) | Pure C++26 |
| [basenc](basenc/basenc.cpp) | Encodes/decodes data in 8 encodings (base64/url, base32/hex, base16, base2msbf/lsbf, z85) | Full (`--base*`, `--z85`, `-d`, `-i`, `-w`) | Pure C++26 |
| [cat](cat/cat.cpp) | Concatenates files and prints on standard output | Full (`-A`, `-b`, `-e`, `-E`, `-n`, `-s`, `-t`, `-T`, `-u`, `-v`) | Pure C++26 |
| [chcon](chcon/chcon.cpp) | Changes file SELinux security context | Full (`-h`, `-R`, `-H/-L/-P`, `-v`, `--reference`, `-u/-r/-t/-l`) | Native Linux xattr / Cross-platform |
| [chgrp](chgrp/chgrp.cpp) | Changes file group ownership | Full (`-R`, `-h`, `-H/-L/-P`, `-c`, `-f`, `-v`, `--reference`) | POSIX / Cross-platform |
| [chmod](chmod/chmod.cpp) | Changes file mode bits (octal & symbolic) | Full (`-R`, `-c`, `-f`, `-v`, `--reference`, `--preserve-root`) | POSIX & Win32 |
| [chown](chown/chown.cpp) | Changes file owner and group | Full (`-R`, `-h`, `-H/-L/-P`, `-c`, `-f`, `-v`, `--from`, `--reference`) | POSIX / Cross-platform |
| [chroot](chroot/chroot.cpp) | Runs command or interactive shell with special root directory | Full (`--userspec`, `--groups`, `--skip-chdir`) | POSIX / Cross-platform |
| [cksum](cksum/cksum.cpp) | Prints POSIX CRC-32 checksum and byte counts | Full (POSIX CRC-32, `-a`, `--raw`, `--tag`, `--untagged`) | Pure C++26 |
| [comm](comm/comm.cpp) | Compares two sorted files line by line | Full (`-1`, `-2`, `-3`, `--check-order`, `--output-delimiter`, `--total`, `-z`) | Pure C++26 |
| [cp](cp/cp.cpp) | Copies files and directories (OS zero-copy fast path) | Full (`-a`, `-r/-R`, `-f`, `-i`, `-n`, `-u`, `-v`, `-p`, `-d/-P/-L`, `-l`, `-s`, `-t/-T`, `--parents`) | C++26 + Platform |
| [csplit](csplit/csplit.cpp) | Splits a file into sections determined by context lines | Full (`-b`, `-f`, `-k`, `-n`, `-s/-q`, `-z`, regex/offset/repeat patterns) | Pure C++26 |
| [cut](cut/cut.cpp) | Removes sections from each line of files | Full (`-b`, `-c`, `-d`, `-f`, `-s`, `--complement`, `--output-delimiter`, `-z`) | Pure C++26 |
| [date](date/date.cpp) | Prints or sets system date and time | Full (`-d`, `-f`, `-I`, `-R`, `--rfc-3339`, `-r`, `-u`, `+FORMAT` incl. `%N`, `%s`, `%:z`) | C++26 + Platform |
| [dd](dd/dd.cpp) | Converts and copies a file | Full (`if/of/ibs/obs/bs/cbs/skip/seek/count/conv/iflag/oflag/status`) | C++26 + Platform |
| [df](df/df.cpp) | Reports file system space usage | Full (`-a`, `-B`, `-h`, `-H`, `-i`, `-k`, `-l`, `-P`, `-T`, `-t`, `-x`, `--total`, `--output`) | POSIX & Win32 |
| [dir](dir/dir.cpp) | Lists directory contents in multi-column format (`ls -C -b`) | Full | C++26 + Platform |
| [dircolors](dircolors/dircolors.cpp) | Color setup for `ls` (`LS_COLORS`) | Full (`-b/--sh`, `-c/--csh`, `-p/--print-database`, custom file) | Pure C++26 |
| [dirname](dirname/dirname.cpp) | Strips last component from file name | Full (`-z`, multi-operand, POSIX root/`..` semantics) | Pure C++26 |
| [du](du/du.cpp) | Estimates file space usage (hard-link deduplicated) | Full (`-a`, `-b`, `-B`, `-c`, `-d`, `-h`, `--si`, `-k`, `-m`, `-L`, `-s`, `-S`, `-x`, `-0`, `--apparent-size`) | C++26 + Platform |
| [echo](echo/echo.cpp) | Displays a line of text | Full (`-n`, `-e`, `-E`, backslash/octal/hex escapes) | Pure C++26 |
| [env](env/env.cpp) | Runs a program in a modified environment | Full (`-i`, `-0`, `-u`, `-C`, `-S`, `-v`, `NAME=VALUE`) | POSIX & Win32 |
| [expand](expand/expand.cpp) | Converts tabs to spaces | Full (`-i`, `-t N/LIST`, `/N`, `+N`) | Pure C++26 |
| [expr](expr/expr.cpp) | Evaluates expressions (BigInt + BRE regex) | Full (all operators, precedence, `match`/`substr`/`index`/`length`, exit codes 0-3) | C++26 (+ optional Boost) |
| [factor](factor/factor.cpp) | Prints prime factors of integers (arbitrary precision) | Full (`-h/--exponents`, Miller-Rabin + Brent's Pollard's rho, stdin & CLI) | C++26 (+ optional Boost) |
| [false](false/false.cpp) | Does nothing, unsuccessfully (always exits 1) | Full (`--help`, `--version`, exit 1) | Pure C++26 |
| [fmt](fmt/fmt.cpp) | Simple optimal text formatter (Knuth-Plass DP) | Full (`-c`, `-p`, `-s`, `-t`, `-u`, `-w`, `-g`) | Pure C++26 |
| [fold](fold/fold.cpp) | Wraps each input line to fit in specified width (UTF-8 aware) | Full (`-b`, `-s`, `-w`, Unicode display width + tab/BS/CR tracking) | Pure C++26 |
| [groups](groups/groups.cpp) | Prints the groups a user is in | Full (current process & specified usernames) | POSIX & Win32 |
| [head](head/head.cpp) | Outputs the first part of files | Full (`-c [-]NUM`, `-n [-]NUM`, `-q`, `-v`, `-z`, obsolete `-NUM`) | Pure C++26 |
| [hostid](hostid/hostid.cpp) | Prints numeric identifier for the current host | Full (8-hex-digit output) | POSIX & Win32 |
| [hostname](hostname/hostname.cpp) | Shows or sets the system's host name | Full (get/set, `-s`, `-f`) | POSIX & Win32 |
| [id](id/id.cpp) | Prints real and effective user and group IDs | Full (`-a`, `-g`, `-G`, `-n`, `-r`, `-u`, `-z`, `-Z`, `[USER]...`) | POSIX & Win32 |
| [install](install/install.cpp) | Copies files and sets attributes | Full (`-d`, `-D`, `-m`, `-o`, `-g`, `-p`, `-v`, `-C`, `-b`, `-t/-T`) | C++26 + Platform |
| [join](join/join.cpp) | Joins lines of two files on a common field | Full (`-a`, `-e`, `-i`, `-1`, `-2`, `-j`, `-o`, `-t`, `-v`, `--header`, `-z`) | Pure C++26 |
| [kill](kill/kill.cpp) | Sends signals to processes, or lists signals | Full (`-s`, `-SIG`, `-l`, `-L/-t`) | POSIX & Win32 |
| [link](link/link.cpp) | Calls link function to create a hard link | Full (strict 2-operand POSIX semantics) | C++26 + Platform |
| [ln](ln/ln.cpp) | Makes links between files | Full (`-s`, `-f`, `-i`, `-n`, `-r`, `-v`, `-t/-T`, `-b`) | C++26 + Platform |
| [logname](logname/logname.cpp) | Prints user's login name | Full | POSIX & Win32 |
| [ls](ls/ls.cpp) | Lists directory contents | Full (`-a/-A`, `-l`, `-h/--si`, `-1/-C/-m`, `-d`, `-F/-p`, `-R`, `-r`, `-S/-t/-X/-U/-f`, `-i`, `-s`, `-n`, `-L`, `--color`, `--group-directories-first`, `--time-style`) | C++26 + Platform |
| [md5sum](md5sum/md5sum.cpp) | Computes and checks MD5 message digests | Full (`-b`, `-t`, `-c`, `--tag`, `-z`, `--ignore-missing`, `--quiet`, `--status`, `--strict`, `-w`) | Pure C++26 |
| [mkdir](mkdir/mkdir.cpp) | Makes directories | Full (`-m`, `-p`, `-v`) | C++26 + Platform |
| [mkfifo](mkfifo/mkfifo.cpp) | Makes FIFOs (named pipes) | Full (`-m`) | POSIX / Cross-platform |
| [mknod](mknod/mknod.cpp) | Makes block or character special files / FIFOs | Full (`-m`, `p`/`b`/`c`/`u`) | POSIX / Cross-platform |
| [mktemp](mktemp/mktemp.cpp) | Creates a temporary file or directory safely | Full (`-d`, `-u`, `-q`, `--suffix`, `-p/--tmpdir`, `-t`) | C++26 + Platform |
| [mv](mv/mv.cpp) | Moves (renames) files (with cross-device fallback) | Full (`-f`, `-i`, `-n`, `-u`, `-v`, `-t/-T`) | C++26 + Platform |
| [nice](nice/nice.cpp) | Runs a program with modified scheduling priority | Full (`-n/--adjustment`, print/exec) | POSIX & Win32 |
| [nl](nl/nl.cpp) | Numbers lines of files | Full (`-b`, `-h`, `-f`, `-d`, `-i`, `-l`, `-n`, `-p`, `-s`, `-v`, `-w`) | Pure C++26 |
| [nohup](nohup/nohup.cpp) | Runs a command immune to hangups | Full (SIGHUP ignore, tty redirection to `nohup.out`, exit 125-127) | POSIX & Win32 |
| [nproc](nproc/nproc.cpp) | Prints number of processing units available | Full (`--all`, `--ignore=N`, `OMP_NUM_THREADS`/`OMP_THREAD_LIMIT`) | POSIX & Win32 |
| [numfmt](numfmt/numfmt.cpp) | Converts numbers from/to human-readable strings | Full (`--from`, `--to`, `--from-unit`, `--to-unit`, `--padding`, `--round`, `--suffix`, `--format`, `--field`, `-d`, `--header`, `--invalid`, `-z`) | Pure C++26 |
| [od](od/od.cpp) | Dumps files in octal and other formats | Full (`-A`, `-j`, `-N`, `-S`, `-t`, `-v`, `-w`, traditional `-a/-b/-c/-d/-f/-i/-l/-o/-s/-x`) | Pure C++26 |
| [paste](paste/paste.cpp) | Merges lines of files | Full (`-d` with escapes, `-s`, `-z`, multi-`-` stdin) | Pure C++26 |
| [pathchk](pathchk/pathchk.cpp) | Checks whether file names are valid or portable | Full (`-p`, `-P`, `--portability`) | Pure C++26 |
| [pinky](pinky/pinky.cpp) | Lightweight finger information | Full (`-l`, `-b`, `-h`, `-p`, `-s`, `-f`, `-w`, `-i`, `-q`) | POSIX & Win32 |
| [pr](pr/pr.cpp) | Converts text files for printing | Full (`-l`, `-w`, `-W`, `-h`, `-t`, `-T`, `-n`, `-d`, `-m`, `--columns`, `-a`, `-o`, `-s`, `-f/-F`, `+FIRST[:LAST]`) | Pure C++26 |
| [printenv](printenv/printenv.cpp) | Prints all or part of environment | Full (`-0`, exit 1 if missing) | POSIX & Win32 |
| [printf](printf/printf.cpp) | Formats and prints data | Full (all conversion specifiers, `%b`, `%q`, dynamic `*` width/precision, char constants, format reuse) | Pure C++26 |
| [ptx](ptx/ptx.cpp) | Produces a permuted index of file contents | Full (`-A`, `-G`, `-F`, `-f`, `-g`, `-i`, `-o`, `-r`, `-w`, `-W`, `-O`, `-T`) | Pure C++26 |
| [pwd](pwd/pwd.cpp) | Prints name of current/working directory | Full (`-L` with `$PWD` validation, `-P` physical) | C++26 + Platform |
| [readlink](readlink/readlink.cpp) | Prints resolved symbolic links or canonical file names | Full (`-f`, `-e`, `-m`, `-n`, `-q/-s`, `-v`, `-z`) | C++26 + Platform |
| [realpath](realpath/realpath.cpp) | Prints the resolved path | Full (`-e`, `-m`, `-L`, `-P`, `-q`, `--relative-to`, `--relative-base`, `-s`, `-z`) | C++26 + Platform |
| [rm](rm/rm.cpp) | Removes files or directories | Full (`-f`, `-i`, `-I`, `-r/-R`, `-d`, `-v`, `--preserve-root`, `--no-preserve-root`) | C++26 + Platform |
| [rmdir](rmdir/rmdir.cpp) | Removes empty directories | Full (`-p`, `--ignore-fail-on-non-empty`, `-v`) | C++26 + Platform |
| [runcon](runcon/runcon.cpp) | Runs command with specified SELinux security context | Full (`-c`, `-t`, `-u`, `-r`, `-l`, print current context) | Native Linux / Cross-platform |
| [seq](seq/seq.cpp) | Prints a sequence of numbers | Full (`-f`, `-s`, `-w`, exact integer & float precision inference) | Pure C++26 |
| [sha1sum](sha1sum/sha1sum.cpp) | Computes and checks SHA-1 message digests | Full (`-b`, `-t`, `-c`, `--tag`, `-z`, `--ignore-missing`, `--quiet`, `--status`, `--strict`, `-w`) | Pure C++26 |
| [sha224sum](sha224sum/sha224sum.cpp) | Computes and checks SHA-224 message digests | Full (`-b`, `-t`, `-c`, `--tag`, `-z`, `--ignore-missing`, `--quiet`, `--status`, `--strict`, `-w`) | Pure C++26 |
| [sha256sum](sha256sum/sha256sum.cpp) | Computes and checks SHA-256 message digests | Full (`-b`, `-t`, `-c`, `--tag`, `-z`, `--ignore-missing`, `--quiet`, `--status`, `--strict`, `-w`) | Pure C++26 |
| [sha384sum](sha384sum/sha384sum.cpp) | Computes and checks SHA-384 message digests | Full (`-b`, `-t`, `-c`, `--tag`, `-z`, `--ignore-missing`, `--quiet`, `--status`, `--strict`, `-w`) | Pure C++26 |
| [sha512sum](sha512sum/sha512sum.cpp) | Computes and checks SHA-512 message digests | Full (`-b`, `-t`, `-c`, `--tag`, `-z`, `--ignore-missing`, `--quiet`, `--status`, `--strict`, `-w`) | Pure C++26 |
| [shred](shred/shred.cpp) | Overwrites a file to hide its contents, and optionally deletes it | Full (`-f`, `-n`, `-s`, `-u`, `-v`, `-x`, `-z`, fsync + obfuscated rename) | C++26 + Platform |
| [shuf](shuf/shuf.cpp) | Generates random permutations | Full (`-e`, `-i`, `-n`, `-o`, `--random-source`, `-r`, `-z`) | Pure C++26 |
| [sleep](sleep/sleep.cpp) | Delays for a specified amount of time | Full (multi-arg sum, float + `inf`, `s`/`m`/`h`/`d`) | Pure C++26 |
| [sort](sort/sort.cpp) | Sorts lines of text files (`--parallel=N`, `LC_COLLATE`) | Full (`-b`, `-d`, `-f`, `-g`, `-h`, `-i`, `-M`, `-n`, `-R`, `-r`, `-V`, `-c/-C`, `-k`, `-m`, `-o`, `--parallel`, `-s`, `-t`, `-u`, `-z`, `-S`, `-T`) | Pure C++26 |
| [split](split/split.cpp) | Splits a file into pieces | Full (`-a`, `-b`, `-C`, `-d`, `-x`, `-l`, `-n`, `-e`, `--additional-suffix`, `-t`, `--verbose`) | Pure C++26 |
| [stat](stat/stat.cpp) | Displays file or file system status | Full (`-L`, `-f`, `-c`, `--printf`, `-t`, all GNU `%` directives) | POSIX & Win32 |
| [stdbuf](stdbuf/stdbuf.cpp) | Runs COMMAND with modified buffering operations for stdio | Full (`-i/--input`, `-o/--output`, `-e/--error`) | POSIX & Win32 |
| [stty](stty/stty.cpp) | Changes and prints terminal line settings | Full (`-a`, `-g`, `-F`, `size`, `speed`, `sane`, `raw`/`cooked`, `echo`, `icanon`, etc.) | POSIX / Cross-platform |
| [sum](sum/sum.cpp) | Checksums and counts the blocks in a file | Full (`-r` BSD 16-bit, `-s/--sysv` SysV 16-bit) | Pure C++26 |
| [sync](sync/sync.cpp) | Synchronizes cached writes to persistent storage | Full (`-d/--data`, `-f/--file-system`, per-file & global sync) | POSIX & Win32 |
| [tac](tac/tac.cpp) | Concatenates and prints files in reverse | Full (`-b`, `-r`, `-s`) | Pure C++26 |
| [tail](tail/tail.cpp) | Outputs the last part of files | Full (`-c [+]NUM`, `-n [+]NUM`, `-f`, `-F`, `-s`, `-q`, `-v`, `-z`, `-NUM`) | Pure C++26 |
| [tee](tee/tee.cpp) | Reads from stdin and writes to stdout and files | Full (`-a`, `-i`, `-p`, 64 KiB buffered streaming) | Pure C++26 |
| [test](test/test.cpp) | Checks file types and compares values (also `[` in multicall) | Full (all POSIX/GNU file, string, BigInt, `-a`/`-o`/`!`/`()` operators) | C++26 + Platform |
| [timeout](timeout/timeout.cpp) | Runs a command with a time limit | Full (`--preserve-status`, `--foreground`, `-k`, `-s`, `-v`, exit 124-127) | POSIX & Win32 |
| [touch](touch/touch.cpp) | Changes file timestamps | Full (`-a`, `-m`, `-c`, `-d`, `-r`, `-t`, `-h`) | POSIX & Win32 |
| [tr](tr/tr.cpp) | Translates or deletes characters | Full (`-c/-C`, `-d`, `-s`, `-t`, ranges, `[:class:]`, `[c*n]`, `[=c=]`, escapes) | Pure C++26 |
| [true](true/true.cpp) | Does nothing, successfully (always exits 0) | Full (`--help`, `--version`, exit 0) | Pure C++26 |
| [truncate](truncate/truncate.cpp) | Shrinks or extends the size of a file | Full (`-c`, `-o`, `-r`, `-s` with `+`/`-`/`<`/`>`/`/`/`%` prefixes) | C++26 + Platform |
| [tsort](tsort/tsort.cpp) | Performs topological sort (with cycle detection) | Full (Kahn's algorithm + GNU-compatible cycle breaking) | Pure C++26 |
| [tty](tty/tty.cpp) | Prints the file name of the terminal connected to stdin | Full (`-s/--silent/--quiet`, exit codes 0/1/2) | POSIX & Win32 |
| [uname](uname/uname.cpp) | Prints system information | Full (`-a`, `-s`, `-n`, `-r`, `-v`, `-m`, `-p`, `-i`, `-o`) | POSIX & Win32 |
| [unexpand](unexpand/unexpand.cpp) | Converts spaces to tabs | Full (`-a`, `--first-only`, `-t N/LIST`) | Pure C++26 |
| [uniq](uniq/uniq.cpp) | Reports or omits repeated lines | Full (`-c`, `-d`, `-D`, `-f`, `-i`, `-s`, `-u`, `-w`, `-z`, `--group`) | Pure C++26 |
| [unlink](unlink/unlink.cpp) | Calls unlink function to remove a specified file | Full (strict single-file non-directory removal) | C++26 + Platform |
| [uptime](uptime/uptime.cpp) | Tells how long the system has been running | Full (GNU default format, `-p/--pretty`, `-s/--since`) | POSIX & Win32 |
| [users](users/users.cpp) | Prints the user names of users currently logged in | Full (sorted login session usernames) | POSIX & Win32 |
| [vdir](vdir/vdir.cpp) | Verbosely lists directory contents (`ls -l -b`) | Full | C++26 + Platform |
| [wc](wc/wc.cpp) | Prints newline, word, and byte counts (Unicode display width) | Full (`-c`, `-m` UTF-8, `-l`, `-L`, `-w`, `--files0-from`, `--total`) | Pure C++26 |
| [who](who/who.cpp) | Shows who is logged on | Full (`-a`, `-b`, `-d`, `-H`, `-l`, `-m`, `-p`, `-q`, `-r`, `-s`, `-T/-w`, `-u`, `who am i`) | POSIX & Win32 |
| [whoami](whoami/whoami.cpp) | Prints effective user name | Full | POSIX & Win32 |
| [yes](yes/yes.cpp) | Outputs a string repeatedly until killed | Full (64 KiB pre-filled page buffer, clean pipe close) | Pure C++26 |

---

## Similar Projects

- [uutils/coreutils](https://github.com/uutils/coreutils) (Rust)
- [redox-os/coreutils](https://github.com/redox-os/coreutils) (Rust)
- [ericlagergren/go-coreutils](https://github.com/ericlagergren/go-coreutils) (Go)
- [vlang/coreutils](https://github.com/vlang/coreutils) (V)
- [dct2012/coreutils](https://github.com/dct2012/coreutils) (C++)
- [junaire/jutils](https://github.com/junaire/jutils) (C++)
- [dazmaks/linuxcommands](https://github.com/dazmaks/linuxcommands) (C#)
