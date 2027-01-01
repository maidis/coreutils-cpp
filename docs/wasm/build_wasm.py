#!/usr/bin/env python3
"""Build all 66 unmodified standalone C++26 coreutils into one shared WebAssembly module.

Zero edits to */*.cpp: every utility is compiled as a separate object file with
`-Dmain=cu_<name>_main` (all helpers already have internal linkage via `namespace {}`)
and linked with `docs/wasm/dispatcher.cpp` into `<out>/coreutils.js` + `<out>/coreutils.wasm`.

Also supports `--native-test` to verify the exact multicall build & dispatcher locally
using a native C++26 compiler (clang++ or g++-16) without Emscripten installed.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


def discover_utilities(repo: Path) -> list[tuple[str, Path]]:
    utils: list[tuple[str, Path]] = []
    for cpp in sorted(repo.glob("*/*.cpp")):
        if cpp.parent.name in {"docs", "tests", "build", "cmake", "packaging"}:
            continue
        if cpp.stem == cpp.parent.name:
            utils.append((cpp.stem, cpp))
    return utils


def write_table_header(inc_path: Path, utils: list[tuple[str, Path]]) -> None:
    lines = [f"CU_UTILITY({name})" for name, _ in utils]
    inc_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def compile_one(cmd: list[str], label: str) -> None:
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"Compile failed for {label}:\n{res.stdout}\n{res.stderr}")


def build_wasm(repo: Path, out_dir: Path, jobs: int, emxx: str) -> None:
    utils = discover_utilities(repo)
    if not utils:
        raise SystemExit("No utilities found!")

    out_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="cu_wasm_") as tmp:
        tmp_dir = Path(tmp)
        obj_dir = tmp_dir / "obj"
        obj_dir.mkdir()
        write_table_header(tmp_dir / "cu_table.inc", utils)

        common_flags = [
            "-std=c++26",
            "-O2",
            "-fexceptions",
            "-Wno-unused-command-line-argument",
        ]

        tasks: list[tuple[list[str], str, Path]] = []
        for name, src in utils:
            obj = obj_dir / f"{name}.o"
            cmd = [emxx, *common_flags, f"-Dmain=cu_{name}_main", "-c", str(src), "-o", str(obj)]
            tasks.append((cmd, name, obj))

        disp_obj = obj_dir / "dispatcher.o"
        disp_src = repo / "docs" / "wasm" / "dispatcher.cpp"
        tasks.append((
            [emxx, *common_flags, f"-I{tmp_dir}", "-c", str(disp_src), "-o", str(disp_obj)],
            "dispatcher",
            disp_obj,
        ))

        print(f"Compiling {len(utils)} C++26 utilities + dispatcher with {emxx} (-j{jobs})...")
        with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
            futs = [ex.submit(compile_one, cmd, label) for cmd, label, _ in tasks]
            for f in concurrent.futures.as_completed(futs):
                f.result()

        objs = [str(obj) for _, _, obj in tasks]
        out_js = out_dir / "coreutils.js"
        link_cmd = [
            emxx,
            "-O2",
            "-fexceptions",
            *objs,
            "-sMODULARIZE=1",
            "-sEXPORT_NAME=createCoreutilsModule",
            "-sENVIRONMENT=worker,web,node",
            "-sALLOW_MEMORY_GROWTH=1",
            "-sINITIAL_MEMORY=33554432",
            "-sSTACK_SIZE=2097152",
            "-sFORCE_FILESYSTEM=1",
            '-sEXPORTED_FUNCTIONS=["_cu_run","_malloc","_free"]',
            '-sEXPORTED_RUNTIME_METHODS=["FS","ccall","stringToUTF8","lengthBytesUTF8","HEAPU32"]',
            "-o",
            str(out_js),
        ]
        print(f"Linking {len(objs)} objects into {out_js} + coreutils.wasm...")
        res = subprocess.run(link_cmd, capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError(f"Link failed:\n{res.stdout}\n{res.stderr}")

        worker_src = repo / "docs" / "wasm" / "playground_worker.js"
        if worker_src.exists():
            shutil.copy2(worker_src, out_dir / "playground_worker.js")

        wasm_size = (out_dir / "coreutils.wasm").stat().st_size
        js_size = out_js.stat().st_size
        print(
            f"Built coreutils.wasm ({wasm_size / 1024:.1f} KiB) + coreutils.js "
            f"({js_size / 1024:.1f} KiB) for {len(utils)} utilities."
        )


def run_native_test(repo: Path, jobs: int, cxx: str) -> None:
    utils = discover_utilities(repo)
    with tempfile.TemporaryDirectory(prefix="cu_native_mc_") as tmp:
        tmp_dir = Path(tmp)
        obj_dir = tmp_dir / "obj"
        obj_dir.mkdir()
        write_table_header(tmp_dir / "cu_table.inc", utils)

        flags = ["-std=c++26", "-O2", "-Wall", "-Wextra"]
        tasks: list[tuple[list[str], str, Path]] = []
        for name, src in utils:
            obj = obj_dir / f"{name}.o"
            tasks.append(([cxx, *flags, f"-Dmain=cu_{name}_main", "-c", str(src), "-o", str(obj)], name, obj))

        disp_obj = obj_dir / "dispatcher.o"
        disp_src = repo / "docs" / "wasm" / "dispatcher.cpp"
        tasks.append((
            [cxx, *flags, "-DCU_NATIVE_TEST_MAIN", f"-I{tmp_dir}", "-c", str(disp_src), "-o", str(disp_obj)],
            "dispatcher",
            disp_obj,
        ))

        print(f"[native-test] Compiling {len(utils)} utilities + dispatcher with {cxx} (-j{jobs})...")
        with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
            futs = [ex.submit(compile_one, cmd, label) for cmd, label, _ in tasks]
            for f in concurrent.futures.as_completed(futs):
                f.result()

        bin_path = tmp_dir / "cu_multicall"
        link_cmd = [cxx, "-O2", *[str(o) for _, _, o in tasks], "-o", str(bin_path)]
        res = subprocess.run(link_cmd, capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError(f"Native link failed:\n{res.stdout}\n{res.stderr}")

        # Run 11 sequential cross-utility calls inside ONE single process!
        st = subprocess.run([str(bin_path), "--selftest"], cwd=tmp_dir, capture_output=True, text=True)
        if st.returncode != 0:
            raise RuntimeError(f"In-process selftest failed (rc={st.returncode}):\n{st.stdout}\n{st.stderr}")

        # Exercise multi-tool sequential invocation & stdin/stdout/stderr redirection
        sin = tmp_dir / "in.txt"
        sout = tmp_dir / "out.txt"
        serr = tmp_dir / "err.txt"

        def run(util: str, args: list[str], data: bytes = b"") -> tuple[int, bytes, bytes]:
            sin.write_bytes(data)
            p = subprocess.run([str(bin_path), str(sin), str(sout), str(serr), util, *args])
            return p.returncode, sout.read_bytes(), serr.read_bytes()

        rc, out, err = run("sha256sum", [], b"abc")
        assert rc == 0 and out.startswith(b"ba7816bf8f01cfea"), (rc, out, err)
        rc, out, err = run("tr", ["a-z", "A-Z"], b"hello world\n")
        assert rc == 0 and out == b"HELLO WORLD\n", (rc, out, err)
        rc, out, err = run("base64", [], b"coreutils-cpp\n")
        assert rc == 0, (rc, out, err)
        rc, dec, err = run("base64", ["-d"], out)
        assert rc == 0 and dec == b"coreutils-cpp\n", (rc, dec, err)
        rc, out, err = run("factor", ["2305843009213693951"])
        assert rc == 0 and out == b"2305843009213693951: 2305843009213693951\n", (rc, out, err)
        rc, out, err = run("cut", ["-d,", "-f2"], b"a,10\nb,20\n")
        assert rc == 0 and out == b"10\n20\n", (rc, out, err)
        rc, out, err = run("sort", ["-rn"], out)
        assert rc == 0 and out == b"20\n10\n", (rc, out, err)

        print(f"[native-test] Multicall binary linked ({len(utils)}/66 utilities, 0 symbol collisions) and passed all dispatch tests!")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", type=Path, default=Path(__file__).resolve().parent.parent.parent)
    ap.add_argument("--out", type=Path, default=Path("_site"))
    ap.add_argument("--jobs", type=int, default=max(1, os.cpu_count() or 4))
    ap.add_argument("--emxx", default="em++")
    ap.add_argument("--native-test", action="store_true")
    ap.add_argument("--cxx", default="clang++")
    args = ap.parse_args()

    if args.native_test:
        run_native_test(args.repo, args.jobs, args.cxx)
    else:
        build_wasm(args.repo, args.out, args.jobs, args.emxx)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
