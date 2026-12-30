# GNU Coreutils Differential Report — linux

- **Generated:** 2026-12-30 20:47:22 UTC
- **Platform:** `Linux 7.0.0-1018-aws (x86_64)`
- **Reference GNU Coreutils:** `ls (GNU coreutils) 9.4`
- **Sandbox:** POSIX rlimits + isolated workspaces

## Summary

| Metric | Count |
| :--- | ---: |
| Total test cases (across 90 utilities) | 240 |
| Exact match (exit code + stdout + stderr + fs) | 228 |
| Functional match (stderr wording differs only) | 5 |
| Functional differences (exit code / stdout / stderr presence / fs) | 5 |
| Skipped (OS-specific or reference binary unavailable) | 2 |

## Per-Utility Parity Matrix (90 / 90)

| Utility | Status | Exact | Stderr Wording | Diffs | Skipped |
| :--- | :--- | ---: | ---: | ---: | ---: |
| `base64` | **EXACT** | 4 | 0 | 0 | 0 |
| `basename` | **EXACT** | 6 | 0 | 0 | 0 |
| `cat` | **EXACT** | 6 | 0 | 0 | 0 |
| `chcon` | **EXACT** | 2 | 0 | 0 | 0 |
| `chgrp` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
| `chmod` | **EXACT** | 3 | 0 | 0 | 0 |
| `chown` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
| `chroot` | **SKIPPED** | 0 | 0 | 0 | 2 |
| `cksum` | **EXACT** | 3 | 0 | 0 | 0 |
| `comm` | **EXACT** | 3 | 0 | 0 | 0 |
| `cp` | **EXACT** | 3 | 0 | 0 | 0 |
| `csplit` | **EXACT** | 2 | 0 | 0 | 0 |
| `cut` | **EXACT** | 4 | 0 | 0 | 0 |
| `date` | **EXACT** | 4 | 0 | 0 | 0 |
| `dd` | **EXACT** | 2 | 0 | 0 | 0 |
| `df` | **EXACT** | 2 | 0 | 0 | 0 |
| `dirname` | **EXACT** | 8 | 0 | 0 | 0 |
| `du` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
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
| `hostname` | **EXACT** | 1 | 0 | 0 | 0 |
| `id` | **EXACT** | 4 | 0 | 0 | 0 |
| `install` | **EXACT** | 1 | 0 | 0 | 0 |
| `join` | **EXACT** | 2 | 0 | 0 | 0 |
| `kill` | **DIFF** | 2 | 0 | 1 | 0 |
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
| `ptx` | **DIFF** | 0 | 0 | 1 | 0 |
| `pwd` | **EXACT** | 2 | 0 | 0 | 0 |
| `readlink` | **EXACT** | 3 | 0 | 0 | 0 |
| `realpath` | **EXACT** | 2 | 0 | 0 | 0 |
| `rm` | **EXACT** | 4 | 0 | 0 | 0 |
| `rmdir` | **EXACT** | 3 | 0 | 0 | 0 |
| `runcon` | **EXACT** | 1 | 0 | 0 | 0 |
| `seq` | **EXACT** | 5 | 0 | 0 | 0 |
| `shred` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
| `shuf` | **EXACT** | 2 | 0 | 0 | 0 |
| `sleep` | **EXACT** | 4 | 0 | 0 | 0 |
| `sort` | **EXACT** | 7 | 0 | 0 | 0 |
| `split` | **EXACT** | 2 | 0 | 0 | 0 |
| `stat` | **STDERR_DIFF** | 2 | 1 | 0 | 0 |
| `sum` | **EXACT** | 2 | 0 | 0 | 0 |
| `tac` | **EXACT** | 2 | 0 | 0 | 0 |
| `tail` | **EXACT** | 3 | 0 | 0 | 0 |
| `tee` | **EXACT** | 2 | 0 | 0 | 0 |
| `timeout` | **EXACT** | 2 | 0 | 0 | 0 |
| `touch` | **EXACT** | 2 | 0 | 0 | 0 |
| `tr` | **EXACT** | 3 | 0 | 0 | 0 |
| `true` | **EXACT** | 2 | 0 | 0 | 0 |
| `truncate` | **EXACT** | 2 | 0 | 0 | 0 |
| `tsort` | **EXACT** | 2 | 0 | 0 | 0 |
| `tty` | **EXACT** | 2 | 0 | 0 | 0 |
| `uname` | **DIFF** | 2 | 0 | 1 | 0 |
| `unexpand` | **EXACT** | 2 | 0 | 0 | 0 |
| `uniq` | **EXACT** | 5 | 0 | 0 | 0 |
| `unlink` | **EXACT** | 2 | 0 | 0 | 0 |
| `uptime` | **EXACT** | 1 | 0 | 0 | 0 |
| `wc` | **EXACT** | 4 | 0 | 0 | 0 |
| `who` | **EXACT** | 1 | 0 | 0 | 0 |
| `whoami` | **EXACT** | 1 | 0 | 0 | 0 |
| `yes` | **EXACT** | 2 | 0 | 0 | 0 |

## Functional Differences (5)

### `fmt` — `wrap-20`
- **Args:** `['-w', '20']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1,3 +1,2 @@
-one two three
-four five six
-seven eight
+one two three four
+five six seven eight

```

### `fmt` — `uniform`
- **Args:** `['-u', '-w', '30']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1,2 +1 @@
-hello world.  second
-sentence.
+hello world.  second sentence.

```

### `kill` — `invalid-sig`
- **Args:** `['-l', 'NOTASIGNAL']`
- **Mismatch:** exit_code (GNU=0, cpp=1)
- **Exit Code:** GNU=`0` vs coreutils-cpp=`1`
- **Stderr:**
```text
GNU stderr:
<PROG>: unknown signal name NOTASIGNAL

---
coreutils-cpp stderr:
<PROG>: NOTASIGNAL: invalid signal

```

### `ptx` — `basic`
- **Args:** `['-w', '40']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1,3 +1,3 @@
-          modern cpp   coreutils
-              modern   cpp coreutils
-   coreutils           modern cpp
+       modern cpp   coreutils
+           modern   cpp coreutils
+                    modern cpp coreutils

```

### `uname` — `all`
- **Args:** `['-a']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-Linux ip-10-0-132-165 7.0.0-1018-aws #19~24.04.1-Ubuntu SMP PREEMPT Thu Nov 12 17:17:32 UTC 2026 x86_64 x86_64 x86_64 GNU/Linux
+Linux ip-10-0-132-165 7.0.0-1018-aws #19~24.04.1-Ubuntu SMP PREEMPT Thu Nov 12 17:17:32 UTC 2026 x86_64 GNU/Linux

```

## Stderr Wording Differences (5)

### `chgrp` — `missing-file`
- **Args:** `['0', 'nonexistent_xyz']` (Exit code matched: `1`)
```text
GNU: <PROG>: cannot access 'nonexistent_xyz': No such file or directory
CPP: <PROG>: cannot access 'nonexistent_xyz': cannot stat 'nonexistent_xyz': No such file or directory
```

### `chown` — `missing-file`
- **Args:** `['0:0', 'nonexistent_xyz']` (Exit code matched: `1`)
```text
GNU: <PROG>: cannot access 'nonexistent_xyz': No such file or directory
CPP: <PROG>: cannot access 'nonexistent_xyz': cannot stat 'nonexistent_xyz': No such file or directory
```

### `du` — `missing`
- **Args:** `['nonexistent_xyz']` (Exit code matched: `1`)
```text
GNU: <PROG>: cannot access 'nonexistent_xyz': No such file or directory
CPP: <PROG>: cannot access 'nonexistent_xyz': cannot stat 'nonexistent_xyz': No such file or directory
```

### `shred` — `missing`
- **Args:** `['nonexistent_xyz']` (Exit code matched: `1`)
```text
GNU: <PROG>: nonexistent_xyz: failed to open for writing: No such file or directory
CPP: <PROG>: nonexistent_xyz: failed to open for writing: cannot stat 'nonexistent_xyz': No such file or directory
```

### `stat` — `missing`
- **Args:** `['nonexistent_xyz']` (Exit code matched: `1`)
```text
GNU: <PROG>: cannot statx 'nonexistent_xyz': No such file or directory
CPP: <PROG>: cannot stat 'nonexistent_xyz': No such file or directory
```
