#!/usr/bin/env python3
"""Lightweight, isolated test suite for all 63 standalone pure-C++26 coreutils examples.

Every filesystem test executes strictly inside an ephemeral tempfile.TemporaryDirectory().
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import os
import platform
import subprocess
import sys
import tempfile
from pathlib import Path

IS_WIN = platform.system() == "Windows"

ALL_66 = [
    "b2sum", "base32", "base64", "basename", "cat", "chmod", "cksum", "comm", "cp", "csplit", "cut", "date",
    "df", "dirname", "du", "echo", "expand", "expr", "factor", "false", "fmt", "fold",
    "head", "join", "link", "ln", "ls", "md5sum", "mkdir", "mktemp", "mv", "nl",
    "nproc", "numfmt", "od", "paste", "pathchk", "pr", "printf", "pwd", "readlink", "realpath", "rm",
    "rmdir", "seq", "sha256sum", "shuf", "sleep", "sort", "split", "stat", "sum", "tac",
    "tail", "tee", "test", "touch", "tr", "true", "truncate", "tsort", "unexpand", "uniq",
    "unlink", "wc", "yes",
]


def norm(b: bytes) -> bytes:
    return b.replace(b"\r\n", b"\n") if IS_WIN else b


class Runner:
    def __init__(self, bin_dir: Path, work_dir: Path):
        self.bin_dir = bin_dir.resolve()
        self.work_dir = work_dir.resolve()
        self.passed = 0
        self.failed = 0

    def exe(self, name: str) -> Path:
        return self.bin_dir / (f"{name}.exe" if IS_WIN else name)

    def run(self, name: str, args: list[str] | None = None, stdin: bytes | None = None, cwd: Path | None = None):
        return subprocess.run(
            [str(self.exe(name)), *(args or [])],
            input=stdin,
            capture_output=True,
            cwd=str(cwd or self.work_dir),
            timeout=10,
        )

    def check(self, cond: bool, label: str, detail: str = ""):
        if cond:
            self.passed += 1
        else:
            self.failed += 1
            print(f"FAIL [{label}] {detail}", file=sys.stderr)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin-dir", required=True, type=Path)
    args = ap.parse_args()

    with tempfile.TemporaryDirectory(prefix="coreutils_cpp26_test_") as td:
        tmp = Path(td)
        r = Runner(args.bin_dir, tmp)

        # 1. All 66 binaries exist and handle --help and --version
        for u in ALL_66:
            p = r.exe(u)
            r.check(p.is_file(), f"exists:{u}")
            if p.is_file():
                res = r.run(u, ["--help"])
                expected_rc = 1 if u == "false" else 0
                r.check(res.returncode == expected_rc and len(res.stdout) > 5, f"help:{u}", f"rc={res.returncode}")
                vres = r.run(u, ["--version"])
                r.check(vres.returncode == expected_rc and b"coreutils-cpp" in vres.stdout, f"ver:{u}", f"rc={vres.returncode}")

        # 2. Shell & Control
        r.check(r.run("true").returncode == 0, "true")
        r.check(r.run("false").returncode == 1, "false")
        r.check(norm(r.run("echo", ["-n", "hello", "c++26"]).stdout) == b"hello c++26", "echo:-n")
        r.check(norm(r.run("echo", ["-e", r"a\tb\nc"]).stdout) == b"a\tb\nc\n", "echo:-e")
        r.check(norm(r.run("printf", ["%s=%03d\n", "x", "7", "y", "42"]).stdout) == b"x=007\ny=042\n", "printf")
        r.check(r.run("sleep", ["0.02s"]).returncode == 0, "sleep")
        r.check(int(r.run("nproc").stdout.strip()) >= 1, "nproc")

        # yes (read 3 lines and terminate cleanly)
        py = subprocess.Popen([str(r.exe("yes")), "cpp26"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        try:
            lines = [py.stdout.readline().strip() for _ in range(3)]
            py.stdout.close()
        finally:
            py.terminate()
            py.wait(timeout=5)
        r.check(lines == [b"cpp26", b"cpp26", b"cpp26"], "yes", repr(lines))

        # 3. Path & std::filesystem
        r.check(Path(r.run("pwd", cwd=tmp).stdout.decode().strip()).resolve() == tmp.resolve(), "pwd")
        r.check(r.run("basename", ["/usr/bin/sort"]).stdout.strip() == b"sort", "basename")
        r.check(r.run("basename", ["foo.cpp", ".cpp"]).stdout.strip() == b"foo", "basename:suffix")
        r.check(r.run("dirname", ["/usr/bin/"]).stdout.strip() == b"/usr", "dirname")
        r.check(r.run("dirname", ["/"]).stdout.strip() == b"/", "dirname:root")

        d = tmp / "fs_area"
        r.check(r.run("mkdir", ["-p", str(d / "a" / "b")]).returncode == 0 and (d / "a" / "b").is_dir(), "mkdir:-p")
        f1 = d / "f1.txt"
        r.check(r.run("touch", [str(f1)]).returncode == 0 and f1.exists(), "touch")
        f1.write_bytes(b"hello filesystem\n")
        f2 = d / "f2.txt"
        r.check(r.run("cp", [str(f1), str(f2)]).returncode == 0 and f2.read_bytes() == b"hello filesystem\n", "cp")
        f3 = d / "f3.txt"
        r.check(r.run("mv", [str(f2), str(f3)]).returncode == 0 and f3.exists() and not f2.exists(), "mv")
        hl = d / "hl.txt"
        r.check(r.run("link", [str(f1), str(hl)]).returncode == 0 and hl.exists(), "link")
        r.check(r.run("unlink", [str(hl)]).returncode == 0 and not hl.exists(), "unlink")
        if not IS_WIN:
            sl = d / "sl.txt"
            r.check(r.run("ln", ["-s", str(f1), str(sl)]).returncode == 0 and sl.is_symlink(), "ln:-s")
            r.check(Path(r.run("readlink", ["-f", str(sl)]).stdout.decode().strip()).resolve() == f1.resolve(), "readlink:-f")
            r.check(Path(r.run("realpath", [str(sl)]).stdout.decode().strip()).resolve() == f1.resolve(), "realpath")
            r.check(r.run("chmod", ["600", str(f1)]).returncode == 0 and (os.stat(f1).st_mode & 0o777) == 0o600, "chmod")
        else:
            r.check(r.run("ln", [str(f1), str(d / "hl2.txt")]).returncode == 0, "ln:hard")
            r.check(r.run("realpath", [str(f1)]).returncode == 0, "realpath:win")
            r.check(r.run("chmod", ["600", str(f1)]).returncode == 0, "chmod:win")

        r.check(b"f1.txt" in r.run("ls", ["-1", str(d)]).stdout, "ls")
        r.check(r.run("du", ["-s", str(d)]).returncode == 0, "du")
        r.check(r.run("df", ["-h", str(d)]).returncode == 0, "df")
        r.check(r.run("stat", ["-c", "%s", str(f1)]).stdout.strip() == b"17", "stat")
        tr_f = d / "trunc.bin"
        r.check(r.run("truncate", ["-s", "64", str(tr_f)]).returncode == 0 and tr_f.stat().st_size == 64, "truncate")
        mkt = Path(r.run("mktemp", ["-p", str(d), "cu.XXXXXX"]).stdout.decode().strip())
        r.check(mkt.exists(), "mktemp")
        r.check(r.run("pathchk", ["-p", "good_name.txt"]).returncode == 0, "pathchk:ok")
        r.check(r.run("pathchk", ["-P", "-bad"]).returncode == 1, "pathchk:bad")
        r.check(r.run("test", ["-f", str(f1), "-a", "2", "-lt", "5"]).returncode == 0, "test:true")
        r.check(r.run("test", ["5", "-lt", "2"]).returncode == 1, "test:false")
        r.check(r.run("rmdir", ["-p", str(d / "a" / "b")]).returncode == 0, "rmdir:-p")
        r.check(r.run("rm", ["-rf", str(d)]).returncode == 0 and not d.exists(), "rm:-rf")

        # 4. Text & Stream Utilities
        r.check(norm(r.run("cat", ["-n"], stdin=b"a\nb\n").stdout) == b"     1\ta\n     2\tb\n", "cat:-n")
        r.check(norm(r.run("tac", stdin=b"1\n2\n3\n").stdout) == b"3\n2\n1\n", "tac")
        r.check(norm(r.run("head", ["-n", "2"], stdin=b"1\n2\n3\n4\n").stdout) == b"1\n2\n", "head:-n")
        r.check(norm(r.run("head", ["-n", "-2"], stdin=b"1\n2\n3\n4\n").stdout) == b"1\n2\n", "head:-neg")
        r.check(norm(r.run("tail", ["-n", "2"], stdin=b"1\n2\n3\n4\n").stdout) == b"3\n4\n", "tail:-n")
        r.check(norm(r.run("tail", ["-n", "+3"], stdin=b"1\n2\n3\n4\n").stdout) == b"3\n4\n", "tail:+3")
        r.check(r.run("wc", ["-l", "-w", "-c"], stdin=b"one two\nthree\n").stdout.split() == [b"2", b"3", b"14"], "wc")
        r.check(b"1\ta" in r.run("nl", stdin=b"a\n\nb\n").stdout, "nl")
        r.check(norm(r.run("cut", ["-d:", "-f1,3"], stdin=b"a:b:c:d\n").stdout) == b"a:c\n", "cut")
        r.check(norm(r.run("paste", ["-s", "-d,"], stdin=b"1\n2\n3\n").stdout) == b"1,2,3\n", "paste")
        r.check(norm(r.run("tr", ["[:lower:]", "[:upper:]"], stdin=b"hello 123").stdout) == b"HELLO 123", "tr")
        r.check(norm(r.run("expand", ["-t", "4"], stdin=b"a\tb\n").stdout) == b"a   b\n", "expand")
        r.check(norm(r.run("unexpand", ["-a", "-t", "4"], stdin=b"a   b\n").stdout) == b"a\tb\n", "unexpand")
        r.check(norm(r.run("fold", ["-w", "4"], stdin=b"abcdefgh\n").stdout) == b"abcd\nefgh\n", "fold")
        r.check(r.run("fmt", ["-w", "20"], stdin=b"modern standard cpp26 paragraph wrapping\n").returncode == 0, "fmt")
        r.check(norm(r.run("sort", ["-n"], stdin=b"10\n2\n1\n20\n").stdout) == b"1\n2\n10\n20\n", "sort:-n")
        r.check(norm(r.run("sort", ["-V"], stdin=b"v1.10\nv1.2\nv1.1\n").stdout) == b"v1.1\nv1.2\nv1.10\n", "sort:-V")
        r.check(r.run("uniq", ["-c"], stdin=b"a\na\nb\n").stdout.strip().startswith(b"2 a"), "uniq:-c")

        c1, c2 = tmp / "c1.txt", tmp / "c2.txt"
        c1.write_bytes(b"a\nb\nc\n")
        c2.write_bytes(b"b\nc\nd\n")
        r.check(norm(r.run("comm", ["-12", str(c1), str(c2)]).stdout) == b"b\nc\n", "comm")

        j1, j2 = tmp / "j1.txt", tmp / "j2.txt"
        j1.write_bytes(b"1 alpha\n2 beta\n")
        j2.write_bytes(b"1 one\n2 two\n")
        r.check(norm(r.run("join", [str(j1), str(j2)]).stdout) == b"1 alpha one\n2 beta two\n", "join")

        tee_f = tmp / "tee.txt"
        rt = r.run("tee", [str(tee_f)], stdin=b"tee_ok\n")
        r.check(norm(rt.stdout) == b"tee_ok\n" and norm(tee_f.read_bytes()) == b"tee_ok\n", "tee")

        sp_in = tmp / "split.txt"
        sp_in.write_bytes(b"1\n2\n3\n4\n5\n")
        r.check(r.run("split", ["-l", "2", str(sp_in), str(tmp / "sp_")]).returncode == 0 and (tmp / "sp_ac").read_bytes() == b"5\n", "split")
        r.check(sorted(r.run("shuf", ["-i", "1-5"]).stdout.decode().split()) == ["1", "2", "3", "4", "5"], "shuf")

        # 5. Math, Graph, Date, Encoding & Checksums
        r.check(norm(r.run("seq", ["-w", "8", "10"]).stdout) == b"08\n09\n10\n", "seq")
        r.check(r.run("factor", ["360"]).stdout.strip() == b"360: 2 2 2 3 3 5", "factor")
        r.check(r.run("factor", ["-h", "360"]).stdout.strip() == b"360: 2^3 3^2 5", "factor:-h")
        r.check(r.run("expr", ["2", "+", "3", "*", "4"]).stdout.strip() == b"14", "expr:math")
        r.check(r.run("expr", ["foobar", ":", r"foo\(.*\)"]).stdout.strip() == b"bar", "expr:regex")
        r.check(r.run("numfmt", ["--to=iec", "1048576"]).stdout.strip() == b"1.0M", "numfmt:to")
        r.check(r.run("numfmt", ["--from=iec", "2K"]).stdout.strip() == b"2048", "numfmt:from")
        r.check(norm(r.run("tsort", stdin=b"a b\nb c\nc d\n").stdout) == b"a\nb\nc\nd\n", "tsort")
        r.check(r.run("od", ["-An", "-tx1"], stdin=b"AB").stdout.strip() == b"41 42", "od")
        r.check(r.run("date", ["-u", "-d", "@0", "+%Y-%m-%d %H:%M:%S"]).stdout.strip() == b"1970-01-01 00:00:00", "date:@0")
        r.check(r.run("date", ["-u", "-d", "2026-06-15T10:20:30Z", "+%F %T"]).stdout.strip() == b"2026-06-15 10:20:30", "date:iso")

        b64_in = tmp / "b64.bin"
        b64_in.write_bytes(b"Hello C++26!")
        r_b64 = r.run("base64", [str(b64_in)])
        r.check(norm(r_b64.stdout) == base64.b64encode(b"Hello C++26!") + b"\n", "base64:enc")
        r.check(r.run("base64", ["-d"], stdin=r_b64.stdout).stdout == b"Hello C++26!", "base64:dec")

        r_b32 = r.run("base32", stdin=b"foobar")
        r.check(r_b32.stdout.strip() == b"MZXW6YTBOI======", "base32:enc")
        r.check(r.run("base32", ["-d"], stdin=r_b32.stdout).stdout == b"foobar", "base32:dec")

        h_file = tmp / "hash.txt"
        h_file.write_bytes(b"hello\n")
        r.check(r.run("cksum", [str(h_file)]).stdout.startswith(b"3015617425 6"), "cksum")
        r.check(r.run("sum", ["-s", str(h_file)]).stdout.startswith(b"542 1"), "sum:-s")
        r.check(r.run("md5sum", [str(h_file)]).stdout.startswith(hashlib.md5(b"hello\n").hexdigest().encode()), "md5sum")
        r.check(r.run("sha256sum", [str(h_file)]).stdout.startswith(hashlib.sha256(b"hello\n").hexdigest().encode()), "sha256sum")
        r.check(r.run("b2sum", [str(h_file)]).stdout.startswith(hashlib.blake2b(b"hello\n").hexdigest().encode()), "b2sum")
        r.check(
            r.run("b2sum", ["-l", "256", str(h_file)]).stdout.startswith(
                hashlib.blake2b(b"hello\n", digest_size=32).hexdigest().encode()
            ),
            "b2sum:-l256",
        )

        # csplit & pr
        cs_in = tmp / "csplit_in.txt"
        cs_in.write_bytes(b"intro\n=== A ===\nbody1\n=== B ===\nbody2\n")
        r.check(
            r.run("csplit", ["-s", "-f", str(tmp / "sec_"), str(cs_in), "/^===/", "{*}"]).returncode == 0
            and (tmp / "sec_00").read_bytes() == b"intro\n"
            and (tmp / "sec_01").read_bytes() == b"=== A ===\nbody1\n"
            and (tmp / "sec_02").read_bytes() == b"=== B ===\nbody2\n",
            "csplit:regex",
        )
        pr_out = norm(r.run("pr", ["-t", "-2", "-w", "20", "-s", "|"], stdin=b"a\nb\nc\nd\n").stdout)
        r.check(b"|" in pr_out and b"a" in pr_out and b"d" in pr_out, "pr:2col")
        pr_hdr = norm(r.run("pr", ["-h", "TITLE", "-l", "12"], stdin=b"hello\n").stdout)
        r.check(b"TITLE" in pr_hdr and b"Page 1" in pr_hdr, "pr:header")

        # 6. Edge Cases: Empty inputs (0 bytes)
        empty_f = tmp / "empty.bin"
        empty_f.write_bytes(b"")
        r.check(r.run("cat", [str(empty_f)]).stdout == b"", "empty:cat")
        r.check(r.run("tac", [str(empty_f)]).stdout == b"", "empty:tac")
        r.check(r.run("head", [str(empty_f)]).stdout == b"", "empty:head")
        r.check(r.run("tail", [str(empty_f)]).stdout == b"", "empty:tail")
        r.check(r.run("wc", ["-l", "-w", "-c"], stdin=b"").stdout.split() == [b"0", b"0", b"0"], "empty:wc")
        r.check(r.run("sort", stdin=b"").stdout == b"", "empty:sort")
        r.check(r.run("uniq", stdin=b"").stdout == b"", "empty:uniq")
        r.check(r.run("base64", [str(empty_f)]).stdout == b"", "empty:base64")
        r.check(r.run("base32", [str(empty_f)]).stdout == b"", "empty:base32")
        r.check(r.run("cksum", [str(empty_f)]).stdout.startswith(b"4294967295 0"), "empty:cksum")
        r.check(r.run("md5sum", [str(empty_f)]).stdout.startswith(b"d41d8cd98f00b204e9800998ecf8427e"), "empty:md5sum")
        r.check(
            r.run("sha256sum", [str(empty_f)]).stdout.startswith(
                b"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
            ),
            "empty:sha256sum",
        )

        # 7. Edge Cases: Files without trailing newline
        r.check(r.run("wc", ["-l", "-w", "-c"], stdin=b"alpha beta").stdout.split() == [b"0", b"2", b"10"], "nonl:wc")
        r.check(norm(r.run("head", ["-n", "1"], stdin=b"only").stdout) == b"only", "nonl:head")
        r.check(norm(r.run("tail", ["-n", "1"], stdin=b"a\nb").stdout) == b"b", "nonl:tail")
        r.check(norm(r.run("sort", stdin=b"b\na").stdout) == b"a\nb\n", "nonl:sort")
        r.check(norm(r.run("uniq", stdin=b"x\nx").stdout) == b"x\n", "nonl:uniq")

        # 8. Edge Cases: Binary data integrity & checksum verification (-c)
        all_256 = bytes(range(256))
        bin_f = tmp / "all256.bin"
        bin_f.write_bytes(all_256)
        bin_cp = tmp / "all256_copy.bin"
        r.check(r.run("cp", [str(bin_f), str(bin_cp)]).returncode == 0 and bin_cp.read_bytes() == all_256, "bin:cp")
        r.check(
            r.run("md5sum", [str(bin_f)]).stdout.startswith(hashlib.md5(all_256).hexdigest().encode()),
            "bin:md5sum",
        )
        sha_line = r.run("sha256sum", [str(bin_f)]).stdout
        r.check(sha_line.startswith(hashlib.sha256(all_256).hexdigest().encode()), "bin:sha256sum")
        sha_manifest = tmp / "manifest.sha256"
        sha_manifest.write_bytes(sha_line)
        r.check(r.run("sha256sum", ["-c", str(sha_manifest)]).returncode == 0, "bin:sha256sum:-c")
        r.check(r.run("od", ["-An", "-tx1"], stdin=b"\x00\x7f\xff").stdout.strip() == b"00 7f ff", "bin:od")

        no_lf_bin = bytes(b for b in range(256) if b != 10)
        no_lf_f = tmp / "nolf.bin"
        no_lf_f.write_bytes(no_lf_bin)
        b64_bin_enc = r.run("base64", ["-w", "0", str(no_lf_f)]).stdout
        r.check(b64_bin_enc == base64.b64encode(no_lf_bin), "bin:base64:enc")
        r.check(r.run("base64", ["-d"], stdin=b64_bin_enc).stdout == no_lf_bin, "bin:base64:dec")
        b32_bin_enc = r.run("base32", ["-w", "0", str(no_lf_f)]).stdout
        r.check(b32_bin_enc == base64.b32encode(no_lf_bin), "bin:base32:enc")
        r.check(r.run("base32", ["-d"], stdin=b32_bin_enc).stdout == no_lf_bin, "bin:base32:dec")
        r.check(r.run("cat", [str(no_lf_f)]).stdout == no_lf_bin, "bin:cat")

        # 9. Edge Cases: printf std::vformat specifiers
        r.check(norm(r.run("printf", ["%5s|%-5s|%.2s\n", "hi", "hi", "hello"]).stdout) == b"   hi|hi   |he\n", "printf:str")
        r.check(norm(r.run("printf", ["%#x %X %o %u\n", "255", "255", "8", "42"]).stdout) == b"0xff FF 10 42\n", "printf:int")
        r.check(norm(r.run("printf", ["%.2f %+d\n", "3.14159", "7"]).stdout) == b"3.14 +7\n", "printf:float")
        r.check(norm(r.run("printf", ["%b", r"a\nb\cIGNORED"]).stdout) == b"a\nb", "printf:%b")

        # 10. Edge Cases: '--' option terminator & error diagnostics
        dash_f = tmp / "-dashfile.txt"
        dash_f.write_bytes(b"dash-ok\n")
        r.check(norm(r.run("cat", ["--", str(dash_f)]).stdout) == b"dash-ok\n", "dash:cat")
        r.check(r.run("basename", ["--", "-foo"]).stdout.strip() == b"-foo", "dash:basename")
        r.check(r.run("rm", ["--", str(dash_f)]).returncode == 0 and not dash_f.exists(), "dash:rm")

        missing = str(tmp / "does_not_exist.txt")
        for u in ("cat", "stat", "wc", "cksum", "md5sum", "sha256sum"):
            res = r.run(u, [missing])
            r.check(res.returncode != 0 and len(res.stderr) > 0, f"err:missing:{u}")

        r.check(r.run("sleep", ["not_a_number"]).returncode != 0, "err:sleep")
        r.check(r.run("factor", ["not_a_number"]).returncode != 0, "err:factor")
        r.check(r.run("date", ["-d", "not-a-date"]).returncode != 0, "err:date")
        r.check(r.run("base64", ["-d"], stdin=b"!!!").returncode != 0, "err:base64")
        r.check(r.run("base32", ["-d"], stdin=b"1890").returncode != 0, "err:base32")
        r.check(r.run("expr", ["1", "/", "0"]).returncode != 0, "err:expr:div0")
        r.check(r.run("tsort", stdin=b"a b\nb a\n").returncode != 0, "err:tsort:cycle")
        r.check(r.run("numfmt", ["--padding=abc", "100"]).returncode != 0, "err:numfmt:padding")

        # 11. Regression tests: combined short flags, cp/mv trailing slash & same-file, rm '.', CRLF -c
        r.check(r.run("base64", ["-di"], stdin=b"Zm9v!!!").stdout == b"foo", "reg:base64:-di")
        r.check(r.run("base32", ["-di"], stdin=b"MZXW6===!").stdout == b"foo", "reg:base32:-di")
        r.check(r.run("pr", ["-dt"], stdin=b"a\nb\n").returncode == 0, "reg:pr:-dt")

        cs_r = tmp / "cs_reg.txt"
        cs_r.write_bytes(b"=== 1 ===\nx\n")
        r.check(r.run("csplit", ["-sz", "-f", str(tmp / "csr_"), str(cs_r), "/^===/"]).returncode == 0, "reg:csplit:-sz")

        src_dir = tmp / "src_dir"
        dst_dir = tmp / "dst_dir"
        src_dir.mkdir()
        dst_dir.mkdir()
        (src_dir / "inside.txt").write_bytes(b"nested\n")
        r.check(
            r.run("cp", ["-r", str(src_dir) + os.sep, str(dst_dir)]).returncode == 0
            and (dst_dir / "src_dir" / "inside.txt").read_bytes() == b"nested\n",
            "reg:cp:trailing_slash",
        )
        same_f = tmp / "same.txt"
        same_f.write_bytes(b"keep\n")
        r.check(r.run("cp", [str(same_f), str(same_f)]).returncode != 0 and same_f.read_bytes() == b"keep\n", "reg:cp:samefile")
        r.check(r.run("mv", [str(same_f), str(same_f)]).returncode != 0 and same_f.read_bytes() == b"keep\n", "reg:mv:samefile")
        r.check(r.run("rm", ["-rf", "."]).returncode != 0, "reg:rm:dot")
        r.check(r.run("rm", ["-rf", ".."]).returncode != 0, "reg:rm:dotdot")

        crlf_manifest = tmp / "crlf.sha256"
        crlf_manifest.write_bytes(f"{hashlib.sha256(b'keep\n').hexdigest()}  {same_f}\r\n".encode())
        r.check(r.run("sha256sum", ["-c", str(crlf_manifest)]).returncode == 0, "reg:sha256sum:crlf")
        crlf_b2 = tmp / "crlf.b2"
        crlf_b2.write_bytes(f"{hashlib.blake2b(b'keep\n').hexdigest()}  {same_f}\r\n".encode())
        r.check(r.run("b2sum", ["-c", str(crlf_b2)]).returncode == 0, "reg:b2sum:crlf")

        # 12. CLI Contracts: unknown long options rejected cleanly + attached short options + sort -h / -k2,2n
        opt_free_tools = {"true", "false", "echo", "yes", "printf", "test", "expr"}
        for u in ALL_66:
            if u in opt_free_tools:
                continue
            ur = r.run(u, ["--definitely-unknown-flag"])
            r.check(ur.returncode != 0 and len(ur.stderr) > 0, f"unknown-opt:{u}", f"rc={ur.returncode}")

        r.check(norm(r.run("head", ["-n2"], stdin=b"1\n2\n3\n").stdout) == b"1\n2\n", "attached:head:-n2")
        r.check(norm(r.run("tail", ["-n2"], stdin=b"1\n2\n3\n").stdout) == b"2\n3\n", "attached:tail:-n2")
        r.check(norm(r.run("fold", ["-w4"], stdin=b"abcdefgh\n").stdout) == b"abcd\nefgh\n", "attached:fold:-w4")
        r.check(norm(r.run("expand", ["-t4"], stdin=b"a\tb\n").stdout) == b"a   b\n", "attached:expand:-t4")
        r.check(norm(r.run("unexpand", ["-at4"], stdin=b"a   b\n").stdout) == b"a\tb\n", "attached:unexpand:-at4")
        r.check(norm(r.run("sort", ["-k2,2n"], stdin=b"a 10\nb 2\nc 1\n").stdout) == b"c 1\nb 2\na 10\n", "sort:-k2,2n")
        r.check(norm(r.run("sort", ["-h"], stdin=b"2K\n1M\n500\n").stdout) == b"500\n2K\n1M\n", "sort:-h")

        # 13. Adversarial tests: integer overflow, directories as file inputs, RFC 4648 errors, multi-chunk streaming
        for expr_args, lbl in [
            (["9223372036854775807", "+", "1"], "adv:expr:add_ovf"),
            (["-9223372036854775808", "-", "1"], "adv:expr:sub_ovf"),
            (["9223372036854775807", "*", "2"], "adv:expr:mul_ovf"),
            (["-9223372036854775808", "/", "-1"], "adv:expr:div_ovf"),
        ]:
            er = r.run("expr", expr_args)
            r.check(er.returncode != 0 and b"overflow" in er.stderr.lower(), lbl, f"rc={er.returncode} err={er.stderr!r}")

        for u in ("cat", "wc", "cksum", "sum", "md5sum", "sha256sum", "b2sum", "base64", "base32"):
            dr = r.run(u, [str(tmp)])
            r.check(dr.returncode != 0 and b"directory" in dr.stderr.lower(), f"adv:dir:{u}", f"rc={dr.returncode} err={dr.stderr!r}")

        for bad_b64 in (b"A", b"Zg=", b"Zg==A"):
            r.check(r.run("base64", ["-d"], stdin=bad_b64).returncode != 0, f"adv:b64:{bad_b64.decode()}")
        for bad_b32 in (b"A", b"MY="):
            r.check(r.run("base32", ["-d"], stdin=bad_b32).returncode != 0, f"adv:b32:{bad_b32.decode()}")

        # Multi-chunk (>64 KiB) O(1)/O(K) streaming verification
        big_no_lf = bytes(b for b in range(256) if b != 10) * 600  # ~153 KiB
        big_f = tmp / "stream_153k.bin"
        big_f.write_bytes(big_no_lf)
        b64_big = r.run("base64", [str(big_f)]).stdout
        r.check(r.run("base64", ["-d"], stdin=b64_big).stdout == big_no_lf, "adv:stream:base64_153k")
        b32_big = r.run("base32", [str(big_f)]).stdout
        r.check(r.run("base32", ["-d"], stdin=b32_big).stdout == big_no_lf, "adv:stream:base32_153k")
        r.check(r.run("tail", ["-c", "37", str(big_f)]).stdout == big_no_lf[-37:], "adv:stream:tail_ring")
        r.check(r.run("tail", ["-c", "+100001", str(big_f)]).stdout == big_no_lf[100000:], "adv:stream:tail_plus")

        print(f"coreutils-cpp C++26 test summary: {r.passed} passed, {r.failed} failed.")
        return 0 if r.failed == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
