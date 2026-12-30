# GNU Coreutils Differential Report — macos

- **Generated:** 2026-12-30 22:53:27 UTC
- **Platform:** `Darwin 24.6.0 (arm64)`
- **Reference GNU Coreutils:** `ls (GNU coreutils) 9.12`
- **Sandbox:** macOS Seatbelt kernel sandbox + POSIX rlimits

## Summary

| Metric | Count |
| :--- | ---: |
| Total test cases (across 107 utilities) | 281 |
| Exact match (exit code + stdout + stderr + fs) | 268 |
| Functional match (stderr wording differs only) | 1 |
| Functional differences (exit code / stdout / stderr presence / fs) | 3 |
| Skipped (OS-specific or reference binary unavailable) | 9 |

## Per-Utility Parity Matrix (107 / 107)

| Utility | Status | Exact | Stderr Wording | Diffs | Skipped |
| :--- | :--- | ---: | ---: | ---: | ---: |
| `arch` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `b2sum` | **EXACT** | 4 | 0 | 0 | 0 |
| `base32` | **EXACT** | 2 | 0 | 0 | 0 |
| `base64` | **EXACT** | 4 | 0 | 0 | 0 |
| `basename` | **EXACT** | 6 | 0 | 0 | 0 |
| `basenc` | **EXACT** | 5 | 0 | 0 | 0 |
| `cat` | **EXACT** | 6 | 0 | 0 | 0 |
| `chcon` | **SKIPPED** | 0 | 0 | 0 | 2 |
| `chgrp` | **EXACT** | 2 | 0 | 0 | 0 |
| `chmod` | **EXACT** | 3 | 0 | 0 | 0 |
| `chown` | **EXACT** | 2 | 0 | 0 | 0 |
| `chroot` | **EXACT** | 2 | 0 | 0 | 0 |
| `cksum` | **EXACT** | 3 | 0 | 0 | 0 |
| `comm` | **EXACT** | 3 | 0 | 0 | 0 |
| `cp` | **EXACT** | 3 | 0 | 0 | 0 |
| `csplit` | **EXACT** | 2 | 0 | 0 | 0 |
| `cut` | **EXACT** | 4 | 0 | 0 | 0 |
| `date` | **EXACT** | 4 | 0 | 0 | 0 |
| `dd` | **EXACT** | 2 | 0 | 0 | 0 |
| `df` | **EXACT** | 2 | 0 | 0 | 0 |
| `dir` | **EXACT** | 1 | 0 | 0 | 0 |
| `dircolors` | **EXACT** | 2 | 0 | 0 | 0 |
| `dirname` | **EXACT** | 8 | 0 | 0 | 0 |
| `du` | **EXACT** | 2 | 0 | 0 | 0 |
| `echo` | **EXACT** | 4 | 0 | 0 | 0 |
| `env` | **EXACT** | 2 | 0 | 0 | 0 |
| `expand` | **EXACT** | 3 | 0 | 0 | 0 |
| `expr` | **EXACT** | 6 | 0 | 0 | 0 |
| `factor` | **EXACT** | 5 | 0 | 0 | 0 |
| `false` | **EXACT** | 2 | 0 | 0 | 0 |
| `fmt` | **DIFF** | 0 | 0 | 2 | 0 |
| `fold` | **EXACT** | 2 | 0 | 0 | 0 |
| `groups` | **EXACT** | 1 | 0 | 0 | 0 |
| `head` | **EXACT** | 4 | 0 | 0 | 0 |
| `hostid` | **EXACT** | 1 | 0 | 0 | 0 |
| `hostname` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `id` | **EXACT** | 4 | 0 | 0 | 0 |
| `install` | **EXACT** | 1 | 0 | 0 | 0 |
| `join` | **EXACT** | 2 | 0 | 0 | 0 |
| `kill` | **SKIPPED** | 0 | 0 | 0 | 3 |
| `link` | **EXACT** | 2 | 0 | 0 | 0 |
| `ln` | **EXACT** | 2 | 0 | 0 | 0 |
| `logname` | **EXACT** | 1 | 0 | 0 | 0 |
| `ls` | **EXACT** | 5 | 0 | 0 | 0 |
| `md5sum` | **EXACT** | 4 | 0 | 0 | 0 |
| `mkdir` | **EXACT** | 2 | 0 | 0 | 0 |
| `mkfifo` | **EXACT** | 2 | 0 | 0 | 0 |
| `mknod` | **EXACT** | 2 | 0 | 0 | 0 |
| `mktemp` | **EXACT** | 2 | 0 | 0 | 0 |
| `mv` | **EXACT** | 2 | 0 | 0 | 0 |
| `nice` | **EXACT** | 2 | 0 | 0 | 0 |
| `nl` | **EXACT** | 2 | 0 | 0 | 0 |
| `nohup` | **EXACT** | 1 | 0 | 0 | 0 |
| `nproc` | **EXACT** | 2 | 0 | 0 | 0 |
| `numfmt` | **EXACT** | 4 | 0 | 0 | 0 |
| `od` | **EXACT** | 2 | 0 | 0 | 0 |
| `paste` | **EXACT** | 2 | 0 | 0 | 0 |
| `pathchk` | **EXACT** | 3 | 0 | 0 | 0 |
| `pinky` | **EXACT** | 1 | 0 | 0 | 0 |
| `pr` | **EXACT** | 2 | 0 | 0 | 0 |
| `printenv` | **EXACT** | 2 | 0 | 0 | 0 |
| `printf` | **EXACT** | 4 | 0 | 0 | 0 |
| `ptx` | **EXACT** | 1 | 0 | 0 | 0 |
| `pwd` | **EXACT** | 2 | 0 | 0 | 0 |
| `readlink` | **EXACT** | 3 | 0 | 0 | 0 |
| `realpath` | **EXACT** | 2 | 0 | 0 | 0 |
| `rm` | **EXACT** | 4 | 0 | 0 | 0 |
| `rmdir` | **EXACT** | 3 | 0 | 0 | 0 |
| `runcon` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `seq` | **EXACT** | 5 | 0 | 0 | 0 |
| `sha1sum` | **EXACT** | 3 | 0 | 0 | 0 |
| `sha224sum` | **EXACT** | 3 | 0 | 0 | 0 |
| `sha256sum` | **EXACT** | 3 | 0 | 0 | 0 |
| `sha384sum` | **EXACT** | 3 | 0 | 0 | 0 |
| `sha512sum` | **EXACT** | 3 | 0 | 0 | 0 |
| `shred` | **EXACT** | 2 | 0 | 0 | 0 |
| `shuf` | **EXACT** | 2 | 0 | 0 | 0 |
| `sleep` | **EXACT** | 4 | 0 | 0 | 0 |
| `sort` | **EXACT** | 7 | 0 | 0 | 0 |
| `split` | **EXACT** | 2 | 0 | 0 | 0 |
| `stat` | **EXACT** | 3 | 0 | 0 | 0 |
| `stdbuf` | **EXACT** | 1 | 0 | 0 | 0 |
| `stty` | **STDERR_DIFF** | 0 | 1 | 0 | 0 |
| `sum` | **EXACT** | 2 | 0 | 0 | 0 |
| `sync` | **EXACT** | 1 | 0 | 0 | 0 |
| `tac` | **EXACT** | 2 | 0 | 0 | 0 |
| `tail` | **EXACT** | 3 | 0 | 0 | 0 |
| `tee` | **EXACT** | 2 | 0 | 0 | 0 |
| `test` | **EXACT** | 6 | 0 | 0 | 0 |
| `timeout` | **EXACT** | 2 | 0 | 0 | 0 |
| `touch` | **EXACT** | 2 | 0 | 0 | 0 |
| `tr` | **EXACT** | 3 | 0 | 0 | 0 |
| `true` | **EXACT** | 2 | 0 | 0 | 0 |
| `truncate` | **EXACT** | 2 | 0 | 0 | 0 |
| `tsort` | **EXACT** | 2 | 0 | 0 | 0 |
| `tty` | **EXACT** | 2 | 0 | 0 | 0 |
| `uname` | **EXACT** | 3 | 0 | 0 | 0 |
| `unexpand` | **EXACT** | 2 | 0 | 0 | 0 |
| `uniq` | **EXACT** | 5 | 0 | 0 | 0 |
| `unlink` | **EXACT** | 2 | 0 | 0 | 0 |
| `uptime` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `users` | **EXACT** | 1 | 0 | 0 | 0 |
| `vdir` | **DIFF** | 0 | 0 | 1 | 0 |
| `wc` | **EXACT** | 4 | 0 | 0 | 0 |
| `who` | **EXACT** | 1 | 0 | 0 | 0 |
| `whoami` | **EXACT** | 1 | 0 | 0 | 0 |
| `yes` | **EXACT** | 2 | 0 | 0 | 0 |

## Functional Differences (3)

### `fmt` — `wrap-20`
- **Args:** `['-w', '20']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1,2 +1,3 @@
-one two three four
-five six seven eight
+one two three
+four five six
+seven eight

```

### `fmt` — `uniform`
- **Args:** `['-u', '-w', '30']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1,2 @@
-hello world.  second sentence.
+hello world.  second
+sentence.

```

### `vdir` — `basic`
- **Args:** `['-1']`
- **Mismatch:** exit_code (GNU=0, cpp=2), stdout, stderr_presence (GNU=empty, cpp=non-empty)
- **Exit Code:** GNU=`0` vs coreutils-cpp=`2`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1,3 +0,0 @@
-alpha.txt
-beta.log
-sub

```
- **Stderr:**
```text
GNU stderr:

---
coreutils-cpp stderr:
<PROG>: invalid option -- '1'
Try '<PROG> --help' for more information.

```

## Stderr Wording Differences (1)

### `stty` — `not-a-tty`
- **Args:** `[]` (Exit code matched: `1`)
```text
GNU: <PROG>: 'standard input': Inappropriate ioctl for device
CPP: <PROG>: standard input: Inappropriate ioctl for device
```
