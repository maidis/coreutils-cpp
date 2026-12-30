#!/usr/bin/env python3
"""
Sandboxed GNU Coreutils Differential Test Runner for all 90 coreutils-cpp utilities.

Compares coreutils-cpp binaries side-by-side against real GNU Coreutils on Linux,
macOS (Homebrew coreutils), and Windows (Git for Windows / MSYS2 coreutils):
  - Exit code comparison (exact)
  - stdout comparison (exact bytes, with sandbox path normalization)
  - stderr comparison (presence/emptiness + normalized wording diff)
  - Post-execution filesystem state comparison for mutating utilities

All executions run inside the same 6-layer sandbox used by test_runner.py:
  - Refuses root / Administrator execution by default
  - macOS Seatbelt kernel sandbox (denies external file writes, signals, network)
  - POSIX rlimits (32 MiB max file size, 15s CPU, 0 core dump) + process-group cleanup
  - Isolated per-invocation sandbox workspaces (so GNU and C++ runs never interfere)
  - Sanitized minimal environment (HOME/TMPDIR inside sandbox, COREUTILS_TEST_SANDBOX=1)

Outputs a structured Markdown diff report (e.g., reports/gnu-diff-linux.md) designed
to be committed to the repository and fed directly into parity-fixing iterations.
"""

import argparse
import ctypes
import datetime
import difflib
import os
import platform
import re
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable, Optional

if platform.system() != "Windows":
    import resource

ALL_107 = [
    "arch", "b2sum", "base32", "base64", "basename", "basenc", "cat", "chcon", "chgrp", "chmod",
    "chown", "chroot", "cksum", "comm", "cp", "csplit", "cut", "date", "dd", "df",
    "dir", "dircolors", "dirname", "du", "echo", "env", "expand", "expr", "factor", "false",
    "fmt", "fold", "groups", "head", "hostid", "hostname", "id", "install", "join", "kill",
    "link", "ln", "logname", "ls", "md5sum", "mkdir", "mkfifo", "mknod", "mktemp", "mv",
    "nice", "nl", "nohup", "nproc", "numfmt", "od", "paste", "pathchk", "pinky", "pr",
    "printenv", "printf", "ptx", "pwd", "readlink", "realpath", "rm", "rmdir", "runcon", "seq",
    "sha1sum", "sha224sum", "sha256sum", "sha384sum", "sha512sum", "shred", "shuf", "sleep", "sort", "split",
    "stat", "stdbuf", "stty", "sum", "sync", "tac", "tail", "tee", "test", "timeout",
    "touch", "tr", "true", "truncate", "tsort", "tty", "uname", "unexpand", "uniq", "unlink",
    "uptime", "users", "vdir", "wc", "who", "whoami", "yes",
]

SYSTEM = platform.system()
IS_WIN = SYSTEM == "Windows"
IS_MAC = SYSTEM == "Darwin"


def is_privileged_user() -> bool:
    if IS_WIN:
        try:
            return bool(ctypes.windll.shell32.IsUserAnAdmin())
        except Exception:
            return False
    return os.geteuid() == 0


def sbpl_escape(path_str: str) -> str:
    return path_str.replace("\\", "\\\\").replace('"', '\\"')


def build_macos_seatbelt_profile(sandbox_real: Path) -> str:
    sb = sbpl_escape(str(sandbox_real))
    return (
        "(version 1)\n"
        "(allow default)\n"
        "(deny network*)\n"
        "(deny file-write*)\n"
        f'(allow file-write* (subpath "{sb}") (literal "/dev/null"))\n'
        "(deny signal)\n"
        "(allow signal (target self))\n"
        "(allow signal (target children))\n"
    )


def posix_preexec_limits():
    os.setsid()
    max_fsize = 32 * 1024 * 1024
    try:
        _, hard = resource.getrlimit(resource.RLIMIT_FSIZE)
        lim = min(max_fsize, hard) if hard != resource.RLIM_INFINITY else max_fsize
        resource.setrlimit(resource.RLIMIT_FSIZE, (lim, hard))
    except (ValueError, OSError):
        pass
    try:
        _, hard = resource.getrlimit(resource.RLIMIT_CPU)
        lim = min(15, hard) if hard != resource.RLIM_INFINITY else 15
        resource.setrlimit(resource.RLIMIT_CPU, (lim, hard))
    except (ValueError, OSError):
        pass
    try:
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    except (ValueError, OSError):
        pass


def detect_gnu_binary(util: str, gnu_bin_dir: Optional[Path]) -> Optional[Path]:
    """Locate the reference GNU Coreutils binary for `util` on Linux, macOS, or Windows."""
    suffix = ".exe" if IS_WIN else ""
    candidates: list[Path] = []
    if gnu_bin_dir:
        candidates.append(gnu_bin_dir / f"{util}{suffix}")
        candidates.append(gnu_bin_dir / f"g{util}{suffix}")

    if IS_MAC:
        for d in (
            Path("/opt/homebrew/opt/coreutils/libexec/gnubin"),
            Path("/usr/local/opt/coreutils/libexec/gnubin"),
        ):
            candidates.append(d / util)
        for d in (Path("/opt/homebrew/bin"), Path("/usr/local/bin")):
            candidates.append(d / f"g{util}")
    elif IS_WIN:
        for d in (
            Path(r"C:\Program Files\Git\usr\bin"),
            Path(r"C:\msys64\usr\bin"),
            Path(r"C:\tools\msys64\usr\bin"),
        ):
            candidates.append(d / f"{util}.exe")
    else:
        for d in (Path("/usr/bin"), Path("/bin"), Path("/usr/sbin"), Path("/sbin")):
            candidates.append(d / util)

    for c in candidates:
        if c.is_file():
            return c
    return None


def detect_gnu_version(gnu_bin_dir: Optional[Path]) -> str:
    ref = detect_gnu_binary("ls", gnu_bin_dir) or detect_gnu_binary("cat", gnu_bin_dir)
    if not ref:
        return "Not found"
    try:
        r = subprocess.run([str(ref), "--version"], capture_output=True, text=True, timeout=5)
        first = (r.stdout or r.stderr).splitlines()[0].strip() if (r.stdout or r.stderr) else ""
        return first or str(ref)
    except Exception:
        return str(ref)


def snapshot_tree(root: Path) -> dict[str, str]:
    """Capture a deterministic snapshot of files, symlinks, dirs, and contents under `root`."""
    snap: dict[str, str] = {}
    if not root.exists():
        return snap
    for dirpath, dirnames, filenames in os.walk(root, followlinks=False):
        dirnames.sort()
        filenames.sort()
        rel_dir = Path(dirpath).relative_to(root).as_posix()
        if rel_dir != ".":
            snap[rel_dir] = "DIR"
        for name in list(dirnames):
            full = Path(dirpath) / name
            if full.is_symlink():
                rel = full.relative_to(root).as_posix()
                snap[rel] = f"SYMLINK->{os.readlink(full)}"
                dirnames.remove(name)
        for name in filenames:
            full = Path(dirpath) / name
            rel = full.relative_to(root).as_posix()
            if full.is_symlink():
                target = os.readlink(full).replace(str(root), "<WORK>")
                snap[rel] = f"SYMLINK->{target}"
            else:
                st = os.lstat(full)
                if stat.S_ISFIFO(st.st_mode):
                    snap[rel] = "FIFO"
                elif stat.S_ISREG(st.st_mode):
                    data = full.read_bytes()
                    mode_bits = oct(st.st_mode & 0o777) if not IS_WIN else "win"
                    snap[rel] = f"FILE({len(data)},{mode_bits}):{data!r}"
                else:
                    snap[rel] = f"SPECIAL({oct(st.st_mode)})"
    return snap


def normalize_output(data: bytes, work_dir: Path, exe_path: Path, util: str, normalize_crlf: bool = False) -> str:
    text = data.decode("utf-8", errors="replace")
    if normalize_crlf:
        text = text.replace("\r\n", "\n")
    # Replace sandbox work paths (both resolved and raw forms)
    for variant in {str(work_dir), str(work_dir.resolve()), work_dir.as_posix()}:
        if variant:
            text = text.replace(variant, "<WORK>")
    # Normalize program path prefix in stderr diagnostics (e.g., /usr/bin/cat: -> <PROG>:)
    for pvar in {str(exe_path), exe_path.name, f"/usr/bin/{util}", f"/bin/{util}", f"g{util}", util}:
        if pvar:
            text = re.sub(rf"(?m)^{re.escape(pvar)}:", "<PROG>:", text)
            text = text.replace(f"Try '{pvar} --help'", "Try '<PROG> --help'")
            text = text.replace(f"Try `{pvar} --help'", "Try '<PROG> --help'")
    # Normalize smart/Unicode quotes emitted by GNU coreutils in UTF-8 locales vs ASCII quotes
    text = text.replace("\u2018", "'").replace("\u2019", "'")
    return text


@dataclass
class DiffCase:
    util: str
    case_id: str
    args: list[str] = field(default_factory=list)
    stdin: Optional[bytes] = None
    setup: Optional[Callable[[Path], None]] = None
    compare_fs: bool = False
    compare_stdout: bool = True
    stdout_transform: Optional[Callable[[str], str]] = None
    check_exit_only: bool = False
    skip_on_win: bool = False
    skip_on_mac: bool = False
    max_stdout_bytes: Optional[int] = None  # For streaming infinite tools like `yes`
    note: str = ""


@dataclass
class CaseOutcome:
    util: str
    case_id: str
    status: str  # "EXACT", "STDERR_WORDING_DIFF", "DIFF", "SKIPPED"
    args: list[str]
    gnu_rc: Optional[int] = None
    cpp_rc: Optional[int] = None
    gnu_stdout: str = ""
    cpp_stdout: str = ""
    gnu_stderr: str = ""
    cpp_stderr: str = ""
    fs_diff: str = ""
    reasons: list[str] = field(default_factory=list)
    skip_reason: str = ""


class DifferentialHarness:
    def __init__(self, cpp_bin_dir: Path, gnu_bin_dir: Optional[Path], sandbox_root: Path):
        self.cpp_bin_dir = cpp_bin_dir.resolve()
        self.gnu_bin_dir = gnu_bin_dir.resolve() if gnu_bin_dir else None
        self.sandbox_root = sandbox_root.resolve()
        self.use_seatbelt = IS_MAC and Path("/usr/bin/sandbox-exec").is_file()
        self.seatbelt_profile = build_macos_seatbelt_profile(self.sandbox_root)

    def cpp_exe(self, util: str) -> Path:
        return self.cpp_bin_dir / (f"{util}.exe" if IS_WIN else util)

    def _safe_env(self, fake_home: Path, fake_tmp: Path, work_dir: Path, extra_path: Path) -> dict[str, str]:
        if IS_WIN:
            return {
                "SYSTEMROOT": os.environ.get("SYSTEMROOT", r"C:\Windows"),
                "COMSPEC": os.environ.get("COMSPEC", r"C:\Windows\System32\cmd.exe"),
                "PATH": f"{extra_path};{os.environ.get('SYSTEMROOT', r'C:\\Windows')}\\System32",
                "USERPROFILE": str(fake_home),
                "HOME": str(fake_home),
                "TMP": str(fake_tmp),
                "TEMP": str(fake_tmp),
                "TMPDIR": str(fake_tmp),
                "LC_ALL": "C",
                "LANG": "C",
                "TZ": "UTC",
                "COREUTILS_TEST_SANDBOX": "1",
            }
        return {
            "PATH": f"{extra_path}:/usr/bin:/bin",
            "HOME": str(fake_home),
            "TMPDIR": str(fake_tmp),
            "TEMP": str(fake_tmp),
            "TMP": str(fake_tmp),
            "PWD": str(work_dir),
            "LC_ALL": "C",
            "LANG": "C",
            "TZ": "UTC",
            "COLUMNS": "80",
            "COREUTILS_TEST_SANDBOX": "1",
        }

    def _run_one(
        self,
        exe: Path,
        args: list[str],
        work_dir: Path,
        fake_home: Path,
        fake_tmp: Path,
        stdin_bytes: Optional[bytes],
        max_stdout_bytes: Optional[int],
    ) -> tuple[int, bytes, bytes]:
        cmd = [str(exe)] + args
        if self.use_seatbelt:
            cmd = ["/usr/bin/sandbox-exec", "-p", self.seatbelt_profile] + cmd

        env = self._safe_env(fake_home, fake_tmp, work_dir, exe.parent)
        popen_kwargs = dict(
            stdin=subprocess.PIPE if stdin_bytes is not None else subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            cwd=str(work_dir),
            env=env,
        )
        if IS_WIN:
            popen_kwargs["creationflags"] = subprocess.CREATE_NEW_PROCESS_GROUP
        else:
            popen_kwargs["preexec_fn"] = posix_preexec_limits

        proc = subprocess.Popen(cmd, **popen_kwargs)
        try:
            if max_stdout_bytes is not None:
                out = proc.stdout.read(max_stdout_bytes)
                proc.stdout.close()
                self._kill_tree(proc)
                err = b""
                if proc.stderr is not None:
                    try:
                        err = proc.stderr.read()
                    except Exception:
                        pass
                    proc.stderr.close()
                proc.wait(timeout=5)
                return 0, out, err
            out, err = proc.communicate(input=stdin_bytes, timeout=10)
            return proc.returncode, out, err
        except subprocess.TimeoutExpired:
            self._kill_tree(proc)
            proc.communicate()
            return 124, b"", b"<TIMEOUT>"
        finally:
            if proc.poll() is None:
                self._kill_tree(proc)

    def _kill_tree(self, proc: subprocess.Popen):
        try:
            if IS_WIN:
                proc.terminate()
            else:
                os.killpg(proc.pid, signal.SIGKILL)
        except Exception:
            try:
                proc.kill()
            except Exception:
                pass

    def run_case(self, case: DiffCase, idx: int) -> CaseOutcome:
        if case.skip_on_win and IS_WIN:
            return CaseOutcome(case.util, case.case_id, "SKIPPED", case.args, skip_reason="POSIX-only test on Windows")
        if case.skip_on_mac and IS_MAC:
            return CaseOutcome(case.util, case.case_id, "SKIPPED", case.args, skip_reason="Linux-only test on macOS")

        cpp_bin = self.cpp_exe(case.util)
        if not cpp_bin.is_file():
            return CaseOutcome(case.util, case.case_id, "DIFF", case.args, reasons=[f"Missing coreutils-cpp binary: {cpp_bin}"])

        gnu_bin = detect_gnu_binary(case.util, self.gnu_bin_dir)
        if not gnu_bin:
            return CaseOutcome(case.util, case.case_id, "SKIPPED", case.args, skip_reason="Reference GNU coreutils binary not installed on this runner")
        # On Ubuntu/Debian, /usr/bin/kill is from procps-ng, not GNU coreutils; verify before comparing
        if case.util == "kill" and not IS_WIN:
            try:
                vr = subprocess.run([str(gnu_bin), "--version"], capture_output=True, text=True, timeout=5)
                if "GNU coreutils" not in (vr.stdout + vr.stderr):
                    return CaseOutcome(case.util, case.case_id, "SKIPPED", case.args, skip_reason="Reference kill binary is not GNU coreutils (e.g. procps-ng)")
            except Exception:
                pass

        case_root = self.sandbox_root / f"c{idx:04d}_{case.util}"
        gnu_work = case_root / "gnu" / "work"
        gnu_home = case_root / "gnu" / "home"
        gnu_tmp = case_root / "gnu" / "tmp"
        cpp_work = case_root / "cpp" / "work"
        cpp_home = case_root / "cpp" / "home"
        cpp_tmp = case_root / "cpp" / "tmp"
        for d in (gnu_work, gnu_home, gnu_tmp, cpp_work, cpp_home, cpp_tmp):
            d.mkdir(parents=True, exist_ok=True)

        if case.setup:
            case.setup(gnu_work)
            case.setup(cpp_work)

        def subst_args(work: Path, bin_dir: Path) -> list[str]:
            out = []
            for a in case.args:
                s = a.replace("{WORK}", str(work)).replace("{BIN_TRUE}", str(bin_dir / ("true.exe" if IS_WIN else "true")))
                s = s.replace("{BIN_ECHO}", str(bin_dir / ("echo.exe" if IS_WIN else "echo")))
                s = s.replace("{BIN_PRINTENV}", str(bin_dir / ("printenv.exe" if IS_WIN else "printenv")))
                s = s.replace("{BIN_SLEEP}", str(bin_dir / ("sleep.exe" if IS_WIN else "sleep")))
                out.append(s)
            return out

        gnu_args = subst_args(gnu_work, gnu_bin.parent)
        cpp_args = subst_args(cpp_work, self.cpp_bin_dir)

        gnu_rc, gnu_out_b, gnu_err_b = self._run_one(gnu_bin, gnu_args, gnu_work, gnu_home, gnu_tmp, case.stdin, case.max_stdout_bytes)
        cpp_rc, cpp_out_b, cpp_err_b = self._run_one(cpp_bin, cpp_args, cpp_work, cpp_home, cpp_tmp, case.stdin, case.max_stdout_bytes)

        gnu_out = normalize_output(gnu_out_b, gnu_work, gnu_bin, case.util, normalize_crlf=IS_WIN)
        cpp_out = normalize_output(cpp_out_b, cpp_work, cpp_bin, case.util, normalize_crlf=IS_WIN)
        gnu_err = normalize_output(gnu_err_b, gnu_work, gnu_bin, case.util, normalize_crlf=IS_WIN)
        cpp_err = normalize_output(cpp_err_b, cpp_work, cpp_bin, case.util, normalize_crlf=IS_WIN)

        if case.stdout_transform:
            gnu_out = case.stdout_transform(gnu_out)
            cpp_out = case.stdout_transform(cpp_out)

        reasons: list[str] = []
        stderr_wording_only = False

        if gnu_rc != cpp_rc:
            reasons.append(f"exit_code (GNU={gnu_rc}, cpp={cpp_rc})")

        if not case.check_exit_only and case.compare_stdout and gnu_out != cpp_out:
            reasons.append("stdout")

        fs_diff_text = ""
        if case.compare_fs:
            s_gnu = snapshot_tree(gnu_work)
            s_cpp = snapshot_tree(cpp_work)
            if s_gnu != s_cpp:
                reasons.append("filesystem_state")
                lines = []
                for k in sorted(set(s_gnu) | set(s_cpp)):
                    if s_gnu.get(k) != s_cpp.get(k):
                        lines.append(f"  {k}: GNU={s_gnu.get(k)} | cpp={s_cpp.get(k)}")
                fs_diff_text = "\n".join(lines)

        # Compare stderr presence strictly, and wording distinctly
        gnu_has_err = bool(gnu_err.strip())
        cpp_has_err = bool(cpp_err.strip())
        if gnu_has_err != cpp_has_err:
            reasons.append(f"stderr_presence (GNU={'non-empty' if gnu_has_err else 'empty'}, cpp={'non-empty' if cpp_has_err else 'empty'})")
        elif gnu_has_err and gnu_err.strip() != cpp_err.strip():
            stderr_wording_only = True

        # Clean per-case directory immediately to keep disk footprint tiny
        shutil.rmtree(case_root, ignore_errors=True)

        if reasons:
            status = "DIFF"
        elif stderr_wording_only:
            status = "STDERR_WORDING_DIFF"
            reasons.append("stderr_wording")
        else:
            status = "EXACT"

        return CaseOutcome(
            util=case.util,
            case_id=case.case_id,
            status=status,
            args=case.args,
            gnu_rc=gnu_rc,
            cpp_rc=cpp_rc,
            gnu_stdout=gnu_out,
            cpp_stdout=cpp_out,
            gnu_stderr=gnu_err,
            cpp_stderr=cpp_err,
            fs_diff=fs_diff_text,
            reasons=reasons,
        )


def build_all_cases() -> list[DiffCase]:
    """Comprehensive differential test matrix covering ALL 90 GNU Core Utilities."""
    cases: list[DiffCase] = []

    def add(util: str, case_id: str, args=None, **kw):
        cases.append(DiffCase(util=util, case_id=case_id, args=list(args or []), **kw))

    # --- Helpers for fixtures ---
    def mk_text(files: dict[str, bytes]):
        def _setup(w: Path):
            for rel, content in files.items():
                p = w / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(content)
        return _setup

    def mk_tree_for_ls(w: Path):
        (w / ".hidden").write_bytes(b"h\n")
        (w / "alpha.txt").write_bytes(b"12345\n")
        (w / "beta.log").write_bytes(b"12\n")
        (w / "sub").mkdir()
        (w / "sub" / "nested.txt").write_bytes(b"abc\n")

    def mk_symlink(w: Path):
        (w / "target.txt").write_bytes(b"hello\n")
        if not IS_WIN:
            os.symlink("target.txt", w / "link.txt")

    def norm_nonempty(s: str) -> str:
        return "<NON_EMPTY>" if s.strip() else "<EMPTY>"

    def norm_sorted_lines(s: str) -> str:
        return "\n".join(sorted(s.splitlines()))

    # 1. base64
    add("base64", "encode", stdin=b"Hello GNU Coreutils!\x00\xff")
    add("base64", "decode", ["-d"], stdin=b"SGVsbG8gR05VIENvcmV1dGlscyEA/w==\n")
    add("base64", "wrap-10", ["-w", "10"], stdin=b"0123456789abcdef")
    add("base64", "invalid-decode", ["-d"], stdin=b"!!!invalid!!!")

    # 2. basename
    add("basename", "basic", ["/usr/bin/sort"])
    add("basename", "suffix", ["include/stdio.h", ".h"])
    add("basename", "multi-s", ["-s", ".cpp", "a/foo.cpp", "b/bar.cpp"])
    add("basename", "root", ["///"])
    add("basename", "zero", ["-z", "a/b", "c/d"])
    add("basename", "missing-operand", [])

    # 3. cat
    add("cat", "plain", stdin=b"a\nb\n")
    add("cat", "number-all", ["-n"], stdin=b"a\n\nb\n")
    add("cat", "number-nonblank", ["-b"], stdin=b"a\n\nb\n")
    add("cat", "squeeze-ends-tabs", ["-s", "-E", "-T"], stdin=b"a\tb\n\n\nc\n")
    add("cat", "show-all", ["-A"], stdin=b"\x01\t\x7f\n")
    add("cat", "missing-file", ["nonexistent_xyz"])

    # 4. chcon (SELinux — verify clean exit behavior when SELinux unavailable / missing operand)
    add("chcon", "missing-operand", [])
    add("chcon", "bad-option", ["--definitely-invalid-opt"])

    # 5. chgrp
    add("chgrp", "missing-operand", [])
    add("chgrp", "missing-file", ["0", "nonexistent_xyz"], skip_on_win=True)

    # 6. chmod
    add("chmod", "octal", ["640", "f.txt"], setup=mk_text({"f.txt": b"x"}), compare_fs=True, skip_on_win=True)
    add("chmod", "symbolic", ["u+x,go-w", "f.txt"], setup=mk_text({"f.txt": b"x"}), compare_fs=True, skip_on_win=True)
    add("chmod", "invalid-mode", ["zzz", "f.txt"], setup=mk_text({"f.txt": b"x"}))

    # 7. chown
    add("chown", "missing-operand", [])
    add("chown", "missing-file", ["0:0", "nonexistent_xyz"], skip_on_win=True)

    # 8. chroot
    add("chroot", "missing-operand", [])
    add("chroot", "bad-option", ["--definitely-invalid-opt"])

    # 9. cksum
    add("cksum", "stdin", stdin=b"hello\n")
    add("cksum", "empty", stdin=b"")
    add("cksum", "file", ["a.txt"], setup=mk_text({"a.txt": b"coreutils-cpp\n"}))

    # 10. comm
    comm_files = mk_text({"a.txt": b"a\nb\nc\n", "b.txt": b"b\nc\nd\n"})
    add("comm", "default", ["a.txt", "b.txt"], setup=comm_files)
    add("comm", "suppress-12", ["-12", "a.txt", "b.txt"], setup=comm_files)
    add("comm", "total", ["--total", "a.txt", "b.txt"], setup=comm_files)

    # 11. cp
    add("cp", "file", ["src.txt", "dst.txt"], setup=mk_text({"src.txt": b"copyme\n"}), compare_fs=True)
    add("cp", "recursive", ["-r", "dir1", "dir2"], setup=mk_text({"dir1/a.txt": b"1", "dir1/sub/b.txt": b"2"}), compare_fs=True)
    add("cp", "missing-dest", ["only_one"])

    # 12. csplit
    add("csplit", "regex", ["-f", "sec", "in.txt", "/---/"], setup=mk_text({"in.txt": b"hdr\n---\nbody\n"}), compare_fs=True)
    add("csplit", "line-num", ["in.txt", "3"], setup=mk_text({"in.txt": b"1\n2\n3\n4\n"}), compare_fs=True)

    # 13. cut
    add("cut", "fields", ["-d:", "-f1,3"], stdin=b"a:b:c:d\n1:2:3:4\n")
    add("cut", "bytes-range", ["-b", "2-4"], stdin=b"abcdef\n")
    add("cut", "complement", ["--complement", "-d,", "-f2"], stdin=b"a,b,c\n")
    add("cut", "only-delimited", ["-s", "-d:", "-f1"], stdin=b"no_delim\nx:y\n")

    # 14. date
    add("date", "epoch-utc", ["-u", "-d", "@0", "+%Y-%m-%d %H:%M:%S"])
    add("date", "iso-utc", ["-u", "-d", "2025-01-15T12:30:45Z", "+%Y-%m-%d %H:%M:%S %s"])
    add("date", "rfc2822", ["-u", "-d", "Mon, 14 Aug 2006 02:34:56 -0600", "+%Y-%m-%d %H:%M:%S"])
    add("date", "invalid", ["-d", "not_a_date_xyz"])

    # 15. dd
    add("dd", "ucase", ["if=in.bin", "of=out.bin", "bs=4", "conv=ucase", "status=none"], setup=mk_text({"in.bin": b"hello world"}), compare_fs=True)
    add("dd", "skip-count", ["if=in.bin", "of=out.bin", "bs=2", "skip=1", "count=2", "status=none"], setup=mk_text({"in.bin": b"0123456789"}), compare_fs=True)

    # 16. df (volatile disk stats -> compare exit code + non-empty stdout)
    add("df", "work-dir", ["-P", "{WORK}"], stdout_transform=norm_nonempty)
    add("df", "bad-path", ["nonexistent_xyz"])

    # 17. dirname
    add("dirname", "trailing-slash", ["/usr/bin/"])
    add("dirname", "root", ["/"])
    add("dirname", "triple-slash", ["///"])
    add("dirname", "dotdot", ["a/b/.."])
    add("dirname", "bare", ["stdio.h"])
    add("dirname", "empty", [""])
    add("dirname", "zero", ["-z", "a/b", "c/d"])
    add("dirname", "missing-operand", [])

    # 18. du
    add("du", "apparent-bytes", ["-sb", "d"], setup=mk_text({"d/a.txt": b"12345", "d/b.txt": b"67890"}), stdout_transform=norm_nonempty)
    add("du", "missing", ["nonexistent_xyz"])

    # 19. echo
    add("echo", "plain", ["hello", "world"])
    add("echo", "no-newline", ["-n", "abc", "def"])
    add("echo", "escapes", ["-e", r"a\tb\nc\x41"])
    add("echo", "unknown-flag-literal", ["-z", "foo"])

    # 20. env
    add("env", "set-and-exec", ["FOO_DIFF=123", "{BIN_PRINTENV}", "FOO_DIFF"])
    add("env", "ignore-env", ["-i", "ONLY=yes", "{BIN_PRINTENV}", "ONLY"])

    # 21. expand
    add("expand", "default", stdin=b"a\tb\n")
    add("expand", "tab-4", ["-t", "4"], stdin=b"a\tb\t\tc\n")
    add("expand", "initial", ["-i", "-t", "4"], stdin=b"\ta\tb\n")

    # 22. expr
    add("expr", "precedence", ["2", "+", "3", "*", "4"])
    add("expr", "regex-group", ["foobar", ":", r"foo\(.*\)"])
    add("expr", "zero-exit", ["0"])
    add("expr", "div-zero", ["1", "/", "0"])
    add("expr", "substr", ["substr", "abcdef", "2", "3"])
    add("expr", "length", ["length", "hello"])

    # 23. factor
    add("factor", "composite", ["360"])
    add("factor", "prime", ["1000000007"])
    add("factor", "exponents", ["-h", "360"])
    add("factor", "zero-one", ["0", "1"])
    add("factor", "invalid", ["abc"])

    # 24. false
    add("false", "default", [])
    add("false", "with-args", ["anything"])

    # 25. fmt
    add("fmt", "wrap-20", ["-w", "20"], stdin=b"one two three four five six seven eight\n")
    add("fmt", "uniform", ["-u", "-w", "30"], stdin=b"hello   world.  second   sentence.\n")

    # 26. fold
    add("fold", "width-5", ["-w", "5"], stdin=b"abcdefghij\n")
    add("fold", "spaces", ["-w", "8", "-s"], stdin=b"hello world foo\n")

    # 27. groups
    add("groups", "current", [], stdout_transform=norm_nonempty)

    # 28. head
    add("head", "lines-2", ["-n", "2"], stdin=b"1\n2\n3\n4\n")
    add("head", "neg-lines", ["-n", "-2"], stdin=b"1\n2\n3\n4\n")
    add("head", "bytes-5", ["-c", "5"], stdin=b"abcdefghij")
    add("head", "neg-bytes", ["-c", "-3"], stdin=b"abcdef")

    # 29. hostid
    add("hostid", "default", [], stdout_transform=norm_nonempty, skip_on_win=True)

    # 30. hostname
    add("hostname", "default", [], stdout_transform=norm_nonempty)

    # 31. id
    add("id", "uid", ["-u"])
    add("id", "gid", ["-g"])
    add("id", "user-name", ["-un"])
    add("id", "group-name", ["-gn"])

    # 32. install
    add("install", "copy-mode", ["-D", "-m", "755", "src.txt", "a/b/dst.txt"], setup=mk_text({"src.txt": b"bin"}), compare_fs=True)

    # 33. join
    join_files = mk_text({"a.txt": b"1 alpha\n2 beta\n3 gamma\n", "b.txt": b"1 one\n3 three\n"})
    add("join", "default", ["a.txt", "b.txt"], setup=join_files)
    add("join", "unpairable", ["-a", "1", "-e", "NONE", "-o", "0,1.2,2.2", "a.txt", "b.txt"], setup=join_files)

    # 34. kill
    add("kill", "list-term", ["-l", "TERM"])
    add("kill", "list-15", ["-l", "15"])
    add("kill", "invalid-sig", ["-l", "NOTASIGNAL"])

    # 35. link
    add("link", "basic", ["a.txt", "b.txt"], setup=mk_text({"a.txt": b"hl"}), compare_fs=True)
    add("link", "missing-operand", ["a.txt"])

    # 36. ln
    add("ln", "symlink", ["-s", "target.txt", "sym.txt"], setup=mk_text({"target.txt": b"hi"}), compare_fs=True, skip_on_win=True)
    add("ln", "hardlink", ["target.txt", "hard.txt"], setup=mk_text({"target.txt": b"hi"}), compare_fs=True)

    # 37. logname
    add("logname", "default", [], check_exit_only=True)

    # 38. ls
    add("ls", "one-per-line", ["-1"], setup=mk_tree_for_ls)
    add("ls", "almost-all", ["-1A"], setup=mk_tree_for_ls)
    add("ls", "classify", ["-1F"], setup=mk_tree_for_ls)
    add("ls", "reverse", ["-1r"], setup=mk_tree_for_ls)
    add("ls", "missing", ["nonexistent_xyz"])

    # 39. md5sum
    add("md5sum", "stdin", stdin=b"hello\n")
    add("md5sum", "empty", stdin=b"")
    add("md5sum", "tag", ["--tag", "a.txt"], setup=mk_text({"a.txt": b"abc"}))
    add("md5sum", "check-ok", ["-c", "sums.md5"], setup=mk_text({"a.txt": b"abc", "sums.md5": b"900150983cd24fb0d6963f7d28e17f72  a.txt\n"}))

    # 40. mkdir
    add("mkdir", "parents", ["-p", "a/b/c"], compare_fs=True)
    add("mkdir", "existing-err", ["d"], setup=mk_text({"d/f": b"x"}))

    # 41. mkfifo
    add("mkfifo", "basic", ["myfifo"], compare_fs=True, skip_on_win=True)
    add("mkfifo", "missing-operand", [])

    # 42. mknod
    add("mknod", "fifo", ["myfifo2", "p"], compare_fs=True, skip_on_win=True)
    add("mknod", "missing-operand", [])

    # 43. mktemp
    add("mktemp", "dry-run", ["-u", "-p", "{WORK}", "cu.XXXXXX"], stdout_transform=lambda s: re.sub(r"cu\.[A-Za-z0-9]{6}", "cu.<RAND>", s))
    add("mktemp", "invalid-template", ["no_x_here"])

    # 44. mv
    add("mv", "rename", ["a.txt", "b.txt"], setup=mk_text({"a.txt": b"mvme"}), compare_fs=True)
    add("mv", "missing", ["nonexistent_xyz", "dst"])

    # 45. nice
    add("nice", "print", [])
    add("nice", "run-true", ["-n", "1", "{BIN_TRUE}"])

    # 46. nl
    add("nl", "default", stdin=b"first\n\nsecond\n")
    add("nl", "all-lines", ["-ba", "-w", "3", "-s", ": "], stdin=b"a\n\nb\n")

    # 47. nohup
    add("nohup", "echo", ["{BIN_ECHO}", "ok_nohup"])

    # 48. nproc
    add("nproc", "default", [])
    add("nproc", "ignore-huge", ["--ignore=99999"])

    # 49. numfmt
    add("numfmt", "to-iec", ["--to=iec", "1048576"])
    add("numfmt", "to-si", ["--to=si", "1000000"])
    add("numfmt", "from-iec", ["--from=iec", "2K"])
    add("numfmt", "padding", ["--padding=8", "--to=iec-i", "2048"])

    # 50. od
    add("od", "hex-bytes", ["-An", "-tx1"], stdin=b"ABC\n")
    add("od", "octal-default", stdin=b"hello\n")

    # 51. paste
    add("paste", "two-files", ["a.txt", "b.txt"], setup=mk_text({"a.txt": b"1\n2\n", "b.txt": b"a\nb\n"}))
    add("paste", "serial-delim", ["-s", "-d,:"], stdin=b"1\n2\n3\n4\n")

    # 52. pathchk
    add("pathchk", "valid", ["-p", "good_file.txt"])
    add("pathchk", "leading-dash", ["-P", "-bad"])
    add("pathchk", "empty", ["-P", ""])

    # 53. pinky
    add("pinky", "default", [], stdout_transform=norm_nonempty, skip_on_win=True)

    # 54. pr
    add("pr", "omit-header", ["-t"], stdin=b"line1\nline2\n")
    add("pr", "number-lines", ["-t", "-n"], stdin=b"a\nb\n")

    # 55. printenv
    add("printenv", "present", ["LC_ALL"])
    add("printenv", "missing", ["DEFINITELY_MISSING_VAR_999"])

    # 56. printf
    add("printf", "repeat-fmt", ["%s=%04d\n", "x", "7", "y", "42"])
    add("printf", "char-const", ["%d\n", "'A"])
    add("printf", "backslash-b", ["%b", r"a\tb\cignored"])
    add("printf", "hex-float", ["%.2f %x\n", "3.14159", "255"])

    # 57. ptx
    add("ptx", "basic", ["-w", "40"], stdin=b"modern cpp coreutils\n")

    # 58. pwd
    add("pwd", "physical", ["-P"])
    add("pwd", "logical", ["-L"])

    # 59. readlink
    add("readlink", "raw", ["link.txt"], setup=mk_symlink, skip_on_win=True)
    add("readlink", "canonical", ["-f", "link.txt"], setup=mk_symlink, skip_on_win=True)
    add("readlink", "not-a-link", ["target.txt"], setup=mk_symlink, skip_on_win=True)

    # 60. realpath
    add("realpath", "canonical", ["link.txt"], setup=mk_symlink, skip_on_win=True)
    add("realpath", "relative-to", ["--relative-to=.", "a/b/c"], setup=mk_text({"a/b/c": b"x"}))

    # 61. rm
    add("rm", "file", ["a.txt"], setup=mk_text({"a.txt": b"x"}), compare_fs=True)
    add("rm", "recursive", ["-rf", "dir"], setup=mk_text({"dir/a": b"1", "dir/sub/b": b"2"}), compare_fs=True)
    add("rm", "missing-no-f", ["nonexistent_xyz"])
    add("rm", "missing-with-f", ["-f", "nonexistent_xyz"])

    # 62. rmdir
    add("rmdir", "empty", ["d"], setup=lambda w: (w / "d").mkdir(), compare_fs=True)
    add("rmdir", "parents", ["-p", "a/b/c"], setup=lambda w: (w / "a" / "b" / "c").mkdir(parents=True), compare_fs=True)
    add("rmdir", "non-empty", ["d"], setup=mk_text({"d/f": b"x"}))

    # 63. runcon
    add("runcon", "bad-option", ["--definitely-invalid-opt"])

    # 64. seq
    add("seq", "basic", ["5"])
    add("seq", "step", ["1", "2", "9"])
    add("seq", "equal-width", ["-w", "8", "11"])
    add("seq", "float", ["0", "0.5", "1.5"])
    add("seq", "sep", ["-s", ",", "3"])

    # 65. shred
    add("shred", "remove", ["-n", "1", "-z", "-u", "secret.bin"], setup=mk_text({"secret.bin": b"secret12345"}), compare_fs=True)
    add("shred", "missing", ["nonexistent_xyz"])

    # 66. shuf
    add("shuf", "range-sorted", ["-i", "1-5"], stdout_transform=norm_sorted_lines)
    add("shuf", "echo-count", ["-e", "-n", "2", "a", "b", "c"], stdout_transform=lambda s: str(len(s.splitlines())))

    # 67. sleep
    add("sleep", "zero", ["0"])
    add("sleep", "float-small", ["0.01s"])
    add("sleep", "invalid", ["not_a_duration"])
    add("sleep", "missing-operand", [])

    # 68. sort
    add("sort", "default", stdin=b"b\na\nc\n")
    add("sort", "numeric", ["-n"], stdin=b"10\n2\n1\n20\n")
    add("sort", "general-numeric", ["-g"], stdin=b"1e2\n-2.5\n0.5\n+3.14\n")
    add("sort", "version", ["-V"], stdin=b"v1.10\nv1.2\nv1.1\n")
    add("sort", "key-reverse", ["-t:", "-k2,2nr"], stdin=b"a:2\nb:10\nc:1\n")
    add("sort", "unique-case", ["-fu"], stdin=b"b\nA\na\nB\n")
    add("sort", "check-unsorted", ["-c"], stdin=b"b\na\n")

    # 69. split
    add("split", "lines", ["-l", "2", "in.txt", "p_"], setup=mk_text({"in.txt": b"1\n2\n3\n4\n5\n"}), compare_fs=True)
    add("split", "bytes-numeric", ["-b", "3", "-d", "in.txt", "b_"], setup=mk_text({"in.txt": b"abcdefg"}), compare_fs=True)

    # 70. stat
    add("stat", "format-size-name", ["-c", "%s %n", "f.txt"], setup=mk_text({"f.txt": b"0123456789"}))
    add("stat", "format-type", ["-c", "%F", "f.txt"], setup=mk_text({"f.txt": b"0123456789"}))
    add("stat", "missing", ["nonexistent_xyz"])

    # 71. sum
    add("sum", "bsd", stdin=b"hello\n")
    add("sum", "sysv", ["-s"], stdin=b"hello\n")

    # 72. tac
    add("tac", "default", stdin=b"1\n2\n3\n")
    add("tac", "sep-before", ["-b", "-s", ","], stdin=b",a,b,c")

    # 73. tail
    add("tail", "lines-2", ["-n", "2"], stdin=b"1\n2\n3\n4\n")
    add("tail", "plus-3", ["-n", "+3"], stdin=b"1\n2\n3\n4\n")
    add("tail", "bytes-4", ["-c", "4"], stdin=b"abcdefg")

    # 74. tee
    add("tee", "single", ["out.txt"], stdin=b"tee_payload\n", compare_fs=True)
    add("tee", "append", ["-a", "out.txt"], stdin=b"line2\n", setup=mk_text({"out.txt": b"line1\n"}), compare_fs=True)

    # 75. timeout
    add("timeout", "succeeds", ["2", "{BIN_TRUE}"])
    add("timeout", "expires", ["0.1", "{BIN_SLEEP}", "5"])

    # 76. touch
    add("touch", "create", ["new.txt"], compare_fs=True)
    add("touch", "no-create", ["-c", "missing.txt"], compare_fs=True)

    # 77. tr
    add("tr", "classes", ["[:lower:]", "[:upper:]"], stdin=b"hello 123!\n")
    add("tr", "delete-squeeze", ["-ds", "0-9", " "], stdin=b"a  123   b")
    add("tr", "complement-del", ["-cd", "a-z"], stdin=b"a1b2c3!")

    # 78. true
    add("true", "default", [])
    add("true", "with-args", ["anything"])

    # 79. truncate
    add("truncate", "exact", ["-s", "16", "f.bin"], compare_fs=True)
    add("truncate", "shrink", ["-s", "-4", "f.bin"], setup=mk_text({"f.bin": b"0123456789"}), compare_fs=True)

    # 80. tsort
    add("tsort", "dag", stdin=b"a b\nb c\nc d\n")
    add("tsort", "odd-tokens", stdin=b"a b c\n")

    # 81. tty
    add("tty", "not-a-tty", [], stdin=b"")
    add("tty", "silent", ["-s"], stdin=b"")

    # 82. uname
    add("uname", "kernel-name", ["-s"])
    add("uname", "machine", ["-m"])
    add("uname", "all", ["-a"])

    # 83. unexpand
    add("unexpand", "leading", stdin=b"        hello\n")
    add("unexpand", "all-t4", ["-a", "-t", "4"], stdin=b"a   b   c\n")

    # 84. uniq
    add("uniq", "default", stdin=b"a\na\nb\nc\nc\nc\n")
    add("uniq", "count", ["-c"], stdin=b"a\na\nb\n")
    add("uniq", "repeated-only", ["-d"], stdin=b"a\na\nb\nc\nc\n")
    add("uniq", "unique-only", ["-u"], stdin=b"a\na\nb\nc\nc\n")
    add("uniq", "ignore-case", ["-i"], stdin=b"Foo\nfoo\nbar\n")

    # 85. unlink
    add("unlink", "file", ["f.txt"], setup=mk_text({"f.txt": b"bye"}), compare_fs=True)
    add("unlink", "missing", ["nonexistent_xyz"])

    # 86. uptime (volatile -> compare exit code + non-empty)
    add("uptime", "default", [], stdout_transform=norm_nonempty, skip_on_win=True)

    # 87. wc
    add("wc", "stdin-all", stdin=b"one two\nthree\n")
    add("wc", "lines-words-bytes", ["-l", "-w", "-c"], stdin=b"one two\nthree\n")
    add("wc", "max-line-len", ["-L"], stdin=b"short\nlonger line\n")
    add("wc", "multi-file", ["a.txt", "b.txt"], setup=mk_text({"a.txt": b"a b\n", "b.txt": b"c\nd\n"}))

    # 88. who
    add("who", "default", [], check_exit_only=True, skip_on_win=True)

    # 89. whoami
    add("whoami", "default", [])

    # 90. yes
    add("yes", "default-y", [], max_stdout_bytes=64)
    add("yes", "multi-arg", ["hello", "world"], max_stdout_bytes=64)

    # --- 17 Additional GNU Coreutils 9.x Utilities (91..107) ---
    # 91. arch
    add("arch", "default", [])

    # 92..97. sha1sum / sha224sum / sha256sum / sha384sum / sha512sum / b2sum
    for h_util in ("sha1sum", "sha224sum", "sha256sum", "sha384sum", "sha512sum", "b2sum"):
        add(h_util, "stdin-abc", stdin=b"abc")
        add(h_util, "stdin-empty", stdin=b"")
        add(h_util, "tag-file", ["--tag", "a.txt"], setup=mk_text({"a.txt": b"coreutils-cpp\n"}))
    add("b2sum", "length-128", ["-l", "128"], stdin=b"abc")

    # 98. base32
    add("base32", "encode", stdin=b"foobar")
    add("base32", "decode", ["-d"], stdin=b"MZXW6YTBOI======\n")

    # 99. basenc
    add("basenc", "base16", ["--base16"], stdin=b"Hello!")
    add("basenc", "base16-dec", ["--base16", "-d"], stdin=b"48656C6C6F21\n")
    add("basenc", "base64url", ["--base64url"], stdin=b"\xfb\xff\xfe")
    add("basenc", "base2msbf", ["--base2msbf"], stdin=b"AB")
    add("basenc", "z85", ["--z85"], stdin=b"\x86\x4f\xd2\x6f\xb5\x59\xf7\x5b")

    # 100. test
    add("test", "int-lt-true", ["2", "-lt", "3"])
    add("test", "int-lt-false", ["5", "-lt", "3"])
    add("test", "str-eq", ["abc", "=", "abc"])
    add("test", "compound-not", ["!", "-z", "hello", "-a", "10", "-ge", "10"])
    add("test", "file-exists", ["-f", "a.txt"], setup=mk_text({"a.txt": b"x"}))
    add("test", "empty", [])

    # 101. dir
    add("dir", "one-per-line", ["-1"], setup=mk_tree_for_ls)

    # 102. vdir
    add("vdir", "basic", ["-1"], setup=mk_tree_for_ls)

    # 103. dircolors
    add("dircolors", "bourne", ["-b"], stdout_transform=norm_nonempty)
    add("dircolors", "csh", ["-c"], stdout_transform=norm_nonempty)

    # 104. sync (scoped to a single sandbox file, never global)
    add("sync", "single-file", ["f.txt"], setup=mk_text({"f.txt": b"syncme"}))

    # 105. stty (non-tty stdin -> compare exit status)
    add("stty", "not-a-tty", [], stdin=b"", check_exit_only=True, skip_on_win=True)

    # 106. stdbuf
    add("stdbuf", "unbuffered-echo", ["-o0", "{BIN_ECHO}", "hello_stdbuf"], skip_on_win=True)

    # 107. users
    add("users", "default", [], check_exit_only=True, skip_on_win=True)

    return cases


def format_block(text: str, max_len: int = 800) -> str:
    if len(text) > max_len:
        text = text[:max_len] + f"\n... (truncated, total {len(text)} chars)"
    return text.replace("```", "` ` `")


def write_markdown_report(
    report_path: Path,
    os_label: str,
    gnu_version: str,
    sandbox_mode: str,
    outcomes: list[CaseOutcome],
):
    report_path.parent.mkdir(parents=True, exist_ok=True)
    now_utc = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")

    total = len(outcomes)
    exact = sum(1 for o in outcomes if o.status == "EXACT")
    stderr_only = sum(1 for o in outcomes if o.status == "STDERR_WORDING_DIFF")
    diffs = sum(1 for o in outcomes if o.status == "DIFF")
    skipped = sum(1 for o in outcomes if o.status == "SKIPPED")

    # Group per utility
    by_util: dict[str, list[CaseOutcome]] = {u: [] for u in ALL_107}
    for o in outcomes:
        by_util.setdefault(o.util, []).append(o)

    lines: list[str] = []
    lines.append(f"# GNU Coreutils Differential Report — {os_label}")
    lines.append("")
    lines.append(f"- **Generated:** {now_utc}")
    lines.append(f"- **Platform:** `{platform.system()} {platform.release()} ({platform.machine()})`")
    lines.append(f"- **Reference GNU Coreutils:** `{gnu_version}`")
    lines.append(f"- **Sandbox:** {sandbox_mode}")
    lines.append("")
    lines.append("## Summary")
    lines.append("")
    lines.append("| Metric | Count |")
    lines.append("| :--- | ---: |")
    lines.append(f"| Total test cases (across 107 utilities) | {total} |")
    lines.append(f"| Exact match (exit code + stdout + stderr + fs) | {exact} |")
    lines.append(f"| Functional match (stderr wording differs only) | {stderr_only} |")
    lines.append(f"| Functional differences (exit code / stdout / stderr presence / fs) | {diffs} |")
    lines.append(f"| Skipped (OS-specific or reference binary unavailable) | {skipped} |")
    lines.append("")

    # Per-utility status table
    lines.append("## Per-Utility Parity Matrix (107 / 107)")
    lines.append("")
    lines.append("| Utility | Status | Exact | Stderr Wording | Diffs | Skipped |")
    lines.append("| :--- | :--- | ---: | ---: | ---: | ---: |")
    for u in ALL_107:
        u_outs = by_util.get(u, [])
        ue = sum(1 for o in u_outs if o.status == "EXACT")
        uw = sum(1 for o in u_outs if o.status == "STDERR_WORDING_DIFF")
        ud = sum(1 for o in u_outs if o.status == "DIFF")
        us = sum(1 for o in u_outs if o.status == "SKIPPED")
        if ud > 0:
            badge = "DIFF"
        elif uw > 0:
            badge = "STDERR_DIFF"
        elif ue > 0:
            badge = "EXACT"
        else:
            badge = "SKIPPED"
        lines.append(f"| `{u}` | **{badge}** | {ue} | {uw} | {ud} | {us} |")
    lines.append("")

    # Detailed functional differences
    func_diffs = [o for o in outcomes if o.status == "DIFF"]
    lines.append(f"## Functional Differences ({len(func_diffs)})")
    lines.append("")
    if not func_diffs:
        lines.append("No functional differences detected!")
        lines.append("")
    else:
        for o in func_diffs:
            lines.append(f"### `{o.util}` — `{o.case_id}`")
            lines.append(f"- **Args:** `{o.args}`")
            lines.append(f"- **Mismatch:** {', '.join(o.reasons)}")
            lines.append(f"- **Exit Code:** GNU=`{o.gnu_rc}` vs coreutils-cpp=`{o.cpp_rc}`")
            if o.gnu_stdout != o.cpp_stdout:
                diff_txt = "".join(difflib.unified_diff(
                    o.gnu_stdout.splitlines(keepends=True),
                    o.cpp_stdout.splitlines(keepends=True),
                    fromfile="GNU stdout",
                    tofile="coreutils-cpp stdout",
                ))
                lines.append("- **Stdout Diff:**")
                lines.append("```diff")
                lines.append(format_block(diff_txt or f"GNU={o.gnu_stdout!r}\ncpp={o.cpp_stdout!r}"))
                lines.append("```")
            if o.gnu_stderr != o.cpp_stderr:
                lines.append("- **Stderr:**")
                lines.append("```text")
                lines.append(f"GNU stderr:\n{format_block(o.gnu_stderr)}")
                lines.append(f"---\ncoreutils-cpp stderr:\n{format_block(o.cpp_stderr)}")
                lines.append("```")
            if o.fs_diff:
                lines.append("- **Filesystem Diff:**")
                lines.append("```text")
                lines.append(format_block(o.fs_diff))
                lines.append("```")
            lines.append("")

    # Detailed stderr wording differences
    wording_diffs = [o for o in outcomes if o.status == "STDERR_WORDING_DIFF"]
    lines.append(f"## Stderr Wording Differences ({len(wording_diffs)})")
    lines.append("")
    if not wording_diffs:
        lines.append("No stderr wording differences detected!")
        lines.append("")
    else:
        for o in wording_diffs:
            lines.append(f"### `{o.util}` — `{o.case_id}`")
            lines.append(f"- **Args:** `{o.args}` (Exit code matched: `{o.cpp_rc}`)")
            lines.append("```text")
            lines.append(f"GNU: {format_block(o.gnu_stderr.strip(), 400)}")
            lines.append(f"CPP: {format_block(o.cpp_stderr.strip(), 400)}")
            lines.append("```")
            lines.append("")

    report_path.write_text("\n".join(lines), encoding="utf-8")


def main():
    ap = argparse.ArgumentParser(description="Sandboxed GNU Coreutils differential test runner")
    ap.add_argument("--bin-dir", required=True, type=Path, help="Path to coreutils-cpp build/bin directory")
    ap.add_argument("--gnu-bin-dir", type=Path, default=None, help="Optional path to GNU coreutils bin directory")
    ap.add_argument("--os-name", default=SYSTEM.lower(), help="OS label for report (linux, macos, windows)")
    ap.add_argument("--report", type=Path, default=None, help="Output Markdown diff report path")
    ap.add_argument("--fail-on-diff", action="store_true", help="Exit with code 1 if any functional diff is found")
    ap.add_argument("--i-know-what-i-am-doing-allow-root", action="store_true")
    args = ap.parse_args()

    if is_privileged_user() and not args.i_know_what_i_am_doing_allow_root:
        print("REFUSED: Never run differential tests as root/Administrator!", file=sys.stderr)
        sys.exit(2)

    cases = build_all_cases()
    covered = {c.util for c in cases}
    assert covered == set(ALL_107), f"Missing utilities in differential matrix: {set(ALL_107) - covered}"

    gnu_ver = detect_gnu_version(args.gnu_bin_dir)

    with tempfile.TemporaryDirectory(prefix="coreutils_gnudiff_sandbox_") as sb_td:
        harness = DifferentialHarness(args.bin_dir, args.gnu_bin_dir, Path(sb_td))
        outcomes = [harness.run_case(c, i) for i, c in enumerate(cases)]

    sandbox_mode = (
        "macOS Seatbelt kernel sandbox + POSIX rlimits"
        if harness.use_seatbelt
        else ("POSIX rlimits + isolated workspaces" if not IS_WIN else "Windows isolated process groups + workspaces")
    )

    if args.report:
        write_markdown_report(args.report, args.os_name, gnu_ver, sandbox_mode, outcomes)
        print(f"Wrote GNU differential report to: {args.report}")

    exact = sum(1 for o in outcomes if o.status == "EXACT")
    stderr_only = sum(1 for o in outcomes if o.status == "STDERR_WORDING_DIFF")
    diffs = sum(1 for o in outcomes if o.status == "DIFF")
    skipped = sum(1 for o in outcomes if o.status == "SKIPPED")

    print(
        f"GNU diff summary ({args.os_name}): "
        f"{exact} exact, {stderr_only} stderr-wording-diff, {diffs} functional-diff, {skipped} skipped "
        f"(total {len(outcomes)} cases across 107 utilities)"
    )

    if args.fail_on_diff and diffs > 0:
        sys.exit(1)
    sys.exit(0)


if __name__ == "__main__":
    main()
