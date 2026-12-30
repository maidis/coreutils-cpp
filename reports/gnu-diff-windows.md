# GNU Coreutils Differential Report — windows

- **Generated:** 2026-12-30 21:41:42 UTC
- **Platform:** `Windows 2025Server (AMD64)`
- **Reference GNU Coreutils:** `ls (GNU coreutils) 9.0`
- **Sandbox:** Windows isolated process groups + workspaces

## Summary

| Metric | Count |
| :--- | ---: |
| Total test cases (across 90 utilities) | 240 |
| Exact match (exit code + stdout + stderr + fs) | 202 |
| Functional match (stderr wording differs only) | 5 |
| Functional differences (exit code / stdout / stderr presence / fs) | 18 |
| Skipped (OS-specific or reference binary unavailable) | 15 |

## Per-Utility Parity Matrix (90 / 90)

| Utility | Status | Exact | Stderr Wording | Diffs | Skipped |
| :--- | :--- | ---: | ---: | ---: | ---: |
| `base64` | **EXACT** | 4 | 0 | 0 | 0 |
| `basename` | **EXACT** | 6 | 0 | 0 | 0 |
| `cat` | **EXACT** | 6 | 0 | 0 | 0 |
| `chcon` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
| `chgrp` | **EXACT** | 1 | 0 | 0 | 1 |
| `chmod` | **EXACT** | 1 | 0 | 0 | 2 |
| `chown` | **EXACT** | 1 | 0 | 0 | 1 |
| `chroot` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
| `cksum` | **EXACT** | 3 | 0 | 0 | 0 |
| `comm` | **EXACT** | 3 | 0 | 0 | 0 |
| `cp` | **EXACT** | 3 | 0 | 0 | 0 |
| `csplit` | **EXACT** | 2 | 0 | 0 | 0 |
| `cut` | **EXACT** | 4 | 0 | 0 | 0 |
| `date` | **EXACT** | 4 | 0 | 0 | 0 |
| `dd` | **EXACT** | 2 | 0 | 0 | 0 |
| `df` | **EXACT** | 2 | 0 | 0 | 0 |
| `dirname` | **EXACT** | 8 | 0 | 0 | 0 |
| `du` | **EXACT** | 2 | 0 | 0 | 0 |
| `echo` | **EXACT** | 4 | 0 | 0 | 0 |
| `env` | **EXACT** | 2 | 0 | 0 | 0 |
| `expand` | **EXACT** | 3 | 0 | 0 | 0 |
| `expr` | **DIFF** | 5 | 0 | 1 | 0 |
| `factor` | **DIFF** | 4 | 0 | 1 | 0 |
| `false` | **EXACT** | 2 | 0 | 0 | 0 |
| `fmt` | **EXACT** | 2 | 0 | 0 | 0 |
| `fold` | **EXACT** | 2 | 0 | 0 | 0 |
| `groups` | **DIFF** | 0 | 0 | 1 | 0 |
| `head` | **EXACT** | 4 | 0 | 0 | 0 |
| `hostid` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `hostname` | **EXACT** | 1 | 0 | 0 | 0 |
| `id` | **DIFF** | 1 | 0 | 3 | 0 |
| `install` | **EXACT** | 1 | 0 | 0 | 0 |
| `join` | **EXACT** | 2 | 0 | 0 | 0 |
| `kill` | **STDERR_DIFF** | 2 | 1 | 0 | 0 |
| `link` | **EXACT** | 2 | 0 | 0 | 0 |
| `ln` | **EXACT** | 1 | 0 | 0 | 1 |
| `logname` | **EXACT** | 1 | 0 | 0 | 0 |
| `ls` | **EXACT** | 5 | 0 | 0 | 0 |
| `md5sum` | **DIFF** | 2 | 0 | 2 | 0 |
| `mkdir` | **EXACT** | 2 | 0 | 0 | 0 |
| `mkfifo` | **EXACT** | 1 | 0 | 0 | 1 |
| `mknod` | **EXACT** | 1 | 0 | 0 | 1 |
| `mktemp` | **DIFF** | 1 | 0 | 1 | 0 |
| `mv` | **EXACT** | 2 | 0 | 0 | 0 |
| `nice` | **DIFF** | 1 | 0 | 1 | 0 |
| `nl` | **EXACT** | 2 | 0 | 0 | 0 |
| `nohup` | **EXACT** | 1 | 0 | 0 | 0 |
| `nproc` | **EXACT** | 2 | 0 | 0 | 0 |
| `numfmt` | **EXACT** | 4 | 0 | 0 | 0 |
| `od` | **EXACT** | 2 | 0 | 0 | 0 |
| `paste` | **EXACT** | 2 | 0 | 0 | 0 |
| `pathchk` | **STDERR_DIFF** | 2 | 1 | 0 | 0 |
| `pinky` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `pr` | **EXACT** | 2 | 0 | 0 | 0 |
| `printenv` | **EXACT** | 2 | 0 | 0 | 0 |
| `printf` | **DIFF** | 2 | 0 | 2 | 0 |
| `ptx` | **EXACT** | 1 | 0 | 0 | 0 |
| `pwd` | **DIFF** | 0 | 0 | 2 | 0 |
| `readlink` | **SKIPPED** | 0 | 0 | 0 | 3 |
| `realpath` | **DIFF** | 0 | 0 | 1 | 1 |
| `rm` | **EXACT** | 4 | 0 | 0 | 0 |
| `rmdir` | **EXACT** | 3 | 0 | 0 | 0 |
| `runcon` | **DIFF** | 0 | 0 | 1 | 0 |
| `seq` | **EXACT** | 5 | 0 | 0 | 0 |
| `shred` | **EXACT** | 2 | 0 | 0 | 0 |
| `shuf` | **EXACT** | 2 | 0 | 0 | 0 |
| `sleep` | **EXACT** | 4 | 0 | 0 | 0 |
| `sort` | **EXACT** | 7 | 0 | 0 | 0 |
| `split` | **EXACT** | 2 | 0 | 0 | 0 |
| `stat` | **EXACT** | 3 | 0 | 0 | 0 |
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
| `uname` | **DIFF** | 1 | 0 | 2 | 0 |
| `unexpand` | **EXACT** | 2 | 0 | 0 | 0 |
| `uniq` | **EXACT** | 5 | 0 | 0 | 0 |
| `unlink` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
| `uptime` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `wc` | **EXACT** | 4 | 0 | 0 | 0 |
| `who` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `whoami` | **EXACT** | 1 | 0 | 0 | 0 |
| `yes` | **EXACT** | 2 | 0 | 0 | 0 |

## Functional Differences (18)

### `expr` — `regex-group`
- **Args:** `['foobar', ':', 'foo\\(.*\\)']`
- **Mismatch:** exit_code (GNU=1, cpp=0), stdout
- **Exit Code:** GNU=`1` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-0
+bar

```

### `factor` — `exponents`
- **Args:** `['-h', '360']`
- **Mismatch:** exit_code (GNU=1, cpp=0), stdout, stderr_presence (GNU=non-empty, cpp=empty)
- **Exit Code:** GNU=`1` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -0,0 +1 @@
+360: 2^3 3^2 5

```
- **Stderr:**
```text
GNU stderr:
<PROG>: unknown option -- h
Try '<PROG> --help' for more information.

---
coreutils-cpp stderr:

```

### `groups` — `current`
- **Args:** `[]`
- **Mismatch:** exit_code (GNU=1, cpp=0), stderr_presence (GNU=non-empty, cpp=empty)
- **Exit Code:** GNU=`1` vs coreutils-cpp=`0`
- **Stderr:**
```text
GNU stderr:
<PROG>: cannot find name for group ID 197121

---
coreutils-cpp stderr:

```

### `id` — `uid`
- **Args:** `['-u']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-197108
+0

```

### `id` — `gid`
- **Args:** `['-g']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-197121
+0

```

### `id` — `group-name`
- **Args:** `['-gn']`
- **Mismatch:** exit_code (GNU=1, cpp=0), stdout, stderr_presence (GNU=non-empty, cpp=empty)
- **Exit Code:** GNU=`1` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-197121
+Users

```
- **Stderr:**
```text
GNU stderr:
<PROG>: cannot find name for group ID 197121

---
coreutils-cpp stderr:

```

### `md5sum` — `stdin`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-b1946ac92492d2347c6235b4d2611184 *-
+b1946ac92492d2347c6235b4d2611184  -

```

### `md5sum` — `empty`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-d41d8cd98f00b204e9800998ecf8427e *-
+d41d8cd98f00b204e9800998ecf8427e  -

```

### `mktemp` — `dry-run`
- **Args:** `['-u', '-p', '{WORK}', 'cu.XXXXXX']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-<WORK>/cu.<RAND>
+<WORK>\cu.<RAND>

```

### `nice` — `print`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-8
+10

```

### `printf` — `repeat-fmt`
- **Args:** `['%s=%04d\n', 'x', '7', 'y', '42']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1,2 @@
-x=0007y=0042+x=0007
+y=0042

```

### `printf` — `char-const`
- **Args:** `['%d\n', "'A"]`
- **Mismatch:** exit_code (GNU=1, cpp=0), stdout, stderr_presence (GNU=non-empty, cpp=empty)
- **Exit Code:** GNU=`1` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-0+65

```
- **Stderr:**
```text
GNU stderr:
<PROG>: 'A': expected a numeric value

---
coreutils-cpp stderr:

```

### `pwd` — `physical`
- **Args:** `['-P']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-/c/Users/runneradmin/AppData/Local/Temp/coreutils_gnudiff_sandbox_exwxr1mq/c0155_pwd/gnu/work
+<WORK>

```

### `pwd` — `logical`
- **Args:** `['-L']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-/c/Users/runneradmin/AppData/Local/Temp/coreutils_gnudiff_sandbox_exwxr1mq/c0156_pwd/gnu/work
+<WORK>

```

### `realpath` — `relative-to`
- **Args:** `['--relative-to=.', 'a/b/c']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-a/b/c
+a\b\c

```

### `runcon` — `bad-option`
- **Args:** `['--definitely-invalid-opt']`
- **Mismatch:** exit_code (GNU=1, cpp=125)
- **Exit Code:** GNU=`1` vs coreutils-cpp=`125`
- **Stderr:**
```text
GNU stderr:
<PROG>: unknown option -- definitely-invalid-opt
Try '<PROG> --help' for more information.

---
coreutils-cpp stderr:
<PROG>: unrecognized option '--definitely-invalid-opt'
Try '<PROG> --help' for more information.

```

### `uname` — `kernel-name`
- **Args:** `['-s']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-MSYS_NT-10.0-26100
+Windows_NT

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
-MSYS_NT-10.0-26100 runnervm8z2it 3.6.12-d25c02bd.x86_64 2026-11-13 15:51 UTC x86_64 Msys
+Windows_NT runnervm8z2it 10.0 Windows x86_64 Windows

```

## Stderr Wording Differences (5)

### `chcon` — `bad-option`
- **Args:** `['--definitely-invalid-opt']` (Exit code matched: `1`)
```text
GNU: <PROG>: unknown option -- definitely-invalid-opt
Try '<PROG> --help' for more information.
CPP: <PROG>: unrecognized option '--definitely-invalid-opt'
Try '<PROG> --help' for more information.
```

### `chroot` — `bad-option`
- **Args:** `['--definitely-invalid-opt']` (Exit code matched: `125`)
```text
GNU: <PROG>: unknown option -- definitely-invalid-opt
Try '<PROG> --help' for more information.
CPP: <PROG>: unrecognized option '--definitely-invalid-opt'
Try '<PROG> --help' for more information.
```

### `kill` — `invalid-sig`
- **Args:** `['-l', 'NOTASIGNAL']` (Exit code matched: `1`)
```text
GNU: <PROG>: unknown signal: NOTASIGNAL
Try '<PROG> --help' for more information.
CPP: <PROG>: NOTASIGNAL: invalid signal
```

### `pathchk` — `leading-dash`
- **Args:** `['-P', '-bad']` (Exit code matched: `1`)
```text
GNU: <PROG>: unknown option -- b
Try '<PROG> --help' for more information.
CPP: <PROG>: invalid option -- 'b'
Try '<PROG> --help' for more information.
```

### `unlink` — `missing`
- **Args:** `['nonexistent_xyz']` (Exit code matched: `1`)
```text
GNU: <PROG>: cannot unlink 'nonexistent_xyz': No such file or directory
CPP: <PROG>: cannot unlink 'nonexistent_xyz': The system cannot find the file specified.
```
