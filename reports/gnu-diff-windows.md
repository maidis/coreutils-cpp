# GNU Coreutils Differential Report — windows

- **Generated:** 2026-12-30 22:58:41 UTC
- **Platform:** `Windows 2025Server (AMD64)`
- **Reference GNU Coreutils:** `ls (GNU coreutils) 9.0`
- **Sandbox:** Windows isolated process groups + workspaces

## Summary

| Metric | Count |
| :--- | ---: |
| Total test cases (across 107 utilities) | 281 |
| Exact match (exit code + stdout + stderr + fs) | 225 |
| Functional match (stderr wording differs only) | 5 |
| Functional differences (exit code / stdout / stderr presence / fs) | 33 |
| Skipped (OS-specific or reference binary unavailable) | 18 |

## Per-Utility Parity Matrix (107 / 107)

| Utility | Status | Exact | Stderr Wording | Diffs | Skipped |
| :--- | :--- | ---: | ---: | ---: | ---: |
| `arch` | **EXACT** | 1 | 0 | 0 | 0 |
| `b2sum` | **DIFF** | 1 | 0 | 3 | 0 |
| `base32` | **EXACT** | 2 | 0 | 0 | 0 |
| `base64` | **EXACT** | 4 | 0 | 0 | 0 |
| `basename` | **EXACT** | 6 | 0 | 0 | 0 |
| `basenc` | **EXACT** | 5 | 0 | 0 | 0 |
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
| `dir` | **EXACT** | 1 | 0 | 0 | 0 |
| `dircolors` | **EXACT** | 2 | 0 | 0 | 0 |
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
| `sha1sum` | **DIFF** | 1 | 0 | 2 | 0 |
| `sha224sum` | **DIFF** | 1 | 0 | 2 | 0 |
| `sha256sum` | **DIFF** | 1 | 0 | 2 | 0 |
| `sha384sum` | **DIFF** | 1 | 0 | 2 | 0 |
| `sha512sum` | **DIFF** | 1 | 0 | 2 | 0 |
| `shred` | **EXACT** | 2 | 0 | 0 | 0 |
| `shuf` | **EXACT** | 2 | 0 | 0 | 0 |
| `sleep` | **EXACT** | 4 | 0 | 0 | 0 |
| `sort` | **EXACT** | 7 | 0 | 0 | 0 |
| `split` | **EXACT** | 2 | 0 | 0 | 0 |
| `stat` | **EXACT** | 3 | 0 | 0 | 0 |
| `stdbuf` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `stty` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `sum` | **EXACT** | 2 | 0 | 0 | 0 |
| `sync` | **DIFF** | 0 | 0 | 1 | 0 |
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
| `uname` | **DIFF** | 1 | 0 | 2 | 0 |
| `unexpand` | **EXACT** | 2 | 0 | 0 | 0 |
| `uniq` | **EXACT** | 5 | 0 | 0 | 0 |
| `unlink` | **STDERR_DIFF** | 1 | 1 | 0 | 0 |
| `uptime` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `users` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `vdir` | **DIFF** | 0 | 0 | 1 | 0 |
| `wc` | **EXACT** | 4 | 0 | 0 | 0 |
| `who` | **SKIPPED** | 0 | 0 | 0 | 1 |
| `whoami` | **EXACT** | 1 | 0 | 0 | 0 |
| `yes` | **EXACT** | 2 | 0 | 0 | 0 |

## Functional Differences (33)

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
-/c/Users/runneradmin/AppData/Local/Temp/coreutils_gnudiff_sandbox_nhnk15oo/c0155_pwd/gnu/work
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
-/c/Users/runneradmin/AppData/Local/Temp/coreutils_gnudiff_sandbox_nhnk15oo/c0156_pwd/gnu/work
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

### `sha1sum` — `stdin-abc`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-a9993e364706816aba3e25717850c26c9cd0d89d *-
+a9993e364706816aba3e25717850c26c9cd0d89d  -

```

### `sha1sum` — `stdin-empty`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-da39a3ee5e6b4b0d3255bfef95601890afd80709 *-
+da39a3ee5e6b4b0d3255bfef95601890afd80709  -

```

### `sha224sum` — `stdin-abc`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-23097d223405d8228642a477bda255b32aadbce4bda0b3f7e36c9da7 *-
+23097d223405d8228642a477bda255b32aadbce4bda0b3f7e36c9da7  -

```

### `sha224sum` — `stdin-empty`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-d14a028c2a3a2bc9476102bb288234c415a2b01f828ea62ac5b3e42f *-
+d14a028c2a3a2bc9476102bb288234c415a2b01f828ea62ac5b3e42f  -

```

### `sha256sum` — `stdin-abc`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad *-
+ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  -

```

### `sha256sum` — `stdin-empty`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855 *-
+e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855  -

```

### `sha384sum` — `stdin-abc`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7 *-
+cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7  -

```

### `sha384sum` — `stdin-empty`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-38b060a751ac96384cd9327eb1b1e36a21fdb71114be07434c0cc7bf63f6e1da274edebfe76f65fbd51ad2f14898b95b *-
+38b060a751ac96384cd9327eb1b1e36a21fdb71114be07434c0cc7bf63f6e1da274edebfe76f65fbd51ad2f14898b95b  -

```

### `sha512sum` — `stdin-abc`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f *-
+ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f  -

```

### `sha512sum` — `stdin-empty`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e *-
+cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e  -

```

### `b2sum` — `stdin-abc`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-ba80a53f981c4d0d6a2797b69f12f6e94c212f14685ac4b74b12bb6fdbffa2d17d87c5392aab792dc252d5de4533cc9518d38aa8dbf1925ab92386edd4009923 *-
+ba80a53f981c4d0d6a2797b69f12f6e94c212f14685ac4b74b12bb6fdbffa2d17d87c5392aab792dc252d5de4533cc9518d38aa8dbf1925ab92386edd4009923  -

```

### `b2sum` — `stdin-empty`
- **Args:** `[]`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-786a02f742015903c6c6fd852552d272912f4740e15847618a86e217f71f5419d25e1031afee585313896444934eb04b903a685b1448b755d56f701afe9be2ce *-
+786a02f742015903c6c6fd852552d272912f4740e15847618a86e217f71f5419d25e1031afee585313896444934eb04b903a685b1448b755d56f701afe9be2ce  -

```

### `b2sum` — `length-128`
- **Args:** `['-l', '128']`
- **Mismatch:** stdout
- **Exit Code:** GNU=`0` vs coreutils-cpp=`0`
- **Stdout Diff:**
```diff
--- GNU stdout
+++ coreutils-cpp stdout
@@ -1 +1 @@
-cf4ab791c62b8d2b2109c90275287816 *-
+cf4ab791c62b8d2b2109c90275287816  -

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

### `sync` — `single-file`
- **Args:** `['f.txt']`
- **Mismatch:** exit_code (GNU=1, cpp=0), stderr_presence (GNU=non-empty, cpp=empty)
- **Exit Code:** GNU=`1` vs coreutils-cpp=`0`
- **Stderr:**
```text
GNU stderr:
<PROG>: error syncing 'f.txt': Permission denied

---
coreutils-cpp stderr:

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
