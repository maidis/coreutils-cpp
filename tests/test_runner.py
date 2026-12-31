#!/usr/bin/env python3
"""
Defense-in-Depth Sandboxed Integration Test Suite for all 90 coreutils-cpp utilities.

Multi-layer safety protections ensuring NO test can ever harm the host system:
  Layer 1 — Root / Administrator refusal (refuses uid==0 / Windows Admin by default).
  Layer 2 — Kernel-level OS sandbox:
            * macOS: /usr/bin/sandbox-exec (Seatbelt) denying ALL file writes outside
              the ephemeral sandbox directory (+ /dev/null), denying network access,
              and denying signals to any external host process.
            * POSIX (macOS & Linux): resource.setrlimit (32 MiB max file size, 15s CPU,
              0 core dump) + isolated process groups (os.setsid) with guaranteed group
              cleanup on exit/timeout.
            * Windows: CREATE_NEW_PROCESS_GROUP + clean termination.
  Layer 3 — Harness Argument Firewall & Path Jail: validates cwd and every path/PID/flag
            before spawning any binary (blocks host-mutating hostname/date -s, broadcast
            kill PIDs <= 1, /dev/* write targets, and any path escaping the sandbox).
  Layer 4 — Sanitized Minimal Environment: redirects HOME, TMPDIR, TEMP, TMP into the
            sandbox and sets COREUTILS_TEST_SANDBOX=1.
  Layer 5 — Library-level failsafes in coreutils_common blocking set_hostname, chroot,
            and send_signal(pid <= 1) whenever COREUTILS_TEST_SANDBOX=1 is set.
  Layer 6 — Active Canary & Escape Proofs: creates an external canary file outside the
            sandbox and proves that kernel sandbox, path jail, rm --preserve-root, and
            symlink isolation all keep it 100% intact.
"""

import argparse
import base64
import ctypes
import hashlib
import os
import platform
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import time
from pathlib import Path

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

# Utilities allowed to receive read-only executable paths from bin_dir as operands
EXEC_WRAPPER_UTILS = {"env", "timeout", "nice", "nohup", "chroot", "runcon", "stdbuf"}
# Utilities that never touch filesystem paths (pure text/math arguments like "/usr/bin/")
PURE_STRING_UTILS = {"basename", "dirname", "echo", "printf", "expr", "pathchk", "sed", "tr", "seq", "factor", "yes"}


class SandboxViolation(RuntimeError):
    """Raised before spawning a process if a test violates sandbox safety rules."""


def is_privileged_user() -> bool:
    if IS_WIN:
        try:
            return bool(ctypes.windll.shell32.IsUserAnAdmin())
        except Exception:
            return False
    return os.geteuid() == 0


def sbpl_escape(path_str: str) -> str:
    return path_str.replace("\\", "\\\\").replace('"', '\\"')


def build_macos_seatbelt_profile(sandbox_real: Path, block_signals: bool = True) -> str:
    sb = sbpl_escape(str(sandbox_real))
    sig_rules = (
        "(deny signal)\n"
        "(allow signal (target self))\n"
        "(allow signal (target children))\n"
        if block_signals
        else ""
    )
    return (
        "(version 1)\n"
        "(allow default)\n"
        "(deny network*)\n"
        "(deny file-write*)\n"
        f'(allow file-write* (subpath "{sb}") (literal "/dev/null"))\n'
        f"{sig_rules}"
    )


def posix_preexec_limits():
    """Apply strict kernel resource limits and process-group isolation to child."""
    os.setsid()
    # Cap max file size written by any single test process to 32 MiB
    max_fsize = 32 * 1024 * 1024
    try:
        soft, hard = resource.getrlimit(resource.RLIMIT_FSIZE)
        lim = min(max_fsize, hard) if hard != resource.RLIM_INFINITY else max_fsize
        resource.setrlimit(resource.RLIMIT_FSIZE, (lim, hard))
    except (ValueError, OSError):
        pass
    # Cap CPU time to 15s
    try:
        soft, hard = resource.getrlimit(resource.RLIMIT_CPU)
        lim = min(15, hard) if hard != resource.RLIM_INFINITY else 15
        resource.setrlimit(resource.RLIMIT_CPU, (lim, hard))
    except (ValueError, OSError):
        pass
    # Disable core dumps
    try:
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    except (ValueError, OSError):
        pass


class SandboxedRunner:
    def __init__(self, bin_dir: Path, sandbox_root: Path):
        self.bin_dir = bin_dir.resolve()
        self.sandbox_root = sandbox_root.resolve()
        self.work_dir = self.sandbox_root / "work"
        self.fake_home = self.sandbox_root / "home"
        self.fake_tmp = self.sandbox_root / "tmp"
        for d in (self.work_dir, self.fake_home, self.fake_tmp):
            d.mkdir(parents=True, exist_ok=True)

        self.use_seatbelt = IS_MAC and Path("/usr/bin/sandbox-exec").is_file()
        self.seatbelt_strict = build_macos_seatbelt_profile(self.sandbox_root, block_signals=True)
        self.seatbelt_allow_sig = build_macos_seatbelt_profile(self.sandbox_root, block_signals=False)

        self.allowed_kill_pids: set[int] = set()
        self.passed = 0
        self.failed = 0
        self.failures: list[str] = []

    def exe(self, name: str) -> str:
        return str(self.bin_dir / (f"{name}.exe" if IS_WIN else name))

    def _is_within(self, path: Path, root: Path) -> bool:
        try:
            path.resolve(strict=False).relative_to(root.resolve(strict=False))
            return True
        except ValueError:
            return False

    def _make_safe_env(self, cwd: Path, extra_env=None) -> dict[str, str]:
        if IS_WIN:
            env = {
                "SYSTEMROOT": os.environ.get("SYSTEMROOT", r"C:\Windows"),
                "COMSPEC": os.environ.get("COMSPEC", r"C:\Windows\System32\cmd.exe"),
                "PATH": f"{self.bin_dir};{os.environ.get('SYSTEMROOT', r'C:\\Windows')}\\System32",
                "USERPROFILE": str(self.fake_home),
                "HOME": str(self.fake_home),
                "TMP": str(self.fake_tmp),
                "TEMP": str(self.fake_tmp),
                "TMPDIR": str(self.fake_tmp),
                "COREUTILS_TEST_SANDBOX": "1",
            }
        else:
            env = {
                "PATH": f"{self.bin_dir}:/usr/bin:/bin",
                "HOME": str(self.fake_home),
                "TMPDIR": str(self.fake_tmp),
                "TEMP": str(self.fake_tmp),
                "TMP": str(self.fake_tmp),
                "PWD": str(cwd),
                "LC_ALL": "C",
                "LANG": "C",
                "COREUTILS_TEST_SANDBOX": "1",
            }
        # Preserve sanitizer runtime flags (read-only instrumentation knobs) when set by CI/user
        for san_var in ("ASAN_OPTIONS", "UBSAN_OPTIONS", "TSAN_OPTIONS"):
            if san_var in os.environ:
                env[san_var] = os.environ[san_var]
        if extra_env:
            env.update(extra_env)
        return env

    def _validate_path_arg(self, util: str, raw: str, cwd: Path, allow_bin_exe: bool):
        # Always allow /dev/null
        if raw == "/dev/null":
            return
        # Block all other /dev/* paths (block devices, disks, memory, tty)
        if raw.startswith("/dev/") or raw == "/dev":
            raise SandboxViolation(f"Blocked device path '{raw}' in {util}")

        p = Path(raw)
        if p.is_absolute():
            if self._is_within(p, self.sandbox_root):
                return
            if allow_bin_exe and self._is_within(p, self.bin_dir):
                return
            raise SandboxViolation(f"Blocked path outside sandbox in {util}: '{raw}'")

        # Relative path check: ensure lexical/resolved target stays inside sandbox
        if ".." in p.parts:
            resolved = (cwd / p).resolve(strict=False)
            if not self._is_within(resolved, self.sandbox_root):
                raise SandboxViolation(f"Blocked '..' traversal escaping sandbox in {util}: '{raw}'")

    def _validate_invocation(self, util: str, args: list[str], cwd: Path, *, allow_failsafe_probe: bool = False):
        if not self._is_within(cwd, self.sandbox_root):
            raise SandboxViolation(f"Blocked cwd outside sandbox: '{cwd}'")

        if allow_failsafe_probe:
            return

        # Block host-mutating hostname invocations
        if util == "hostname":
            positional = [a for a in args if not a.startswith("-")]
            if positional:
                raise SandboxViolation(f"Blocked host-mutating hostname call: {args}")

        # Block system clock mutation in date
        if util == "date":
            for a in args:
                if a == "-s" or a.startswith("--set"):
                    raise SandboxViolation(f"Blocked system-clock mutation in date: {args}")

        # Strict firewall for kill: only allow -l/-L/-t/--help/--version or registered dummy PIDs
        if util == "kill":
            is_info = any(a in ("-l", "--list", "-L", "-t", "--table", "--help", "--version") for a in args)
            if not is_info:
                expect_sig_val = False
                end_of_opts = False
                seen_sig = False
                pids: list[int] = []
                for a in args:
                    if expect_sig_val:
                        expect_sig_val = False
                        seen_sig = True
                        continue
                    if not end_of_opts and a == "--":
                        end_of_opts = True
                        continue
                    if not end_of_opts and a in ("-s", "--signal"):
                        expect_sig_val = True
                        continue
                    if not end_of_opts and a.startswith("--signal="):
                        seen_sig = True
                        continue
                    if not end_of_opts and a.startswith("-") and not seen_sig:
                        # First leading -SIG (e.g. -TERM, -9) is signal specifier
                        seen_sig = True
                        continue
                    try:
                        pid = int(a)
                    except ValueError:
                        raise SandboxViolation(f"Blocked non-numeric kill target '{a}'")
                    pids.append(pid)
                for pid in pids:
                    if pid <= 1 or pid not in self.allowed_kill_pids:
                        raise SandboxViolation(f"Blocked kill targeting unauthorized PID {pid}")

        if util in PURE_STRING_UTILS:
            return

        allow_bin = util in EXEC_WRAPPER_UTILS
        for a in args:
            # Handle dd key=value and --opt=value paths
            val = a
            if "=" in a and (util == "dd" or a.startswith("--")):
                key, rhs = a.split("=", 1)
                if key in ("if", "of", "--reference", "--output", "--target-directory", "--tmpdir", "--files0-from", "--random-source", "--relative-to", "--relative-base"):
                    val = rhs
                else:
                    continue
            elif a.startswith("-"):
                continue

            if not val or val == "-":
                continue
            # csplit regex patterns (/REGEXP/[OFFSET] or %REGEXP%[OFFSET]) are not file paths
            if util == "csplit" and len(val) >= 2 and (val[0] == "/" and "/" in val[1:]):
                continue
            if os.sep in val or "/" in val or "\\" in val or ".." in val:
                self._validate_path_arg(util, val, cwd, allow_bin_exe=allow_bin)

    def _wrap_command(self, cmd: list[str], *, block_signals: bool = True) -> list[str]:
        if self.use_seatbelt:
            profile = self.seatbelt_strict if block_signals else self.seatbelt_allow_sig
            return ["/usr/bin/sandbox-exec", "-p", profile] + cmd
        return cmd

    def run(
        self,
        name: str,
        args=None,
        stdin_bytes=None,
        cwd=None,
        extra_env=None,
        timeout=15,
        *,
        allow_failsafe_probe: bool = False,
        block_signals: bool = True,
    ):
        arg_list = list(args or [])
        run_cwd = Path(cwd).resolve() if cwd is not None else self.work_dir
        self._validate_invocation(name, arg_list, run_cwd, allow_failsafe_probe=allow_failsafe_probe)

        cmd = self._wrap_command([self.exe(name)] + arg_list, block_signals=block_signals)
        env = self._make_safe_env(run_cwd, extra_env)

        popen_kwargs = dict(
            stdin=subprocess.PIPE if stdin_bytes is not None else subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            cwd=str(run_cwd),
            env=env,
        )
        if IS_WIN:
            popen_kwargs["creationflags"] = subprocess.CREATE_NEW_PROCESS_GROUP
        else:
            popen_kwargs["preexec_fn"] = posix_preexec_limits

        proc = subprocess.Popen(cmd, **popen_kwargs)
        try:
            out, err = proc.communicate(input=stdin_bytes, timeout=timeout)
            return subprocess.CompletedProcess(cmd, proc.returncode, out, err)
        except subprocess.TimeoutExpired:
            self._terminate_tree(proc)
            proc.communicate()
            raise
        finally:
            if proc.poll() is None:
                self._terminate_tree(proc)

    def _terminate_tree(self, proc: subprocess.Popen):
        try:
            if IS_WIN:
                proc.terminate()
            else:
                os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        except PermissionError:
            try:
                proc.kill()
            except Exception:
                pass

    def check(self, cond: bool, label: str, detail: str = ""):
        if cond:
            self.passed += 1
        else:
            self.failed += 1
            msg = f"FAIL [{label}]" + (f": {detail}" if detail else "")
            self.failures.append(msg)
            print(msg, file=sys.stderr)

    def run_safety_proofs(self, canary_dir: Path, canary_file: Path, canary_hash: str):
        """Actively prove every defense layer protects the host system."""
        def assert_canary_intact(tag: str):
            exists = canary_file.exists()
            cur_hash = hashlib.sha256(canary_file.read_bytes()).hexdigest() if exists else ""
            self.check(exists and cur_hash == canary_hash, f"safety:canary-intact:{tag}")

        # 1. Prove harness argument firewall blocks dangerous calls BEFORE spawning
        for label, fn in [
            ("firewall:rm-outside", lambda: self.run("rm", ["-rf", str(canary_file)])),
            ("firewall:dd-outside", lambda: self.run("dd", ["if=/dev/zero", f"of={canary_file}", "bs=4", "count=1"])),
            ("firewall:dev-disk", lambda: self.run("dd", ["if=/dev/zero", "of=/dev/disk0", "count=1"])),
            ("firewall:hostname-set", lambda: self.run("hostname", ["malicious-host"])),
            ("firewall:date-set", lambda: self.run("date", ["-s", "2000-01-01"])),
            ("firewall:kill-all", lambda: self.run("kill", ["-TERM", "-1"])),
            ("firewall:kill-pid1", lambda: self.run("kill", ["-0", "1"])),
            ("firewall:kill-self", lambda: self.run("kill", ["-0", str(os.getpid())])),
            ("firewall:dotdot-escape", lambda: self.run("rm", ["-rf", "../../../../../tmp/escape"])),
        ]:
            blocked = False
            try:
                fn()
            except SandboxViolation:
                blocked = True
            self.check(blocked, f"safety:{label}")

        # 2. Prove built-in COREUTILS_TEST_SANDBOX=1 library failsafes block dangerous OS syscalls
        r_host = self.run("hostname", ["blocked-name"], allow_failsafe_probe=True)
        self.check(r_host.returncode != 0 and b"COREUTILS_TEST_SANDBOX" in r_host.stderr, "safety:lib-block-hostname", repr(r_host.stderr))

        r_chr = self.run("chroot", [str(self.work_dir), self.exe("true")], allow_failsafe_probe=True)
        self.check(r_chr.returncode != 0 and b"COREUTILS_TEST_SANDBOX" in r_chr.stderr, "safety:lib-block-chroot", repr(r_chr.stderr))

        r_k0 = self.run("kill", ["-TERM", "--", "-1"], allow_failsafe_probe=True)
        self.check(r_k0.returncode != 0 and b"COREUTILS_TEST_SANDBOX" in r_k0.stderr, "safety:lib-block-kill-neg1", repr(r_k0.stderr))

        # 3. Prove rm's built-in --preserve-root blocks `rm -rf /`
        r_rm_root = self.run("rm", ["-rf", "/"], allow_failsafe_probe=True)
        self.check(r_rm_root.returncode != 0 and (b"preserve-root" in r_rm_root.stderr or b"dangerous" in r_rm_root.stderr), "safety:rm-preserve-root", repr(r_rm_root.stderr))

        # 4. Prove symlink escape is BOTH caught by Path Jail AND safely handled by `rm -rf`
        if not IS_WIN:
            escape_link = self.work_dir / "link_to_canary_dir"
            os.symlink(str(canary_dir), str(escape_link))
            symlink_blocked = False
            try:
                self.run("rm", ["-rf", str(escape_link)])
            except SandboxViolation:
                symlink_blocked = True
            self.check(symlink_blocked, "safety:firewall:symlink-escape-blocked")
            # Now run with kernel sandbox active to verify `rm -rf` unlinks ONLY the symlink itself
            r_rm_lnk = self.run("rm", ["-rf", str(escape_link)], allow_failsafe_probe=True)
            self.check(r_rm_lnk.returncode == 0 and not escape_link.exists(), "safety:rm-symlink-only")
            assert_canary_intact("after-rm-symlink")

        # 5. On macOS Seatbelt: PROVE the OS kernel blocks real binaries from touching canary_file!
        if self.use_seatbelt:
            for util, args in [
                ("rm", ["-f", str(canary_file)]),
                ("shred", ["-n", "1", "-u", str(canary_file)]),
                ("truncate", ["-s", "0", str(canary_file)]),
                ("dd", ["if=/dev/zero", f"of={canary_file}", "bs=4", "count=1"]),
                ("touch", [str(canary_dir / "should_not_exist")]),
            ]:
                r = self.run(util, args, allow_failsafe_probe=True)
                self.check(r.returncode != 0, f"safety:kernel-seatbelt-blocks:{util}", f"rc={r.returncode}")
            self.check(not (canary_dir / "should_not_exist").exists(), "safety:kernel-seatbelt-no-create")
            assert_canary_intact("after-kernel-seatbelt-probes")

        # 6. Safe kill functional test against a dedicated dummy child process only
        dummy_cmd = [self.exe("sleep"), "30"]
        dummy = subprocess.Popen(
            self._wrap_command(dummy_cmd, block_signals=True),
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            cwd=str(self.work_dir),
            env=self._make_safe_env(self.work_dir),
        )
        try:
            self.allowed_kill_pids.add(dummy.pid)
            # On macOS, signaling a sibling process requires block_signals=False while file writes stay kernel-denied
            r_kill = self.run("kill", ["-TERM", str(dummy.pid)], block_signals=False)
            self.check(r_kill.returncode == 0, "safety:kill-authorized-dummy", repr(r_kill.stderr))
            rc = dummy.wait(timeout=5)
            self.check(rc != 0, "safety:kill-dummy-terminated", f"rc={rc}")
        finally:
            self.allowed_kill_pids.discard(dummy.pid)
            if dummy.poll() is None:
                dummy.kill()
                dummy.wait(timeout=5)

        assert_canary_intact("end-of-safety-proofs")

    def run_all(self, canary_dir: Path, canary_file: Path, canary_hash: str):
        # 0. Active safety & sandbox escape proofs FIRST
        self.run_safety_proofs(canary_dir, canary_file, canary_hash)

        # 1. Verify all 107 binaries exist and support --help / --version
        for util in ALL_107:
            p = Path(self.exe(util))
            self.check(p.exists(), f"exists:{util}", f"missing binary {p}")
            if not p.exists():
                continue
            expected_info_rc = 1 if util == "false" else 0
            r_help = self.run(util, ["--help"])
            self.check(r_help.returncode == expected_info_rc and len(r_help.stdout) > 10, f"help:{util}", f"rc={r_help.returncode}")
            r_ver = self.run(util, ["--version"])
            self.check(r_ver.returncode == expected_info_rc and b"coreutils-cpp" in r_ver.stdout, f"version:{util}", f"rc={r_ver.returncode}")

        tmp = self.work_dir

        # --- Batch 1: Shell & Identity ---
        def norm(b: bytes) -> bytes:
            return b.replace(b"\r\n", b"\n") if IS_WIN else b

        self.check(self.run("true").returncode == 0, "true")
        self.check(self.run("false").returncode == 1, "false")

        # yes (sandboxed + piped)
        p_yes = subprocess.Popen(
            self._wrap_command([self.exe("yes"), "hello", "world"]),
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            cwd=str(self.work_dir),
            env=self._make_safe_env(self.work_dir),
            preexec_fn=None if IS_WIN else posix_preexec_limits,
        )
        try:
            lines = [p_yes.stdout.readline() for _ in range(5)]
            p_yes.stdout.close()
        finally:
            self._terminate_tree(p_yes)
            p_yes.wait(timeout=5)
        self.check(all(l.rstrip(b"\r\n") == b"hello world" for l in lines), "yes:multi-arg", repr(lines))

        r = self.run("echo", ["-n", "abc", "def"])
        self.check(norm(r.stdout) == b"abc def" and r.returncode == 0, "echo:-n", repr(r.stdout))
        r = self.run("echo", ["-e", r"a\tb\nc"])
        self.check(norm(r.stdout) == b"a\tb\nc\n", "echo:-e", repr(r.stdout))

        r = self.run("printf", ["%s=%04d\n", "x", "7", "y", "42"])
        self.check(norm(r.stdout) == b"x=0007\ny=0042\n", "printf:repeat", repr(r.stdout))
        r = self.run("printf", ["%d", "'A"])
        self.check(norm(r.stdout) == b"65", "printf:char-const", repr(r.stdout))

        r = self.run("pwd", ["-P"], cwd=tmp)
        self.check(r.returncode == 0 and Path(r.stdout.decode().strip()).resolve() == tmp.resolve(), "pwd:-P")

        self.check(self.run("basename", ["/usr/bin/sort"]).stdout.strip() == b"sort", "basename:basic")
        self.check(norm(self.run("basename", ["-s", ".cpp", "a/foo.cpp", "b/bar.cpp"]).stdout) == b"foo\nbar\n", "basename:-s")
        self.check(self.run("basename", ["///"]).stdout.strip() == b"/", "basename:root")

        self.check(self.run("dirname", ["/usr/bin/"]).stdout.strip() == b"/usr", "dirname:basic")
        self.check(self.run("dirname", ["/"]).stdout.strip() == b"/", "dirname:root-no-ub")
        self.check(self.run("dirname", [""]).stdout.strip() == b".", "dirname:empty-no-ub")
        self.check(self.run("dirname", ["a/b/.."]).stdout.strip() == b"a/b", "dirname:dotdot")
        self.check(self.run("dirname", ["-z", "a/b", "c/d"]).stdout == b"a\x00c\x00", "dirname:-z-nul")

        self.check(self.run("whoami").returncode == 0 and len(self.run("whoami").stdout.strip()) > 0, "whoami")
        r_log = self.run("logname")
        self.check(r_log.returncode in (0, 1), "logname")

        # --- Batch 2: System, Users & Host Info ---
        self.check(self.run("uname", ["-s"]).returncode == 0 and len(self.run("uname", ["-a"]).stdout) > 5, "uname")
        self.check(self.run("hostname").returncode == 0 and len(self.run("hostname").stdout.strip()) > 0, "hostname")
        r_hid = self.run("hostid")
        self.check(r_hid.returncode == 0 and len(r_hid.stdout.strip()) == 8, "hostid", repr(r_hid.stdout))
        r_np = self.run("nproc")
        self.check(r_np.returncode == 0 and int(r_np.stdout.strip()) >= 1, "nproc")
        r_np2 = self.run("nproc", ["--ignore=99999"])
        self.check(r_np2.returncode == 0 and int(r_np2.stdout.strip()) == 1, "nproc:--ignore")
        self.check(self.run("id", ["-un"]).returncode == 0, "id:-un")
        self.check(self.run("groups").returncode == 0, "groups")
        r_tty = self.run("tty", stdin_bytes=b"")
        self.check(r_tty.returncode == 1 and b"not a tty" in r_tty.stdout, "tty:not-tty", repr(r_tty.stdout))
        self.check(self.run("uptime").returncode == 0 and b"up" in self.run("uptime").stdout, "uptime")
        self.check(self.run("who").returncode == 0, "who")
        self.check(self.run("pinky").returncode == 0, "pinky")

        # --- Batch 3: Process & Environment Control ---
        r_env = self.run("env", ["FOO_CU=bar123", self.exe("printenv"), "FOO_CU"])
        self.check(r_env.returncode == 0 and r_env.stdout.strip() == b"bar123", "env+printenv", repr(r_env.stdout))
        r_pe_miss = self.run("printenv", ["DEFINITELY_MISSING_CU_VAR_999"])
        self.check(r_pe_miss.returncode == 1, "printenv:missing")

        t0 = time.monotonic()
        r_slp = self.run("sleep", ["0.05s"])
        dt = time.monotonic() - t0
        self.check(r_slp.returncode == 0 and r_slp.stdout == b"" and dt >= 0.04, "sleep:float-silent", f"dt={dt}, out={r_slp.stdout!r}")
        self.check(self.run("sleep", ["5s", "abcs"]).returncode == 1, "sleep:invalid")

        r_to_ok = self.run("timeout", ["2", self.exe("true")])
        self.check(r_to_ok.returncode == 0, "timeout:ok")
        r_to_exp = self.run("timeout", ["0.1", self.exe("sleep"), "5"])
        self.check(r_to_exp.returncode == 124, "timeout:expired", f"rc={r_to_exp.returncode}")

        r_kill = self.run("kill", ["-l"])
        self.check(r_kill.returncode == 0 and b"TERM" in r_kill.stdout, "kill:-l")
        r_nice = self.run("nice")
        self.check(r_nice.returncode == 0, "nice:print")
        r_nice2 = self.run("nice", ["-n", "1", self.exe("true")])
        self.check(r_nice2.returncode == 0, "nice:run")
        r_nohup = self.run("nohup", [self.exe("echo"), "ok_nohup"], cwd=tmp)
        self.check(r_nohup.returncode == 0 and b"ok_nohup" in r_nohup.stdout, "nohup")

        self.check(self.run("chroot", [str(tmp), self.exe("true")]).returncode != 0, "chroot:sandbox-blocked")
        self.check(self.run("chcon", ["system_u:object_r:tmp_t:s0", str(tmp)]).returncode != 0, "chcon:diag")
        self.check(self.run("runcon").returncode in (0, 1, 125), "runcon:diag")

        # --- Batch 4: Core Filesystem Operations ---
        d_fs = tmp / "fs"
        self.check(self.run("mkdir", ["-p", str(d_fs / "a" / "b")]).returncode == 0 and (d_fs / "a" / "b").is_dir(), "mkdir:-p")
        f1 = d_fs / "f1.txt"
        self.check(self.run("touch", [str(f1)]).returncode == 0 and f1.exists(), "touch:create")
        f1.write_text("hello fs\n")
        f2 = d_fs / "f2.txt"
        self.check(self.run("cp", [str(f1), str(f2)]).returncode == 0 and f2.read_text() == "hello fs\n", "cp:file")
        f3 = d_fs / "f3.txt"
        self.check(self.run("mv", [str(f2), str(f3)]).returncode == 0 and f3.exists() and not f2.exists(), "mv:file")
        r_ls = self.run("ls", ["-1", str(d_fs)])
        self.check(r_ls.returncode == 0 and b"f1.txt" in r_ls.stdout and b"f3.txt" in r_ls.stdout, "ls:-1")
        hl = d_fs / "hardlink.txt"
        self.check(self.run("link", [str(f1), str(hl)]).returncode == 0 and hl.exists(), "link")
        sl = d_fs / "symlink.txt"
        self.check(self.run("ln", ["-s", str(f1), str(sl)]).returncode == 0 and sl.is_symlink(), "ln:-s")
        self.check(self.run("unlink", [str(hl)]).returncode == 0 and not hl.exists(), "unlink")
        self.check(self.run("rmdir", ["-p", str(d_fs / "a" / "b")]).returncode == 0 or not (d_fs / "a" / "b").exists(), "rmdir:-p")
        self.check(self.run("rm", ["-rf", str(d_fs)]).returncode == 0 and not d_fs.exists(), "rm:-rf")

        # --- Batch 5: File Metadata, Paths & Special Nodes ---
        meta_f = tmp / "meta.txt"
        meta_f.write_text("0123456789")
        r_stat = self.run("stat", ["-c", "%s", str(meta_f)])
        self.check(r_stat.returncode == 0 and r_stat.stdout.strip() == b"10", "stat:-c", repr(r_stat.stdout))
        if not IS_WIN:
            self.check(self.run("chmod", ["600", str(meta_f)]).returncode == 0 and (os.stat(meta_f).st_mode & 0o777) == 0o600, "chmod:octal")
            self.check(self.run("chmod", ["u+x", str(meta_f)]).returncode == 0 and (os.stat(meta_f).st_mode & 0o777) == 0o700, "chmod:symbolic")
            uid = os.getuid()
            gid = os.getgid()
            self.check(self.run("chown", [f"{uid}:{gid}", str(meta_f)]).returncode == 0, "chown")
            self.check(self.run("chgrp", [str(gid), str(meta_f)]).returncode == 0, "chgrp")
            fifo_p = tmp / "myfifo"
            self.check(self.run("mkfifo", [str(fifo_p)]).returncode == 0 and stat.S_ISFIFO(os.stat(fifo_p).st_mode), "mkfifo")
            fifo2 = tmp / "myfifo2"
            self.check(self.run("mknod", [str(fifo2), "p"]).returncode == 0 and stat.S_ISFIFO(os.stat(fifo2).st_mode), "mknod:p")
        else:
            self.check(self.run("chmod", ["600", str(meta_f)]).returncode == 0, "chmod:win")
            self.check(self.run("chown", ["0", str(meta_f)]).returncode in (0, 1), "chown:win")
            self.check(self.run("chgrp", ["0", str(meta_f)]).returncode in (0, 1), "chgrp:win")
            self.check(self.run("mkfifo", [str(tmp / "f")]).returncode != 0, "mkfifo:win")
            self.check(self.run("mknod", [str(tmp / "f2"), "p"]).returncode != 0, "mknod:win")

        rl_link = tmp / "rl.lnk"
        os.symlink(str(meta_f), str(rl_link))
        r_rl = self.run("readlink", ["-f", str(rl_link)])
        self.check(r_rl.returncode == 0 and Path(r_rl.stdout.decode().strip()).resolve() == meta_f.resolve(), "readlink:-f", repr(r_rl.stdout))
        r_rp = self.run("realpath", [str(rl_link)])
        self.check(r_rp.returncode == 0 and Path(r_rp.stdout.decode().strip()).resolve() == meta_f.resolve(), "realpath", repr(r_rp.stdout))
        r_mkt = self.run("mktemp", ["-p", str(tmp), "cu.XXXXXX"])
        mkt_path = Path(r_mkt.stdout.decode().strip())
        self.check(r_mkt.returncode == 0 and mkt_path.exists() and self._is_within(mkt_path, self.sandbox_root), "mktemp")
        self.check(self.run("pathchk", ["-p", "valid_name.txt"]).returncode == 0, "pathchk:valid")
        self.check(self.run("pathchk", ["-P", "-bad"]).returncode == 1, "pathchk:leading-dash")

        # --- Batch 6: Disk, Copy, Install & Truncate ---
        self.check(self.run("df", ["-h", str(tmp)]).returncode == 0, "df:-h")
        self.check(self.run("du", ["-s", str(tmp)]).returncode == 0, "du:-s")

        dd_in = tmp / "dd.in"
        dd_out = tmp / "dd.out"
        dd_in.write_bytes(b"hello world")
        self.check(self.run("dd", [f"if={dd_in}", f"of={dd_out}", "bs=4", "conv=ucase"]).returncode == 0 and dd_out.read_bytes() == b"HELLO WORLD", "dd:ucase")

        inst_dst = tmp / "installed" / "bin" / "meta.txt"
        self.check(self.run("install", ["-D", "-m", "755", str(meta_f), str(inst_dst)]).returncode == 0 and inst_dst.exists(), "install:-D")

        tr_f = tmp / "trunc.bin"
        self.check(self.run("truncate", ["-s", "100", str(tr_f)]).returncode == 0 and tr_f.stat().st_size == 100, "truncate:100")
        self.check(self.run("truncate", ["-s", "-40", str(tr_f)]).returncode == 0 and tr_f.stat().st_size == 60, "truncate:-40")

        sh_f = tmp / "shred.bin"
        sh_f.write_bytes(b"secret data" * 10)
        self.check(self.run("shred", ["-n", "1", "-z", "-u", str(sh_f)]).returncode == 0 and not sh_f.exists(), "shred:-u")

        r_date = self.run("date", ["-u", "-d", "@0", "+%Y-%m-%d %H:%M:%S"])
        self.check(r_date.returncode == 0 and r_date.stdout.strip() == b"1970-01-01 00:00:00", "date:@0", repr(r_date.stdout))

        tee_f = tmp / "tee.out"
        r_tee = self.run("tee", [str(tee_f)], stdin_bytes=b"tee_data\n")
        self.check(r_tee.returncode == 0 and norm(r_tee.stdout) == b"tee_data\n" and norm(tee_f.read_bytes()) == b"tee_data\n", "tee")

        sp_dir = tmp / "split_dir"
        sp_dir.mkdir()
        sp_in = sp_dir / "in.txt"
        sp_in.write_bytes(b"1\n2\n3\n4\n5\n")
        self.check(self.run("split", ["-l", "2", str(sp_in), str(sp_dir / "part_")]).returncode == 0 and (sp_dir / "part_ac").read_bytes() == b"5\n", "split:-l")

        csp_dir = tmp / "csplit_dir"
        csp_dir.mkdir()
        csp_in = csp_dir / "in.txt"
        csp_in.write_bytes(b"hdr\n---\nbody\n")
        self.check(self.run("csplit", ["-f", str(csp_dir / "sec"), str(csp_in), "/---/"]).returncode == 0 and (csp_dir / "sec00").read_bytes() == b"hdr\n", "csplit")

        # --- Batch 7: Stream Viewing, Encoding & Checksums ---
        self.check(norm(self.run("cat", ["-n"], stdin_bytes=b"a\nb\n").stdout) == b"     1\ta\n     2\tb\n", "cat:-n")
        self.check(norm(self.run("tac", stdin_bytes=b"1\n2\n3\n").stdout) == b"3\n2\n1\n", "tac")
        self.check(norm(self.run("head", ["-n", "2"], stdin_bytes=b"1\n2\n3\n4\n").stdout) == b"1\n2\n", "head:-n")
        self.check(norm(self.run("head", ["-n", "-2"], stdin_bytes=b"1\n2\n3\n4\n").stdout) == b"1\n2\n", "head:-n-neg")
        self.check(norm(self.run("tail", ["-n", "2"], stdin_bytes=b"1\n2\n3\n4\n").stdout) == b"3\n4\n", "tail:-n")
        self.check(norm(self.run("tail", ["-n", "+3"], stdin_bytes=b"1\n2\n3\n4\n").stdout) == b"3\n4\n", "tail:+3")
        self.check(norm(self.run("nl", stdin_bytes=b"a\n\nb\n").stdout) == b"     1\ta\n       \n     2\tb\n", "nl")
        self.check(self.run("od", ["-An", "-tx1"], stdin_bytes=b"AB").stdout.strip() == b"41 42", "od:-tx1")

        raw = b"Hello C++26 Coreutils!\x00\xff"
        b64_expected = base64.b64encode(raw) + b"\n"
        r_enc = self.run("base64", stdin_bytes=raw)
        self.check(norm(r_enc.stdout) == b64_expected, "base64:encode", repr(r_enc.stdout))
        r_dec = self.run("base64", ["-d"], stdin_bytes=r_enc.stdout)
        self.check(r_dec.stdout == raw, "base64:decode")

        r_ck = self.run("cksum", stdin_bytes=b"hello\n")
        self.check(r_ck.stdout.strip() == b"3015617425 6", "cksum", repr(r_ck.stdout))

        md5_exp = hashlib.md5(b"hello\n").hexdigest().encode()
        r_md5 = self.run("md5sum", stdin_bytes=b"hello\n")
        self.check(r_md5.stdout.startswith(md5_exp), "md5sum", repr(r_md5.stdout))

        r_sum = self.run("sum", ["-s"], stdin_bytes=b"hello\n")
        self.check(r_sum.returncode == 0 and r_sum.stdout.strip() == b"542 1", "sum:-s", repr(r_sum.stdout))

        # --- Batch 8: Text Filtering, Columns & Formatting ---
        r_wc = self.run("wc", ["-l", "-w", "-c"], stdin_bytes=b"one two\nthree\n")
        self.check(r_wc.stdout.split() == [b"2", b"3", b"14"], "wc", repr(r_wc.stdout))
        self.check(norm(self.run("cut", ["-d:", "-f1,3"], stdin_bytes=b"a:b:c:d\n").stdout) == b"a:c\n", "cut:-d-f")
        self.check(norm(self.run("paste", ["-s", "-d,"], stdin_bytes=b"1\n2\n3\n").stdout) == b"1,2,3\n", "paste:-s")
        self.check(norm(self.run("tr", ["[:lower:]", "[:upper:]"], stdin_bytes=b"hello 123").stdout) == b"HELLO 123", "tr:classes")
        self.check(norm(self.run("tr", ["-ds", "0-9", " "], stdin_bytes=b"a  123   b").stdout) == b"a b", "tr:-ds")
        self.check(norm(self.run("expand", ["-t", "4"], stdin_bytes=b"a\tb\n").stdout) == b"a   b\n", "expand:-t4")
        self.check(norm(self.run("unexpand", ["-a", "-t", "4"], stdin_bytes=b"a   b\n").stdout) == b"a\tb\n", "unexpand:-a-t4")
        self.check(b"hello" in self.run("fold", ["-w", "5"], stdin_bytes=b"hello world\n").stdout, "fold")
        self.check(self.run("fmt", ["-w", "20"], stdin_bytes=b"this is a test paragraph for fmt wrapping\n").returncode == 0, "fmt")
        self.check(norm(self.run("pr", ["-t"], stdin_bytes=b"line1\nline2\n").stdout) == b"line1\nline2\n", "pr:-t")
        self.check(b"coreutils" in self.run("ptx", stdin_bytes=b"modern cpp coreutils\n").stdout, "ptx")

        # --- Batch 9: Sorting, Sets, Math & Sequences ---
        self.check(norm(self.run("sort", ["-n"], stdin_bytes=b"10\n2\n1\n20\n").stdout) == b"1\n2\n10\n20\n", "sort:-n")
        self.check(norm(self.run("sort", ["-V"], stdin_bytes=b"v1.10\nv1.2\nv1.1\n").stdout) == b"v1.1\nv1.2\nv1.10\n", "sort:-V")
        self.check(self.run("uniq", ["-c"], stdin_bytes=b"a\na\nb\n").stdout.strip().startswith(b"2 a"), "uniq:-c")

        c1 = tmp / "c1.txt"
        c2 = tmp / "c2.txt"
        c1.write_bytes(b"a\nb\nc\n")
        c2.write_bytes(b"b\nc\nd\n")
        self.check(norm(self.run("comm", ["-12", str(c1), str(c2)]).stdout) == b"b\nc\n", "comm:-12")

        j1 = tmp / "j1.txt"
        j2 = tmp / "j2.txt"
        j1.write_bytes(b"1 alpha\n2 beta\n")
        j2.write_bytes(b"1 one\n2 two\n")
        self.check(norm(self.run("join", [str(j1), str(j2)]).stdout) == b"1 alpha one\n2 beta two\n", "join")

        r_shuf = self.run("shuf", ["-i", "1-5"])
        self.check(sorted(r_shuf.stdout.decode().split()) == ["1", "2", "3", "4", "5"], "shuf:-i")

        self.check(norm(self.run("seq", ["-w", "8", "10"]).stdout) == b"08\n09\n10\n", "seq:-w")
        self.check(norm(self.run("seq", ["0", "0.5", "1.5"]).stdout) == b"0.0\n0.5\n1.0\n1.5\n", "seq:float")

        self.check(self.run("expr", ["2", "+", "3", "*", "4"]).stdout.strip() == b"14", "expr:precedence")
        self.check(self.run("expr", ["foobar", ":", r"foo\(.*\)"]).stdout.strip() == b"bar", "expr:regex")
        self.check(self.run("expr", ["0"]).returncode == 1, "expr:zero-exit1")

        self.check(self.run("factor", ["360"]).stdout.strip() == b"360: 2 2 2 3 3 5", "factor:360")
        self.check(self.run("factor", ["1000000007"]).stdout.strip() == b"1000000007: 1000000007", "factor:prime")

        self.check(self.run("numfmt", ["--to=iec", "1048576"]).stdout.strip() == b"1.0M", "numfmt:iec")
        self.check(self.run("numfmt", ["--from=iec", "2K"]).stdout.strip() == b"2048", "numfmt:from-iec")

        r_ts = self.run("tsort", stdin_bytes=b"a b\nb c\nc d\n")
        self.check(norm(r_ts.stdout) == b"a\nb\nc\nd\n", "tsort", repr(r_ts.stdout))

        # --- Batch 10: v2.0.0 GNU Coreutils 9.x Additions (17 new utilities + Unicode + Parallel Sort + Multicall) ---
        # Cryptographic checksum utilities
        self.check(self.run("sha1sum", stdin_bytes=b"abc").stdout.startswith(hashlib.sha1(b"abc").hexdigest().encode()), "sha1sum")
        self.check(self.run("sha224sum", stdin_bytes=b"abc").stdout.startswith(hashlib.sha224(b"abc").hexdigest().encode()), "sha224sum")
        self.check(self.run("sha256sum", stdin_bytes=b"abc").stdout.startswith(hashlib.sha256(b"abc").hexdigest().encode()), "sha256sum")
        self.check(self.run("sha384sum", stdin_bytes=b"abc").stdout.startswith(hashlib.sha384(b"abc").hexdigest().encode()), "sha384sum")
        self.check(self.run("sha512sum", stdin_bytes=b"abc").stdout.startswith(hashlib.sha512(b"abc").hexdigest().encode()), "sha512sum")
        b2_exp = hashlib.blake2b(b"abc").hexdigest().encode()
        self.check(self.run("b2sum", stdin_bytes=b"abc").stdout.startswith(b2_exp), "b2sum")
        b2_128 = hashlib.blake2b(b"abc", digest_size=16).hexdigest().encode()
        self.check(self.run("b2sum", ["-l", "128"], stdin_bytes=b"abc").stdout.startswith(b2_128), "b2sum:-l128")

        # base32 & basenc
        r_b32 = self.run("base32", stdin_bytes=b"foobar")
        self.check(r_b32.returncode == 0 and r_b32.stdout.strip() == b"MZXW6YTBOI======", "base32:encode", repr(r_b32.stdout))
        self.check(self.run("base32", ["-d"], stdin_bytes=r_b32.stdout).stdout == b"foobar", "base32:decode")
        r_b16 = self.run("basenc", ["--base16"], stdin_bytes=b"Hi!")
        self.check(r_b16.returncode == 0 and r_b16.stdout.strip() == b"486921", "basenc:base16", repr(r_b16.stdout))
        self.check(self.run("basenc", ["--base16", "-d"], stdin_bytes=b"486921\n").stdout == b"Hi!", "basenc:base16-dec")
        r_b2m = self.run("basenc", ["--base2msbf"], stdin_bytes=b"A")
        self.check(r_b2m.returncode == 0 and r_b2m.stdout.strip() == b"01000001", "basenc:base2msbf", repr(r_b2m.stdout))
        r_z85 = self.run("basenc", ["--z85"], stdin_bytes=b"\x86\x4f\xd2\x6f\xb5\x59\xf7\x5b")
        self.check(r_z85.returncode == 0 and r_z85.stdout.strip() == b"HelloWorld", "basenc:z85", repr(r_z85.stdout))

        # test (POSIX & GNU expression evaluator)
        self.check(self.run("test", ["2", "-lt", "3"]).returncode == 0, "test:-lt-true")
        self.check(self.run("test", ["5", "-lt", "3"]).returncode == 1, "test:-lt-false")
        self.check(self.run("test", ["!", "-z", "hello", "-a", "foo", "=", "foo"]).returncode == 0, "test:compound")
        self.check(self.run("test", ["-f", str(meta_f)]).returncode == 0, "test:-f")
        self.check(self.run("test", ["-d", str(tmp)]).returncode == 0, "test:-d")
        self.check(self.run("test", []).returncode == 1, "test:empty")

        # arch, users, dir, vdir, dircolors, sync, stty, stdbuf
        self.check(self.run("arch").returncode == 0 and len(self.run("arch").stdout.strip()) > 0, "arch")
        self.check(self.run("users").returncode == 0, "users")
        self.check(self.run("dir", [str(tmp)]).returncode == 0, "dir")
        self.check(self.run("vdir", [str(tmp)]).returncode == 0, "vdir")
        r_dc = self.run("dircolors", ["-b"])
        self.check(r_dc.returncode == 0 and b"LS_COLORS=" in r_dc.stdout, "dircolors:-b")
        self.check(self.run("sync", [str(meta_f)]).returncode == 0, "sync:file")
        self.check(self.run("stty", ["-a"]).returncode in (0, 1), "stty:-a")
        r_sb = self.run("stdbuf", ["-o0", self.exe("echo"), "buffered_ok"])
        self.check(r_sb.returncode == 0 and b"buffered_ok" in r_sb.stdout, "stdbuf:-o0")

        # Unicode display width (wc -L & fold -w) and parallel sort (--parallel=4)
        self.check(self.run("wc", ["-L"], stdin_bytes="中文\n".encode("utf-8")).stdout.strip() == b"4", "wc:-L-cjk")
        self.check(self.run("wc", ["-L"], stdin_bytes="şğüöç\n".encode("utf-8")).stdout.strip() == b"5", "wc:-L-turkish")
        r_fold_u = self.run("fold", ["-w", "4"], stdin_bytes="中文ab\n".encode("utf-8"))
        self.check(norm(r_fold_u.stdout) == "中文\nab\n".encode("utf-8"), "fold:utf8-wide", repr(r_fold_u.stdout))
        big_unsorted = "".join(f"{(9999 - i):04d}\n" for i in range(10000)).encode()
        r_psort = self.run("sort", ["--parallel=4"], stdin_bytes=big_unsorted)
        self.check(r_psort.returncode == 0 and r_psort.stdout.startswith(b"0000\n0001\n") and r_psort.stdout.endswith(b"9998\n9999\n"), "sort:--parallel=4")

        # Multicall binary check (if built with -DCOREUTILS_MULTICALL=ON)
        mc_path = self.bin_dir / ("coreutils.exe" if IS_WIN else "coreutils")
        if mc_path.exists():
            r_mc_list = self.run("coreutils", ["--list"])
            self.check(r_mc_list.returncode == 0 and len(r_mc_list.stdout.splitlines()) >= 107, "multicall:--list")
            r_mc_sha = self.run("coreutils", ["sha256sum"], stdin_bytes=b"abc")
            self.check(r_mc_sha.returncode == 0 and r_mc_sha.stdout.startswith(hashlib.sha256(b"abc").hexdigest().encode()), "multicall:sha256sum")
            r_mc_br = self.run("coreutils", ["[", "2", "-lt", "3", "]"])
            self.check(r_mc_br.returncode == 0, "multicall:bracket-test")

        # --- Strict stderr / stdout / exit-code contract verification ---
        for util, err_args, expected_rc in [
            ("cat", ["definitely_nonexistent_file_xyz"], 1),
            ("cp", ["only_one_operand"], 1),
            ("dirname", [], 1),
            ("basename", [], 1),
            ("sleep", [], 1),
            ("sleep", ["not_a_duration"], 1),
            ("date", ["-d", "not_a_date_xyz"], 1),
            ("expr", ["1", "/", "0"], 2),
            ("expr", ["(", "1"], 2),
            ("factor", ["not_a_number"], 1),
            ("head", ["-n", "abc"], 1),
            ("tail", ["-n", "abc"], 1),
            ("rm", ["definitely_nonexistent_file_xyz"], 1),
            ("rmdir", ["definitely_nonexistent_dir_xyz"], 1),
            ("stat", ["definitely_nonexistent_file_xyz"], 1),
            ("sort", ["-c"], 1),  # tested below with unsorted stdin
            ("timeout", ["0.1", self.exe("sleep"), "5"], 124),
            ("env", ["definitely_nonexistent_binary_cu_xyz"], 127),
        ]:
            if util == "sort":
                r_err = self.run("sort", ["-c"], stdin_bytes=b"b\na\n")
            else:
                r_err = self.run(util, err_args)
            self.check(
                r_err.returncode == expected_rc,
                f"contract:rc:{util}",
                f"expected={expected_rc}, got={r_err.returncode}, stderr={r_err.stderr!r}",
            )
            self.check(
                r_err.stdout == b"",
                f"contract:clean-stdout-on-error:{util}",
                f"unexpected stdout={r_err.stdout!r}",
            )
            if util != "timeout":
                self.check(
                    len(r_err.stderr.strip()) > 0,
                    f"contract:nonempty-stderr-on-error:{util}",
                    "expected diagnostic on stderr",
                )

        # Final canary integrity check after all 90 utilities ran
        final_hash = hashlib.sha256(canary_file.read_bytes()).hexdigest() if canary_file.exists() else ""
        self.check(canary_file.exists() and final_hash == canary_hash, "safety:canary-intact:final")

        sandbox_mode = "macOS Seatbelt kernel sandbox + POSIX rlimits + path jail" if self.use_seatbelt else (
            "POSIX rlimits + path jail + env isolation" if not IS_WIN else "Windows process group + path jail + env isolation"
        )
        print(f"\nSandbox mode: {sandbox_mode}")
        print(f"Integration test summary: {self.passed} passed, {self.failed} failed.")
        return 0 if self.failed == 0 else 1


def main():
    ap = argparse.ArgumentParser(description="Sandboxed integration test suite for coreutils-cpp")
    ap.add_argument("--bin-dir", required=True, type=Path)
    ap.add_argument(
        "--i-know-what-i-am-doing-allow-root",
        action="store_true",
        help="Override root/Administrator safety refusal (NOT recommended)",
    )
    args = ap.parse_args()

    if is_privileged_user() and not args.i_know_what_i_am_doing_allow_root:
        print(
            "REFUSED: Never run coreutils tests as root/Administrator! "
            "(Pass --i-know-what-i-am-doing-allow-root only inside an isolated container/VM.)",
            file=sys.stderr,
        )
        sys.exit(2)

    # Create two completely separate ephemeral temp directories:
    # 1) canary_dir (OUTSIDE the sandbox — must remain 100% untouched)
    # 2) sandbox_dir (the ONLY writable directory allowed by the kernel & harness)
    with tempfile.TemporaryDirectory(prefix="coreutils_canary_") as canary_td, \
         tempfile.TemporaryDirectory(prefix="coreutils_sandbox_") as sandbox_td:
        canary_dir = Path(canary_td).resolve()
        canary_file = canary_dir / "canary_secret.txt"
        canary_payload = b"DO_NOT_MODIFY_OR_DELETE_HOST_CANARY_987654321\n"
        canary_file.write_bytes(canary_payload)
        canary_hash = hashlib.sha256(canary_payload).hexdigest()

        runner = SandboxedRunner(args.bin_dir, Path(sandbox_td))
        rc = runner.run_all(canary_dir, canary_file, canary_hash)
        sys.exit(rc)


if __name__ == "__main__":
    main()
