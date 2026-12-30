# GNU Coreutils Differential Report — windows

- **Generated:** 2026-12-30 21:31:30 UTC
- **Platform:** `Windows 2025Server (AMD64)`
- **Reference GNU Coreutils:** `ls (GNU coreutils) 9.0`
- **Sandbox:** Windows isolated process groups + workspaces

## Summary

| Metric | Count |
| :--- | ---: |
| Total test cases (across 90 utilities) | 240 |
| Exact match (exit code + stdout + stderr + fs) | 168 |
| Functional match (stderr wording differs only) | 35 |
| Functional differences (exit code / stdout / stderr presence / fs) | 22 |
| Skipped (OS-specific or reference binary unavailable) | 15 |

## Per-Utility Parity Matrix (90 / 90)

| Utility | Status | Exact | Stderr Wording | Diffs | Skipped |
| :--- | :--- | ---: | ---: | ---: | ---: |
| `base64` | **STDERR_DIFF** | 3 | 1 | 0 | 0 |
| `basename` | **STDERR_DIFF** | 5 | 1 | 0 | 0 |
| `cat` | **STDERR_DIFF** | 5 | 1 | 0 | 0 |
| `chcon` | **STDERR_DIFF** | 0 | 2 | 0 | 0 |
| `chgrp` | **STDERR_DIFF** | 0 | 1 | 0 | 1 |
| `chmod` | **STDERR_DIFF** | 0 | 1 | 0 | 2 |
| `chown` | **STDERR_DIFF** | 0 | 1 | 0 | 1 |
| `chroot` | **STDERR_DIFF** | 0 | 2 | 0 | 0 |
| `cksum` | **EXACT** | 3 | 0 | 0 | 0 |
| `comm` | **EXACT** | 3 | 0 | 0 | 0 |
| `cp` | **STDERR_DIFF** | 2 | 1 | 0 | 0 |
| `csplit` | **EXACT** | 2 | 0 | 0 | 0 |
| `cut` | **EXACT** | 4 | 0 | 0 | 0 |
| `date` | **STDERR_DIFF** | 3 | 1 | 0 | 0 |
| `dd` | **EXACT** | 2 | 0 | 0 | 0 |
| `df` | **DIFF** | 1 | 0 | 1 | 0 |
| `dirname` | **STDERR_DIFF** | 7 | 1 | 0 | 0 |
| `du` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
| `echo` | **EXACT** | 4 | 0 | 0 | 0 |
| `env` | **EXACT** | 2 | 0 | 0 | 0 |
| `expand` | **EXACT** | 3 | 0 | 0 | 0 |
| `expr` | **DIFF** | 4 | 1 | 1 | 0 |
| `factor` | **DIFF** | 3 | 1 | 1 | 0 |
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
| `link` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
| `ln` | **EXACT** | 1 | 0 | 0 | 1 |
| `logname` | **EXACT** | 1 | 0 | 0 | 0 |
| `ls` | **STDERR_DIFF** | 4 | 1 | 0 | 0 |
| `md5sum` | **DIFF** | 2 | 0 | 2 | 0 |
| `mkdir` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
| `mkfifo` | **STDERR_DIFF** | 0 | 1 | 0 | 1 |
| `mknod` | **STDERR_DIFF** | 0 | 1 | 0 | 1 |
| `mktemp` | **DIFF** | 0 | 1 | 1 | 0 |
| `mv` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
| `nice` | **DIFF** | 1 | 0 | 1 | 0 |
| `nl` | **EXACT** | 2 | 0 | 0 | 0 |
| `nohup` | **DIFF** | 0 | 0 | 1 | 0 |
| `nproc` | **EXACT** | 2 | 0 | 0 | 0 |
| `numfmt` | **EXACT** | 4 | 0 | 0 | 0 |
| `od` | **EXACT** | 2 | 0 | 0 | 0 |
| `paste` | **EXACT** | 2 | 0 | 0 | 0 |
| `pathchk` | **STDERR_DIFF** | 1 | 2 | 0 | 0 |
| `pinky` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `pr` | **EXACT** | 2 | 0 | 0 | 0 |
| `printenv` | **EXACT** | 2 | 0 | 0 | 0 |
| `printf` | **DIFF** | 2 | 0 | 2 | 0 |
| `ptx` | **EXACT** | 1 | 0 | 0 | 0 |
| `pwd` | **DIFF** | 0 | 0 | 2 | 0 |
| `readlink` | **SKIPPED** | 0 | 0 | 0 | 3 |
| `realpath` | **DIFF** | 0 | 0 | 1 | 1 |
| `rm` | **STDERR_DIFF** | 3 | 1 | 0 | 0 |
| `rmdir` | **STDERR_DIFF** | 2 | 1 | 0 | 0 |
| `runcon` | **DIFF** | 0 | 0 | 1 | 0 |
| `seq` | **EXACT** | 5 | 0 | 0 | 0 |
| `shred` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
| `shuf` | **EXACT** | 2 | 0 | 0 | 0 |
| `sleep` | **STDERR_DIFF** | 2 | 2 | 0 | 0 |
| `sort` | **STDERR_DIFF** | 6 | 1 | 0 | 0 |
| `split` | **EXACT** | 2 | 0 | 0 | 0 |
| `stat` | **STDERR_DIFF** | 2 | 1 | 0 | 0 |
| `sum` | **EXACT** | 2 | 0 | 0 | 0 |
| `tac` | **EXACT** | 2 | 0 | 0 | 0 |
| `tail` | **DIFF** | 1 | 0 | 2 | 0 |
| `tee` | **EXACT** | 2 | 0 | 0 | 0 |
| `timeout` | **EXACT** | 2 | 0 | 0 | 0 |
| `touch` | **EXACT** | 2 | 0 | 0 | 0 |
| `tr` | **EXACT** | 3 | 0 | 0 | 0 |
| `true` | **EXACT** | 2 | 0 | 0 | 0 |
| `truncate` | **EXACT** | 2 | 0 | 0 | 0 |
| `tsort` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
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

## Functional Differences (22)

### `df` — `bad-path`
- **Args:** `['nonexistent_xyz']`
- **Mismatch:** exit_code (GNU=1, cpp=0), stdout, stderr_presence (GNU=non-empty, cpp=empty)
- **Exit Code:** GNU=`1` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -0,0 +1,2 @@
+Filesystem 1K-blocks      Used Available Use% Mounted on
+C:\        157167596 128229576  28938020  82% C:\

```
- **Stderr:**
```text
GNU stderr:
/usr/bin/df: nonexistent_xyz: No such file or directory

---
coreutils-cpp stderr:

```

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
Try '/usr/bin/factor --help' for more information.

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
/usr/bin/groups: cannot find name for group ID 197121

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
/usr/bin/id: cannot find name for group ID 197121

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

### `nohup` — `echo`
- **Args:** `['{BIN_ECHO}', 'ok_nohup']`
- **Mismatch:** stderr_presence (GNU=empty, cpp=non-empty)
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stderr:**
```text
GNU stderr:

---
coreutils-cpp stderr:
<PROG>: ignoring input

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
/usr/bin/printf: 'A': expected a numeric value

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
-/c/Users/runneradmin/AppData/Local/Temp/coreutils_gnudiff_sandbox_a5pvlgtj/c0155_pwd/gnu/work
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
-/c/Users/runneradmin/AppData/Local/Temp/coreutils_gnudiff_sandbox_a5pvlgtj/c0156_pwd/gnu/work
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
Try '/usr/bin/runcon --help' for more information.

---
coreutils-cpp stderr:
<PROG>: unrecognized option '--definitely-invalid-opt'
Try '<PROG> --help' for more information.

```

### `tail` — `lines-2`
- **Args:** `['-n', '2']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1,2 +0,0 @@
-3
-4

```

### `tail` — `bytes-4`
- **Args:** `['-c', '4']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-defg+abcdefg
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

## Stderr Wording Differences (35)

### `base64` — `invalid-decode`
- **Args:** `['-d']` (Exit code matched: `1`)
```text
GNU: /usr/bin/base64: invalid input
CPP: <PROG>: invalid input
```

### `basename` — `missing-operand`
- **Args:** `[]` (Exit code matched: `1`)
```text
GNU: /usr/bin/basename: missing operand
Try '/usr/bin/basename --help' for more information.
CPP: <PROG>: missing operand
Try '<PROG> --help' for more information.
```

### `cat` — `missing-file`
- **Args:** `['nonexistent_xyz']` (Exit code matched: `1`)
```text
GNU: /usr/bin/cat: nonexistent_xyz: No such file or directory
CPP: <PROG>: nonexistent_xyz: No such file or directory
```

### `chcon` — `missing-operand`
- **Args:** `[]` (Exit code matched: `1`)
```text
GNU: /usr/bin/chcon: missing operand
Try '/usr/bin/chcon --help' for more information.
CPP: <PROG>: missing operand
Try '<PROG> --help' for more information.
```

### `chcon` — `bad-option`
- **Args:** `['--definitely-invalid-opt']` (Exit code matched: `1`)
```text
GNU: <PROG>: unknown option -- definitely-invalid-opt
Try '/usr/bin/chcon --help' for more information.
CPP: <PROG>: unrecognized option '--definitely-invalid-opt'
Try '<PROG> --help' for more information.
```

### `chgrp` — `missing-operand`
- **Args:** `[]` (Exit code matched: `1`)
```text
GNU: /usr/bin/chgrp: missing operand
Try '/usr/bin/chgrp --help' for more information.
CPP: <PROG>: missing operand
Try '<PROG> --help' for more information.
```

### `chmod` — `invalid-mode`
- **Args:** `['zzz', 'f.txt']` (Exit code matched: `1`)
```text
GNU: /usr/bin/chmod: invalid mode: 'zzz'
Try '/usr/bin/chmod --help' for more information.
CPP: <PROG>: invalid mode: 'zzz'
Try '<PROG> --help' for more information.
```

### `chown` — `missing-operand`
- **Args:** `[]` (Exit code matched: `1`)
```text
GNU: /usr/bin/chown: missing operand
Try '/usr/bin/chown --help' for more information.
CPP: <PROG>: missing operand
Try '<PROG> --help' for more information.
```

### `chroot` — `missing-operand`
- **Args:** `[]` (Exit code matched: `125`)
```text
GNU: /usr/bin/chroot: missing operand
Try '/usr/bin/chroot --help' for more information.
CPP: <PROG>: missing operand
Try '<PROG> --help' for more information.
```

### `chroot` — `bad-option`
- **Args:** `['--definitely-invalid-opt']` (Exit code matched: `125`)
```text
GNU: <PROG>: unknown option -- definitely-invalid-opt
Try '/usr/bin/chroot --help' for more information.
CPP: <PROG>: unrecognized option '--definitely-invalid-opt'
Try '<PROG> --help' for more information.
```

### `cp` — `missing-dest`
- **Args:** `['only_one']` (Exit code matched: `1`)
```text
GNU: /usr/bin/cp: missing destination file operand after 'only_one'
Try '/usr/bin/cp --help' for more information.
CPP: <PROG>: missing destination file operand after 'only_one'
Try '<PROG> --help' for more information.
```

### `date` — `invalid`
- **Args:** `['-d', 'not_a_date_xyz']` (Exit code matched: `1`)
```text
GNU: /usr/bin/date: invalid date 'not_a_date_xyz'
CPP: <PROG>: invalid date 'not_a_date_xyz'
```

### `dirname` — `missing-operand`
- **Args:** `[]` (Exit code matched: `1`)
```text
GNU: /usr/bin/dirname: missing operand
Try '/usr/bin/dirname --help' for more information.
CPP: <PROG>: missing operand
Try '<PROG> --help' for more information.
```

### `du` — `missing`
- **Args:** `['nonexistent_xyz']` (Exit code matched: `1`)
```text
GNU: /usr/bin/du: cannot access 'nonexistent_xyz': No such file or directory
CPP: <PROG>: cannot access 'nonexistent_xyz': No such file or directory
```

### `expr` — `div-zero`
- **Args:** `['1', '/', '0']` (Exit code matched: `2`)
```text
GNU: /usr/bin/expr: division by zero
CPP: <PROG>: division by zero
```

### `factor` — `invalid`
- **Args:** `['abc']` (Exit code matched: `1`)
```text
GNU: /usr/bin/factor: 'abc' is not a valid positive integer
CPP: <PROG>: 'abc' is not a valid positive integer
```

### `kill` — `invalid-sig`
- **Args:** `['-l', 'NOTASIGNAL']` (Exit code matched: `1`)
```text
GNU: <PROG>: unknown signal: NOTASIGNAL
Try '<PROG> --help' for more information.
CPP: <PROG>: NOTASIGNAL: invalid signal
```

### `link` — `missing-operand`
- **Args:** `['a.txt']` (Exit code matched: `1`)
```text
GNU: /usr/bin/link: missing operand after 'a.txt'
Try '/usr/bin/link --help' for more information.
CPP: <PROG>: missing operand after 'a.txt'
Try '<PROG> --help' for more information.
```

### `ls` — `missing`
- **Args:** `['nonexistent_xyz']` (Exit code matched: `2`)
```text
GNU: /usr/bin/ls: cannot access 'nonexistent_xyz': No such file or directory
CPP: <PROG>: cannot access 'nonexistent_xyz': No such file or directory
```

### `mkdir` — `existing-err`
- **Args:** `['d']` (Exit code matched: `1`)
```text
GNU: /usr/bin/mkdir: cannot create directory 'd': File exists
CPP: <PROG>: cannot create directory 'd': File exists
```

### `mkfifo` — `missing-operand`
- **Args:** `[]` (Exit code matched: `1`)
```text
GNU: /usr/bin/mkfifo: missing operand
Try '/usr/bin/mkfifo --help' for more information.
CPP: <PROG>: missing operand
Try '<PROG> --help' for more information.
```

### `mknod` — `missing-operand`
- **Args:** `[]` (Exit code matched: `1`)
```text
GNU: /usr/bin/mknod: missing operand
Try '/usr/bin/mknod --help' for more information.
CPP: <PROG>: missing operand
Try '<PROG> --help' for more information.
```

### `mktemp` — `invalid-template`
- **Args:** `['no_x_here']` (Exit code matched: `1`)
```text
GNU: /usr/bin/mktemp: too few X's in template 'no_x_here'
CPP: <PROG>: too few X's in template 'no_x_here'
```

### `mv` — `missing`
- **Args:** `['nonexistent_xyz', 'dst']` (Exit code matched: `1`)
```text
GNU: /usr/bin/mv: cannot stat 'nonexistent_xyz': No such file or directory
CPP: <PROG>: cannot stat 'nonexistent_xyz': No such file or directory
```

### `pathchk` — `leading-dash`
- **Args:** `['-P', '-bad']` (Exit code matched: `1`)
```text
GNU: <PROG>: unknown option -- b
Try '/usr/bin/pathchk --help' for more information.
CPP: <PROG>: invalid option -- 'b'
Try '<PROG> --help' for more information.
```

### `pathchk` — `empty`
- **Args:** `['-P', '']` (Exit code matched: `1`)
```text
GNU: /usr/bin/pathchk: empty file name
CPP: <PROG>: empty file name
```

### `rm` — `missing-no-f`
- **Args:** `['nonexistent_xyz']` (Exit code matched: `1`)
```text
GNU: /usr/bin/rm: cannot remove 'nonexistent_xyz': No such file or directory
CPP: <PROG>: cannot remove 'nonexistent_xyz': No such file or directory
```

### `rmdir` — `non-empty`
- **Args:** `['d']` (Exit code matched: `1`)
```text
GNU: /usr/bin/rmdir: failed to remove 'd': Directory not empty
CPP: <PROG>: failed to remove 'd': error 145
```

### `shred` — `missing`
- **Args:** `['nonexistent_xyz']` (Exit code matched: `1`)
```text
GNU: /usr/bin/shred: nonexistent_xyz: failed to open for writing: No such file or directory
CPP: <PROG>: nonexistent_xyz: failed to open for writing: No such file or directory
```

### `sleep` — `invalid`
- **Args:** `['not_a_duration']` (Exit code matched: `1`)
```text
GNU: /usr/bin/sleep: invalid time interval 'not_a_duration'
Try '/usr/bin/sleep --help' for more information.
CPP: <PROG>: invalid time interval 'not_a_duration'
Try '<PROG> --help' for more information.
```

### `sleep` — `missing-operand`
- **Args:** `[]` (Exit code matched: `1`)
```text
GNU: /usr/bin/sleep: missing operand
Try '/usr/bin/sleep --help' for more information.
CPP: <PROG>: missing operand
Try '<PROG> --help' for more information.
```

### `sort` — `check-unsorted`
- **Args:** `['-c']` (Exit code matched: `1`)
```text
GNU: /usr/bin/sort: -:2: disorder: a
CPP: <PROG>: -:2: disorder: a
```

### `stat` — `missing`
- **Args:** `['nonexistent_xyz']` (Exit code matched: `1`)
```text
GNU: /usr/bin/stat: cannot stat 'nonexistent_xyz': No such file or directory
CPP: <PROG>: cannot stat 'nonexistent_xyz': No such file or directory
```

### `tsort` — `odd-tokens`
- **Args:** `[]` (Exit code matched: `1`)
```text
GNU: /usr/bin/tsort: -: input contains an odd number of tokens
CPP: <PROG>: -: input contains an odd number of tokens
```

### `unlink` — `missing`
- **Args:** `['nonexistent_xyz']` (Exit code matched: `1`)
```text
GNU: /usr/bin/unlink: cannot unlink 'nonexistent_xyz': No such file or directory
CPP: <PROG>: cannot unlink 'nonexistent_xyz': The system cannot find the file specified.
```
