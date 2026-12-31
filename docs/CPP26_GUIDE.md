# Learning Modern C++26 Through Core Utilities

Every `.cpp` file in `coreutils-cpp` is a **standalone, single-file textbook example** using **only the C++26 Standard Library** — zero `#ifdef`, zero OS headers, zero external dependencies.

You can compile and experiment with any example directly:

```bash
g++ -std=c++26 -O2 <util>/<util>.cpp -o <util>
```

---

## C++20 / C++23 / C++26 Feature Index

| Feature | Where to Read It |
| --- | --- |
| **`std::print` & `std::println`** | Used cleanly across all 63 utilities (e.g., [true.cpp](../true/true.cpp), [ls.cpp](../ls/ls.cpp), [df.cpp](../df/df.cpp)) |
| **`std::expected<T, E>`** | [sleep.cpp](../sleep/sleep.cpp), [chmod.cpp](../chmod/chmod.cpp), [truncate.cpp](../truncate/truncate.cpp), [cut.cpp](../cut/cut.cpp), [test.cpp](../test/test.cpp), [expr.cpp](../expr/expr.cpp), [date.cpp](../date/date.cpp), [base64.cpp](../base64/base64.cpp) |
| **`consteval` compile-time tables** | [cksum.cpp](../cksum/cksum.cpp) (CRC-32 table), [base64.cpp](../base64/base64.cpp) & [base32.cpp](../base32/base32.cpp) (256-entry decode LUTs) |
| **`std::bit` (`std::rotl`, `std::rotr`)** | [sum.cpp](../sum/sum.cpp), [md5sum.cpp](../md5sum/md5sum.cpp), [sha256sum.cpp](../sha256sum/sha256sum.cpp) |
| **`std::chrono` calendar types (`sys_days`, `year_month_day`, `weekday`, `hh_mm_ss`)** | [date.cpp](../date/date.cpp), [ls.cpp](../ls/ls.cpp), [stat.cpp](../stat/stat.cpp), [sleep.cpp](../sleep/sleep.cpp) |
| **`std::filesystem` (full tour)** | [df.cpp](../df/df.cpp) (`space_info`), [ls.cpp](../ls/ls.cpp) (`directory_iterator`, `perms`), [chmod.cpp](../chmod/chmod.cpp) (`permissions`), [cp.cpp](../cp/cp.cpp) (`copy_options`), [mv.cpp](../mv/mv.cpp) (`rename`), [realpath.cpp](../realpath/realpath.cpp) (`canonical`, `proximate`), [truncate.cpp](../truncate/truncate.cpp) (`resize_file`), [mktemp.cpp](../mktemp/mktemp.cpp) (`temp_directory_path`) |
| **`std::ranges` & views** | [yes.cpp](../yes/yes.cpp) (`views::drop`), [tac.cpp](../tac/tac.cpp) (`views::reverse`), [sort.cpp](../sort/sort.cpp) (`ranges::sort`, `ranges::stable_sort`), [uniq.cpp](../uniq/uniq.cpp) (`ranges::equal`), [shuf.cpp](../shuf/shuf.cpp) (`ranges::shuffle`), [pathchk.cpp](../pathchk/pathchk.cpp) (`ranges::all_of`) |
| **Concepts & `if constexpr`** | [sleep.cpp](../sleep/sleep.cpp) (`HasFloatFromChars` concept) |
| **`std::from_chars`** | [seq.cpp](../seq/seq.cpp), [factor.cpp](../factor/factor.cpp), [head.cpp](../head/head.cpp), [tail.cpp](../tail/tail.cpp), [cut.cpp](../cut/cut.cpp), [date.cpp](../date/date.cpp) |
| **`std::span` & `std::string_view`** | Zero-copy `argv` & text slicing in every utility (see [basename.cpp](../basename/basename.cpp), [dirname.cpp](../dirname/dirname.cpp)) |
| **`<random>` (`random_device`, `mt19937_64`)** | [shuf.cpp](../shuf/shuf.cpp), [mktemp.cpp](../mktemp/mktemp.cpp) |
| **`std::numeric` (`std::gcd`, `std::iota`)** | [factor.cpp](../factor/factor.cpp), [tr.cpp](../tr/tr.cpp) |

---

## Classic Algorithms Index

| Algorithm | Standalone File | Size |
| --- | --- | ---: |
| Deterministic 64-bit Miller-Rabin + Pollard's rho | [factor/factor.cpp](../factor/factor.cpp) | ~130 lines |
| Knuth-Plass Dynamic Programming Paragraph Formatting | [fmt/fmt.cpp](../fmt/fmt.cpp) | ~120 lines |
| Kahn's Topological Sort + Cycle Detection | [tsort/tsort.cpp](../tsort/tsort.cpp) | ~90 lines |
| Recursive-Descent Expression Parsers | [expr/expr.cpp](../expr/expr.cpp), [test/test.cpp](../test/test.cpp) | ~160 lines |
| Interval Merging & Range Complement | [cut/cut.cpp](../cut/cut.cpp) | ~170 lines |
| Two-Pointer Merge Diff & Relational Merge Join | [comm/comm.cpp](../comm/comm.cpp), [join/join.cpp](../join/join.cpp) | ~100–145 lines |
| $O(K)$ Ring Buffer / Sliding Window | [head/head.cpp](../head/head.cpp), [tail/tail.cpp](../tail/tail.cpp) | ~125 lines |
| Pure C++26 Cryptographic Hashes (MD5, SHA-256) | [md5sum/md5sum.cpp](../md5sum/md5sum.cpp), [sha256sum/sha256sum.cpp](../sha256sum/sha256sum.cpp) | ~145 lines |
