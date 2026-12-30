#!/usr/bin/env python3
"""Generate UNIX man(1) pages and bash/zsh/fish shell completions from built coreutils-cpp binaries."""

from __future__ import annotations

import argparse
import datetime
import os
import re
import subprocess
import sys
from pathlib import Path

OPT_RE = re.compile(r"^\s*(?:(-[A-Za-z0-9]),\s*)?(--[a-zA-Z0-9_-]+(?:=[\[\]A-Z0-9_|-]+)?)\s{2,}(.*)$")
SHORT_ONLY_RE = re.compile(r"^\s*(-[A-Za-z0-9])\s{2,}(.*)$")


def roff_escape(text: str) -> str:
    text = text.replace("\\", "\\\\")
    text = text.replace("-", "\\-")
    if text.startswith(".") or text.startswith("'"):
        text = "\\&" + text
    return text


def parse_help(help_text: str) -> tuple[list[str], str, list[tuple[str, str, str]]]:
    lines = help_text.splitlines()
    synopsis: list[str] = []
    desc_lines: list[str] = []
    options: list[tuple[str, str, str]] = []

    in_usage = False
    after_usage = False
    for line in lines:
        if line.startswith("Usage:") or line.startswith("  or:"):
            in_usage = True
            synopsis.append(line.replace("Usage:", "").replace("  or:", "").strip())
            continue
        if in_usage and not line.strip():
            in_usage = False
            after_usage = True
            continue
        m = OPT_RE.match(line)
        if m:
            short_o = m.group(1) or ""
            long_o = m.group(2) or ""
            desc = m.group(3).strip()
            options.append((short_o, long_o, desc))
            continue
        m2 = SHORT_ONLY_RE.match(line)
        if m2:
            options.append((m2.group(1), "", m2.group(2).strip()))
            continue
        if after_usage and not options and line.strip() and not line.startswith(" "):
            desc_lines.append(line.strip())

    summary = desc_lines[0] if desc_lines else "GNU Coreutils C++26 utility"
    return synopsis, summary, options


def render_manpage(name: str, version: str, help_text: str) -> str:
    synopsis, summary, options = parse_help(help_text)
    date_str = datetime.date.today().strftime("%B %Y")
    out = [
        f'.TH {name.upper()} "1" "{date_str}" "coreutils-cpp {version}" "User Commands"',
        ".SH NAME",
        f"{roff_escape(name)} \\- {roff_escape(summary)}",
        ".SH SYNOPSIS",
    ]
    for syn in synopsis:
        out.append(".B " + roff_escape(syn))
        out.append(".br")
    out.append(".SH DESCRIPTION")
    out.append(roff_escape(summary))
    if options:
        out.append(".SH OPTIONS")
        for short_o, long_o, desc in options:
            spec = ", ".join(x for x in (short_o, long_o) if x)
            out.append(".TP")
            out.append(f"\\fB{roff_escape(spec)}\\fR")
            out.append(roff_escape(desc))
    out.extend([
        ".SH AUTHOR",
        "Written in Modern C++26 as part of the coreutils-cpp project.",
        ".SH COPYRIGHT",
        "Licensed under the Boost Software License 1.0 (BSL-1.0).",
        ".SH SEE ALSO",
        "Full documentation: <https://github.com/maidis/coreutils-cpp>",
    ])
    return "\n".join(out) + "\n"


def generate_completions(
    util_opts: dict[str, list[tuple[str, str, str]]], out_dir: Path
) -> None:
    comp_dir = out_dir / "completions"
    comp_dir.mkdir(parents=True, exist_ok=True)

    # 1. Bash completions
    bash_lines = [
        "# Bash completions for coreutils-cpp (auto-generated)",
        "_coreutils_cpp_complete() {",
        '    local cur="${COMP_WORDS[COMP_CWORD]}"',
        '    local cmd="${COMP_WORDS[0]##*/}"',
        '    local opts=""',
        '    case "$cmd" in',
    ]
    for name, opts in sorted(util_opts.items()):
        flags = []
        for s, l, _ in opts:
            if s:
                flags.append(s)
            if l:
                flags.append(l.split("=", 1)[0])
        if flags:
            bash_lines.append(f'        {name}) opts="{" ".join(flags)}" ;;')
    bash_lines.extend([
        '        coreutils) opts="--help --version --list ' + " ".join(sorted(util_opts.keys())) + '" ;;',
        "    esac",
        '    if [[ "$cur" == -* ]]; then',
        '        COMPREPLY=( $(compgen -W "$opts" -- "$cur") )',
        "    else",
        '        COMPREPLY=( $(compgen -f -- "$cur") )',
        "    fi",
        "}",
        "complete -F _coreutils_cpp_complete coreutils " + " ".join(sorted(util_opts.keys())),
    ])
    (comp_dir / "coreutils.bash").write_text("\n".join(bash_lines) + "\n", encoding="utf-8")

    # 2. Zsh completions
    zsh_lines = [
        "#compdef coreutils " + " ".join(sorted(util_opts.keys())),
        "# Zsh completions for coreutils-cpp (auto-generated)",
        'local cmd="$service"',
        'case "$cmd" in',
    ]
    for name, opts in sorted(util_opts.items()):
        specs = []
        for s, l, desc in opts:
            clean_desc = desc.replace("'", "").replace("[", "(").replace("]", ")")
            if l:
                flag = l.split("=", 1)[0]
                specs.append(f"'{flag}[{clean_desc}]'")
            elif s:
                specs.append(f"'{s}[{clean_desc}]'")
        if specs:
            zsh_lines.append(f"    {name}) _arguments {' '.join(specs)} '*:file:_files' ;;")
    zsh_lines.extend([
        "    coreutils) _values 'utility' " + " ".join(f"'{u}'" for u in sorted(util_opts.keys())) + " ;;",
        "esac",
    ])
    (comp_dir / "_coreutils").write_text("\n".join(zsh_lines) + "\n", encoding="utf-8")

    # 3. Fish completions
    fish_lines = ["# Fish completions for coreutils-cpp (auto-generated)"]
    for name, opts in sorted(util_opts.items()):
        for s, l, desc in opts:
            parts = [f"complete -c {name}"]
            if s and len(s) == 2:
                parts.append(f"-s {s[1]}")
            if l:
                parts.append(f"-l {l.lstrip('-').split('=', 1)[0]}")
            clean_desc = desc.replace("'", "")
            if clean_desc:
                parts.append(f"-d '{clean_desc}'")
            fish_lines.append(" ".join(parts))
    (comp_dir / "coreutils.fish").write_text("\n".join(fish_lines) + "\n", encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate man pages and shell completions for coreutils-cpp")
    parser.add_argument("--bin-dir", type=Path, default=Path("build/bin"), help="Built binaries directory")
    parser.add_argument("--out-dir", type=Path, default=Path("build/share"), help="Output share directory")
    parser.add_argument("--version", default="2.0.0", help="Version string for man pages")
    args = parser.parse_args()

    bin_dir = args.bin_dir.resolve()
    out_dir = args.out_dir.resolve()
    man_dir = out_dir / "man" / "man1"
    man_dir.mkdir(parents=True, exist_ok=True)

    util_opts: dict[str, list[tuple[str, str, str]]] = {}
    count = 0
    for entry in sorted(bin_dir.iterdir()):
        if not entry.is_file() or not os.access(entry, os.X_OK):
            continue
        name = entry.stem if entry.suffix == ".exe" else entry.name
        if name in ("coreutils", "coreutils_unit_tests"):
            continue
        proc = subprocess.run(
            [str(entry), "--help"],
            capture_output=True,
            text=True,
            timeout=5,
        )
        help_text = proc.stdout if proc.stdout.strip() else proc.stderr
        if not help_text.strip():
            continue
        _, _, opts = parse_help(help_text)
        util_opts[name] = opts
        (man_dir / f"{name}.1").write_text(render_manpage(name, args.version, help_text), encoding="utf-8")
        count += 1

    generate_completions(util_opts, out_dir)
    print(f"Generated {count} man(1) pages in {man_dir} and bash/zsh/fish completions in {out_dir / 'completions'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
