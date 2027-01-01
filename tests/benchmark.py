#!/usr/bin/env python3
"""Reproducible mini-benchmark for representative pure-C++26 coreutils-cpp utilities.

Measures wall-clock throughput on synthetic temporary data (cleaned up automatically).
Usage:
    python3 tests/benchmark.py --bin-dir build/bin
"""

from __future__ import annotations

import argparse
import platform
import shutil
import statistics
import subprocess
import tempfile
import time
from pathlib import Path


def bench(cmd: list[str], runs: int = 5) -> float:
    times: list[float] = []
    for _ in range(runs):
        t0 = time.perf_counter()
        subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
        times.append(time.perf_counter() - t0)
    return statistics.median(times)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin-dir", required=True, type=Path)
    ap.add_argument("--runs", type=int, default=5)
    args = ap.parse_args()

    bin_dir = args.bin_dir.resolve()
    ext = ".exe" if platform.system() == "Windows" else ""

    with tempfile.TemporaryDirectory(prefix="coreutils_cpp26_bench_") as td:
        tmp = Path(td)

        # 1. 16 MiB text file (~250k lines)
        text_16m = tmp / "text_16m.txt"
        line = b"The quick brown fox jumps over the lazy dog 0123456789 modern cpp26\n"
        text_16m.write_bytes(line * (16 * 1024 * 1024 // len(line)))
        text_mb = text_16m.stat().st_size / (1024 * 1024)

        # 2. 100k unsorted lines for sort
        unsorted = tmp / "unsorted_100k.txt"
        lines = [f"item-{(i * 7919) % 100000:06d} value-{i}\n".encode() for i in range(100_000)]
        unsorted.write_bytes(b"".join(lines))

        # 3. 16 MiB binary blob for hashes & base64
        blob_16m = tmp / "blob_16m.bin"
        chunk = bytes(range(256)) * 4096  # 1 MiB
        blob_16m.write_bytes(chunk * 16)
        blob_mb = blob_16m.stat().st_size / (1024 * 1024)

        cases = [
            ("cat (16 MiB binary)", [str(bin_dir / f"cat{ext}"), str(blob_16m)], ["cat", str(blob_16m)], blob_mb),
            ("wc (-l -w -c, 16 MiB text)", [str(bin_dir / f"wc{ext}"), "-l", "-w", "-c", str(text_16m)], ["wc", "-l", "-w", "-c", str(text_16m)], text_mb),
            ("cut (-d' ' -f1,3, 16 MiB)", [str(bin_dir / f"cut{ext}"), "-d", " ", "-f1,3", str(text_16m)], ["cut", "-d", " ", "-f1,3", str(text_16m)], text_mb),
            ("expand (-t4, 16 MiB text)", [str(bin_dir / f"expand{ext}"), "-t4", str(text_16m)], ["expand", "-t", "4", str(text_16m)], text_mb),
            ("sort (100k lines)", [str(bin_dir / f"sort{ext}"), str(unsorted)], ["sort", str(unsorted)], unsorted.stat().st_size / (1024 * 1024)),
            ("cksum (16 MiB binary)", [str(bin_dir / f"cksum{ext}"), str(blob_16m)], ["cksum", str(blob_16m)], blob_mb),
            ("b2sum (16 MiB binary)", [str(bin_dir / f"b2sum{ext}"), str(blob_16m)], ["b2sum", str(blob_16m)], blob_mb),
            ("sha256sum (16 MiB binary)", [str(bin_dir / f"sha256sum{ext}"), str(blob_16m)], ["shasum", "-a", "256", str(blob_16m)] if shutil.which("shasum") else ["sha256sum", str(blob_16m)], blob_mb),
            ("base64 (16 MiB binary)", [str(bin_dir / f"base64{ext}"), str(blob_16m)], ["base64", str(blob_16m)], blob_mb),
            ("factor (64-bit semiprimes)", [str(bin_dir / f"factor{ext}"), "999999937", "1000000007", "2305843009213693951", "999999937000000007"], ["gfactor", "999999937", "1000000007", "2305843009213693951", "999999937000000007"], 0.0),
        ]

        print(f"Platform: {platform.system()} {platform.machine()} | Runs: {args.runs} (median)\n")
        print(f"{'Benchmark':<30} | {'coreutils-cpp':>14} | {'Throughput':>12} | {'System Tool':>14}")
        print("-" * 80)

        for label, cu_cmd, sys_cmd, mb in cases:
            cu_t = bench(cu_cmd, args.runs)
            tp = f"{mb / cu_t:,.0f} MiB/s" if mb > 0 else "—"
            sys_str = "n/a"
            if shutil.which(sys_cmd[0]):
                try:
                    sys_t = bench(sys_cmd, args.runs)
                    sys_str = f"{sys_t * 1000:.1f} ms"
                except subprocess.CalledProcessError:
                    sys_str = "n/a"
            print(f"{label:<30} | {cu_t * 1000:>11.1f} ms | {tp:>12} | {sys_str:>14}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
