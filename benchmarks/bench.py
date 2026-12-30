#!/usr/bin/env python3
"""Benchmark suite comparing coreutils-cpp vs GNU / system coreutils.

Runs strictly inside an isolated temporary directory and measures wall-clock
median times over multiple iterations for I/O-bound, CPU-bound, and crypto
workloads. Emits a Markdown summary table.
"""

from __future__ import annotations

import argparse
import os
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def resolve_ref_bin(name: str, ref_dir: Path | None) -> str | None:
    if ref_dir is not None:
        for candidate in (ref_dir / name, ref_dir / f"{name}.exe", ref_dir / f"g{name}"):
            if candidate.exists() and os.access(candidate, os.X_OK):
                return str(candidate)
    # Prefer Homebrew GNU gnubin on macOS if available
    brew_gnubin = Path("/opt/homebrew/opt/coreutils/libexec/gnubin") / name
    if brew_gnubin.exists() and os.access(brew_gnubin, os.X_OK):
        return str(brew_gnubin)
    found = shutil.which(name)
    return found


def resolve_cu_bin(name: str, bin_dir: Path) -> str | None:
    for candidate in (bin_dir / name, bin_dir / f"{name}.exe"):
        if candidate.exists() and os.access(candidate, os.X_OK):
            return str(candidate)
    return None


def measure(cmd: list[str], cwd: Path, repeats: int, stdin_path: Path | None = None) -> float:
    times: list[float] = []
    # 1 warmup run
    for i in range(repeats + 1):
        t0 = time.perf_counter()
        if stdin_path is not None:
            with open(stdin_path, "rb") as fin:
                res = subprocess.run(cmd, cwd=cwd, stdin=fin, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        else:
            res = subprocess.run(cmd, cwd=cwd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        dt = time.perf_counter() - t0
        if res.returncode != 0:
            raise RuntimeError(f"Command failed (rc={res.returncode}): {cmd}")
        if i > 0:
            times.append(dt)
    return statistics.median(times)


def main() -> int:
    parser = argparse.ArgumentParser(description="Benchmark coreutils-cpp vs GNU/system coreutils")
    parser.add_argument("--bin-dir", type=Path, default=Path("build/bin"), help="coreutils-cpp binary directory")
    parser.add_argument("--ref-dir", type=Path, default=None, help="Reference GNU coreutils directory")
    parser.add_argument("--repeats", type=int, default=5, help="Measured runs per benchmark (median reported)")
    parser.add_argument("--size-mb", type=int, default=16, help="Input test file size in MiB (default: 16)")
    args = parser.parse_args()

    bin_dir = args.bin_dir.resolve()
    if not bin_dir.is_dir():
        print(f"ERROR: --bin-dir does not exist: {bin_dir}", file=sys.stderr)
        return 1

    with tempfile.TemporaryDirectory(prefix="coreutils_bench_") as tmp:
        work = Path(tmp)
        size_bytes = args.size_mb * 1024 * 1024

        # Generate deterministic benchmark inputs
        line = b"0123456789 alpha beta gamma delta epsilon zeta eta theta iota kappa\n"
        text_file = work / "text.txt"
        with open(text_file, "wb") as f:
            reps = max(1, size_bytes // len(line))
            f.write(line * reps)

        # Unsorted file for sort (~200k lines)
        sort_file = work / "unsorted.txt"
        with open(sort_file, "wb") as f:
            seed = 0x123456789ABCDEF0
            chunk: list[bytes] = []
            for i in range(200_000):
                seed = (seed * 6364136223846793005 + 1442695040888963407) & ((1 << 64) - 1)
                chunk.append(f"{seed:016x} item_{i % 1000:04d} value_{seed % 100000}\n".encode())
            f.writelines(chunk)

        b64_file = work / "encoded.b64"
        cu_b64 = resolve_cu_bin("base64", bin_dir)
        if cu_b64:
            with open(b64_file, "wb") as out_f:
                subprocess.run([cu_b64, str(text_file)], stdout=out_f, check=True)

        cp_dst_cu = work / "copy_cu.bin"
        cp_dst_ref = work / "copy_ref.bin"

        cases = [
            ("cat (stream)",      "cat",       [str(text_file)], None),
            ("wc -lwc",           "wc",        ["-lwc", str(text_file)], None),
            ("wc -l (fast)",      "wc",        ["-l", str(text_file)], None),
            ("tr a-z A-Z",        "tr",        ["a-z", "A-Z"], text_file),
            ("sort (200k lines)", "sort",      [str(sort_file)], None),
            ("sort --parallel=4", "sort",      ["--parallel=4", str(sort_file)], None),
            ("base64 encode",     "base64",    [str(text_file)], None),
            ("base64 -d decode",  "base64",    ["-d", str(b64_file)], None),
            ("cksum CRC-32",      "cksum",     [str(text_file)], None),
            ("md5sum",            "md5sum",    [str(text_file)], None),
            ("sha256sum",         "sha256sum", [str(text_file)], None),
            ("sha512sum",         "sha512sum", [str(text_file)], None),
            ("b2sum",             "b2sum",     [str(text_file)], None),
            ("seq 1 1000000",     "seq",       ["1", "1000000"], None),
            ("factor (10^15+37)", "factor",    ["1000000000000037", "999999999999989", "2305843009213693951"], None),
        ]

        print(f"# coreutils-cpp Benchmark Report ({args.size_mb} MiB payload, median of {args.repeats} runs)\n")
        print("| Workload | coreutils-cpp (ms) | Reference (ms) | Speedup |")
        print("| --- | ---: | ---: | ---: |")

        for label, util, util_args, stdin_p in cases:
            cu_bin = resolve_cu_bin(util, bin_dir)
            ref_bin = resolve_ref_bin(util, args.ref_dir)
            if not cu_bin:
                print(f"| `{label}` | missing | - | - |")
                continue
            try:
                t_cu = measure([cu_bin, *util_args], work, args.repeats, stdin_p)
            except Exception as exc:
                print(f"| `{label}` | err ({exc}) | - | - |")
                continue

            if ref_bin:
                try:
                    t_ref = measure([ref_bin, *util_args], work, args.repeats, stdin_p)
                    speedup = t_ref / t_cu if t_cu > 0 else 0.0
                    print(f"| `{label}` | {t_cu*1000:.2f} | {t_ref*1000:.2f} | **{speedup:.2f}x** |")
                except Exception:
                    print(f"| `{label}` | {t_cu*1000:.2f} | n/a | - |")
            else:
                print(f"| `{label}` | {t_cu*1000:.2f} | n/a | - |")

        # Zero-copy cp benchmark
        cu_cp = resolve_cu_bin("cp", bin_dir)
        ref_cp = resolve_ref_bin("cp", args.ref_dir)
        if cu_cp:
            def run_cp(exe: str, dst: Path) -> float:
                ts: list[float] = []
                for i in range(args.repeats + 1):
                    if dst.exists():
                        dst.unlink()
                    t0 = time.perf_counter()
                    subprocess.run([exe, str(text_file), str(dst)], check=True)
                    dt = time.perf_counter() - t0
                    if i > 0:
                        ts.append(dt)
                return statistics.median(ts)

            t_cu_cp = run_cp(cu_cp, cp_dst_cu)
            if ref_cp:
                t_ref_cp = run_cp(ref_cp, cp_dst_ref)
                print(f"| `cp ({args.size_mb} MiB)` | {t_cu_cp*1000:.2f} | {t_ref_cp*1000:.2f} | **{t_ref_cp/t_cu_cp:.2f}x** |")
            else:
                print(f"| `cp ({args.size_mb} MiB)` | {t_cu_cp*1000:.2f} | n/a | - |")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
