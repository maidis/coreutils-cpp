#!/usr/bin/env python3
"""Generate the interactive GitHub Pages 'Modern C++26 Coreutils Book' site.

Scans all standalone */*.cpp utilities directly from the repository and emits a
zero-dependency, accessible, light/dark static HTML site with instant search,
C++26 feature filters, 3-level learning path tabs, native <dialog> source viewer,
and one-click Compiler Explorer (Godbolt) launch links.
"""

from __future__ import annotations

import argparse
import html
import json
import re
from pathlib import Path

CATEGORIES: dict[str, str] = {
    # Shell & Control
    "true": "Shell & Control", "false": "Shell & Control", "yes": "Shell & Control",
    "echo": "Shell & Control", "printf": "Shell & Control", "sleep": "Shell & Control",
    "nproc": "Shell & Control",
    # Path & Filesystem
    "pwd": "Filesystem", "basename": "Filesystem", "dirname": "Filesystem",
    "realpath": "Filesystem", "readlink": "Filesystem", "mkdir": "Filesystem",
    "rmdir": "Filesystem", "rm": "Filesystem", "unlink": "Filesystem",
    "cp": "Filesystem", "mv": "Filesystem", "ln": "Filesystem", "link": "Filesystem",
    "touch": "Filesystem", "truncate": "Filesystem", "ls": "Filesystem",
    "du": "Filesystem", "df": "Filesystem", "chmod": "Filesystem", "stat": "Filesystem",
    "mktemp": "Filesystem", "pathchk": "Filesystem", "test": "Filesystem",
    # Text, Streams & Sorting
    "cat": "Text & Streams", "tac": "Text & Streams", "head": "Text & Streams",
    "tail": "Text & Streams", "wc": "Text & Streams", "nl": "Text & Streams",
    "cut": "Text & Streams", "paste": "Text & Streams", "tr": "Text & Streams",
    "expand": "Text & Streams", "unexpand": "Text & Streams", "fold": "Text & Streams",
    "fmt": "Text & Streams", "sort": "Text & Streams", "uniq": "Text & Streams",
    "comm": "Text & Streams", "join": "Text & Streams", "tee": "Text & Streams",
    "split": "Text & Streams", "shuf": "Text & Streams", "csplit": "Text & Streams",
    "pr": "Text & Streams",
    # Math, Graphs, Time, Encoding & Checksums
    "seq": "Math, Crypto & Time", "factor": "Math, Crypto & Time", "expr": "Math, Crypto & Time",
    "numfmt": "Math, Crypto & Time", "tsort": "Math, Crypto & Time", "od": "Math, Crypto & Time",
    "date": "Math, Crypto & Time", "base64": "Math, Crypto & Time", "base32": "Math, Crypto & Time",
    "cksum": "Math, Crypto & Time", "sum": "Math, Crypto & Time", "md5sum": "Math, Crypto & Time",
    "sha256sum": "Math, Crypto & Time", "b2sum": "Math, Crypto & Time",
}

FEATURE_PATTERNS: list[tuple[str, str]] = [
    ("static_assert", r"\bstatic_assert\s*\("),
    ("consteval", r"\bconsteval\b"),
    ("std::expected", r"\bstd::expected\b"),
    ("std::vformat", r"\bstd::vformat\b"),
    ("std::format", r"\bstd::format\b"),
    ("std::print", r"\bstd::print(ln)?\b"),
    ("std::ranges", r"\bstd::(ranges|views)::"),
    ("std::filesystem", r"<filesystem>"),
    ("std::chrono", r"<chrono>"),
    ("<bit>", r"<bit>"),
    ("std::from_chars", r"\bstd::from_chars\b"),
    ("concept", r"\bconcept\s+\w+"),
    ("std::regex", r"<regex>"),
    ("<random>", r"<random>"),
    ("std::deque", r"<deque>"),
]


def classify_level(lines: int) -> int:
    if lines <= 60:
        return 1
    if lines <= 135:
        return 2
    return 3


def scan_utilities(repo_root: Path) -> list[dict]:
    items: list[dict] = []
    for cpp in sorted(repo_root.glob("*/*.cpp")):
        if cpp.parent.name in {"build", "docs", "tests", "cmake", "packaging"}:
            continue
        name = cpp.stem
        code = cpp.read_text(encoding="utf-8")
        line_list = code.splitlines()
        nlines = len(line_list)

        summary = ""
        showcase = ""
        if line_list and line_list[0].startswith("//"):
            summary = line_list[0].lstrip("/ ").strip()
            if "—" in summary:
                summary = summary.split("—", 1)[1].strip()
        if len(line_list) > 1 and line_list[1].startswith("//"):
            showcase = line_list[1].lstrip("/ ").replace("C++26 showcase:", "").strip()

        features = [tag for tag, pat in FEATURE_PATTERNS if re.search(pat, code)]
        asserts = len(re.findall(r"\bstatic_assert\s*\(", code))

        items.append({
            "name": name,
            "path": f"{name}/{name}.cpp",
            "category": CATEGORIES.get(name, "Other"),
            "level": classify_level(nlines),
            "lines": nlines,
            "summary": summary,
            "showcase": showcase,
            "features": features,
            "asserts": asserts,
            "code": code,
        })
    return items


HTML_TEMPLATE = r"""<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>coreutils-cpp — Modern C++26 Standard Library Book</title>
  <meta name="description" content="Interactive textbook showcase of 66 standalone, single-file, zero-dependency ISO C++26 Core Utilities.">
  <meta property="og:type" content="website">
  <meta property="og:title" content="coreutils-cpp — Modern C++26 Standard Library Book">
  <meta property="og:description" content="66 standalone, single-file UNIX Core Utilities in pure ISO C++26 — 0 #ifdef, 0 OS headers, 0 external deps, 0 reinterpret_cast, 43 compile-time static_asserts.">
  <meta property="og:url" content="https://maidis.github.io/coreutils-cpp/">
  <meta property="og:image" content="https://maidis.github.io/coreutils-cpp/social-preview.png">
  <meta property="og:image:width" content="1280">
  <meta property="og:image:height" content="640">
  <meta name="twitter:card" content="summary_large_image">
  <meta name="twitter:title" content="coreutils-cpp — Modern C++26 Standard Library Book">
  <meta name="twitter:description" content="66 standalone, single-file UNIX Core Utilities in pure ISO C++26 — 0 #ifdef, 0 OS headers, 0 external deps, 43 static_asserts.">
  <meta name="twitter:image" content="https://maidis.github.io/coreutils-cpp/social-preview.png">
  <script>
    (function () {
      try {
        const saved = localStorage.getItem('cu-theme');
        if (saved && saved !== 'auto') document.documentElement.dataset.theme = saved;
      } catch {}
    })();
  </script>
  <style>
    :root {
      color-scheme: light dark;
      --bg: light-dark(#f8fafc, #0b1120);
      --surface: light-dark(#ffffff, #111827);
      --surface-alt: light-dark(#f1f5f9, #1e293b);
      --code-bg: light-dark(#f6f8fa, #0d1322);
      --text: light-dark(#0f172a, #e2e8f0);
      --muted: light-dark(#475569, #94a3b8);
      --border: light-dark(#cbd5e1, #334155);
      --accent: light-dark(#2563eb, #60a5fa);
      --accent-soft: light-dark(#dbeafe, #1e3a8a);
      --ok: light-dark(#15803d, #4ade80);
      --syn-kw: light-dark(#cf222e, #ff7b72);
      --syn-type: light-dark(#953800, #ffa657);
      --syn-std: light-dark(#0550ae, #79c0ff);
      --syn-fn: light-dark(#8250df, #d2a8ff);
      --syn-str: light-dark(#0a3069, #a5d6ff);
      --syn-num: light-dark(#116329, #7ee787);
      --syn-com: light-dark(#6e7781, #8b949e);
      --syn-pre: light-dark(#8250df, #c084fc);
      --radius: 12px;
      --mono: ui-monospace, SFMono-Regular, Menlo, Consolas, monospace;
      --sans: system-ui, -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
    }
    :root[data-theme="light"] {
      color-scheme: light;
      --bg: #f8fafc; --surface: #ffffff; --surface-alt: #f1f5f9; --code-bg: #f6f8fa;
      --text: #0f172a; --muted: #475569; --border: #cbd5e1;
      --accent: #2563eb; --accent-soft: #dbeafe; --ok: #15803d;
      --syn-kw: #cf222e; --syn-type: #953800; --syn-std: #0550ae; --syn-fn: #8250df;
      --syn-str: #0a3069; --syn-num: #116329; --syn-com: #6e7781; --syn-pre: #8250df;
    }
    :root[data-theme="dark"] {
      color-scheme: dark;
      --bg: #0b1120; --surface: #111827; --surface-alt: #1e293b; --code-bg: #0d1322;
      --text: #e2e8f0; --muted: #94a3b8; --border: #334155;
      --accent: #60a5fa; --accent-soft: #1e3a8a; --ok: #4ade80;
      --syn-kw: #ff7b72; --syn-type: #ffa657; --syn-std: #79c0ff; --syn-fn: #d2a8ff;
      --syn-str: #a5d6ff; --syn-num: #7ee787; --syn-com: #8b949e; --syn-pre: #c084fc;
    }
    :root[data-theme="nord"] {
      color-scheme: dark;
      --bg: #2e3440; --surface: #3b4252; --surface-alt: #434c5e; --code-bg: #272c36;
      --text: #eceff4; --muted: #aeb8cc; --border: #4c566a;
      --accent: #88c0d0; --accent-soft: #354c5a; --ok: #a3be8c;
      --syn-kw: #81a1c1; --syn-type: #ebcb8b; --syn-std: #88c0d0; --syn-fn: #8fbcbb;
      --syn-str: #a3be8c; --syn-num: #b48ead; --syn-com: #7b88a1; --syn-pre: #d08770;
    }
    :root[data-theme="dracula"] {
      color-scheme: dark;
      --bg: #21222c; --surface: #282a36; --surface-alt: #343746; --code-bg: #1e1f29;
      --text: #f8f8f2; --muted: #9aa2c0; --border: #44475a;
      --accent: #bd93f9; --accent-soft: #3d315b; --ok: #50fa7b;
      --syn-kw: #ff79c6; --syn-type: #8be9fd; --syn-std: #8be9fd; --syn-fn: #50fa7b;
      --syn-str: #f1fa8c; --syn-num: #bd93f9; --syn-com: #6272a4; --syn-pre: #ffb86c;
    }
    :root[data-theme="gruvbox"] {
      color-scheme: dark;
      --bg: #1d2021; --surface: #282828; --surface-alt: #3c3836; --code-bg: #1b1d1e;
      --text: #ebdbb2; --muted: #a89984; --border: #504945;
      --accent: #fe8019; --accent-soft: #4e341c; --ok: #b8bb26;
      --syn-kw: #fb4934; --syn-type: #fabd2f; --syn-std: #8ec07c; --syn-fn: #83a598;
      --syn-str: #b8bb26; --syn-num: #d3869b; --syn-com: #928374; --syn-pre: #fe8019;
    }
    :root[data-theme="solarized-light"] {
      color-scheme: light;
      --bg: #fdf6e3; --surface: #f7f0dc; --surface-alt: #eee8d5; --code-bg: #fdf6e3;
      --text: #073642; --muted: #586e75; --border: #d5ceb8;
      --accent: #268bd2; --accent-soft: #d9ecf8; --ok: #859900;
      --syn-kw: #859900; --syn-type: #b58900; --syn-std: #268bd2; --syn-fn: #cb4b16;
      --syn-str: #2aa198; --syn-num: #d33682; --syn-com: #93a1a1; --syn-pre: #6c71c4;
    }
    * { box-sizing: border-box; }
    body {
      margin: 0;
      font-family: var(--sans);
      background: var(--bg);
      color: var(--text);
      line-height: 1.55;
    }
    header {
      border-bottom: 1px solid var(--border);
      background: var(--surface);
      padding: 2rem 1.25rem 1.75rem;
    }
    .wrap { max-width: 1180px; margin: 0 auto; }
    .hero-top {
      display: flex;
      flex-wrap: wrap;
      justify-content: space-between;
      align-items: flex-start;
      gap: 1rem;
    }
    h1 { margin: 0; font-size: clamp(1.6rem, 3vw, 2.3rem); letter-spacing: -0.02em; }
    .subtitle { margin: .4rem 0 0; color: var(--muted); max-width: 68ch; }
    .nav-links { display: flex; gap: .6rem; flex-wrap: wrap; }
    .btn {
      display: inline-flex; align-items: center; gap: .4rem;
      padding: .5rem .9rem; border-radius: 8px; border: 1px solid var(--border);
      background: var(--surface-alt); color: var(--text); text-decoration: none;
      font-size: .9rem; font-weight: 500; cursor: pointer;
    }
    .btn:hover { border-color: var(--accent); color: var(--accent); }
    .btn:disabled { opacity: .42; cursor: not-allowed; pointer-events: none; }
    .btn-primary { background: var(--accent); color: #fff; border-color: var(--accent); }
    .btn-primary:hover { filter: brightness(1.08); color: #fff; }
    .stats {
      display: grid;
      grid-template-columns: repeat(auto-fit, minmax(150px, 1fr));
      gap: .75rem;
      margin-top: 1.25rem;
    }
    .stat {
      background: var(--surface-alt);
      border: 1px solid var(--border);
      border-radius: 10px;
      padding: .75rem 1rem;
    }
    .stat strong { display: block; font-size: 1.35rem; color: var(--accent); }
    .stat span { font-size: .82rem; color: var(--muted); }

    main { padding: 1.5rem 1.25rem 3.5rem; }
    search {
      display: grid;
      gap: .9rem;
      background: var(--surface);
      border: 1px solid var(--border);
      border-radius: var(--radius);
      padding: 1rem;
      margin-bottom: 1.25rem;
    }
    .search-row { display: flex; gap: .75rem; flex-wrap: wrap; align-items: center; }
    input[type="search"], select {
      font: inherit;
      padding: .55rem .8rem;
      border-radius: 8px;
      border: 1px solid var(--border);
      background: var(--bg);
      color: var(--text);
    }
    input[type="search"] { flex: 1 1 260px; }
    .chips { display: flex; flex-wrap: wrap; gap: .45rem; }
    .chip {
      font-family: var(--mono);
      font-size: .78rem;
      padding: .28rem .6rem;
      border-radius: 999px;
      border: 1px solid var(--border);
      background: var(--surface-alt);
      color: var(--text);
      cursor: pointer;
    }
    .chip[aria-pressed="true"] {
      background: var(--accent-soft);
      border-color: var(--accent);
      color: var(--accent);
      font-weight: 600;
    }
    .meta-bar {
      display: flex; justify-content: space-between; align-items: center;
      margin-bottom: .9rem; color: var(--muted); font-size: .9rem;
    }
    .grid {
      display: grid;
      grid-template-columns: repeat(auto-fill, minmax(310px, 1fr));
      gap: 1rem;
    }
    .card {
      background: var(--surface);
      border: 1px solid var(--border);
      border-radius: var(--radius);
      padding: 1rem 1.05rem;
      display: flex;
      flex-direction: column;
      gap: .55rem;
      cursor: pointer;
      transition: border-color .15s ease, transform .15s ease;
    }
    .card:hover, .card:focus-visible {
      border-color: var(--accent);
      outline: none;
      transform: translateY(-1px);
    }
    .card-head { display: flex; justify-content: space-between; align-items: baseline; gap: .5rem; }
    .card h2 { margin: 0; font-family: var(--mono); font-size: 1.1rem; color: var(--accent); }
    .badge {
      font-size: .74rem; padding: .15rem .5rem; border-radius: 999px;
      border: 1px solid var(--border); color: var(--muted); white-space: nowrap;
    }
    .badge-ok { color: var(--ok); border-color: var(--ok); }
    .card p { margin: 0; font-size: .9rem; color: var(--text); }
    .card-tags { display: flex; flex-wrap: wrap; gap: .3rem; margin-top: auto; padding-top: .3rem; }
    .tag {
      font-family: var(--mono); font-size: .72rem;
      padding: .12rem .42rem; border-radius: 6px;
      background: var(--surface-alt); color: var(--muted);
    }

    dialog {
      width: min(980px, 94vw);
      max-height: 88vh;
      padding: 0;
      border: 1px solid var(--border);
      border-radius: var(--radius);
      background: var(--surface);
      color: var(--text);
      overflow: hidden;
    }
    dialog::backdrop { background: rgb(0 0 0 / 0.62); backdrop-filter: blur(2px); }
    .dlg-head {
      display: flex; flex-wrap: wrap; justify-content: space-between; align-items: center;
      gap: .75rem; padding: 1rem 1.2rem;
      border-bottom: 1px solid var(--border); background: var(--surface-alt);
    }
    .dlg-title { margin: 0; font-family: var(--mono); font-size: 1.15rem; }
    .dlg-actions { display: flex; gap: .5rem; flex-wrap: wrap; }
    .dlg-body { padding: 1rem 1.2rem; overflow: auto; max-height: calc(88vh - 76px); }
    .compile-cmd {
      font-family: var(--mono); font-size: .82rem;
      background: var(--bg); border: 1px solid var(--border);
      border-radius: 8px; padding: .55rem .8rem; margin: 0 0 .9rem;
      overflow-x: auto;
    }
    pre.code {
      margin: 0;
      padding: .9rem 1rem;
      border-radius: 8px;
      border: 1px solid var(--border);
      background: var(--code-bg);
      font-family: var(--mono);
      font-size: .82rem;
      line-height: 1.52;
      overflow-x: auto;
      tab-size: 4;
    }
    .code-line { display: block; white-space: pre; }
    .ln {
      display: inline-block;
      width: 3.1ch;
      margin-right: 1.25ch;
      text-align: right;
      color: var(--muted);
      opacity: .58;
      user-select: none;
    }
    .tok-kw   { color: var(--syn-kw); font-weight: 600; }
    .tok-type { color: var(--syn-type); }
    .tok-std  { color: var(--syn-std); }
    .tok-fn   { color: var(--syn-fn); }
    .tok-str  { color: var(--syn-str); }
    .tok-num  { color: var(--syn-num); }
    .tok-com  { color: var(--syn-com); font-style: italic; }
    .tok-pre  { color: var(--syn-pre); font-weight: 600; }
    .theme-select {
      font: inherit;
      font-size: .88rem;
      padding: .46rem .72rem;
      border-radius: 8px;
      border: 1px solid var(--border);
      background: var(--surface-alt);
      color: var(--text);
      cursor: pointer;
    }
    footer {
      border-top: 1px solid var(--border);
      padding: 1.5rem 1.25rem;
      color: var(--muted);
      font-size: .88rem;
      text-align: center;
    }
    .btn-play {
      background: color-mix(in srgb, var(--ok) 18%, var(--surface-alt));
      border-color: color-mix(in srgb, var(--ok) 55%, var(--border));
      color: var(--ok);
      font-weight: 600;
    }
    .btn-play:hover { background: color-mix(in srgb, var(--ok) 26%, var(--surface-alt)); }
    dialog#playground { width: min(1140px, calc(100vw - 1.5rem)); max-height: 90vh; }
    .pg-presets {
      display: flex; flex-wrap: wrap; gap: .4rem; align-items: center;
      padding: .55rem 1.15rem;
      border-bottom: 1px solid var(--border);
      background: var(--surface-alt);
      font-size: .8rem;
    }
    .pg-presets .chip { padding: .24rem .62rem; font-size: .78rem; }
    .pg-status {
      font-family: var(--mono); font-size: .76rem;
      padding: .2rem .55rem; border-radius: 999px;
      border: 1px solid var(--border); background: var(--bg); color: var(--muted);
    }
    .pg-status.ok { color: var(--ok); border-color: color-mix(in srgb, var(--ok) 45%, var(--border)); }
    .pg-status.busy { color: var(--accent); border-color: var(--accent); }
    .pg-split {
      display: grid;
      grid-template-columns: minmax(0, 1.7fr) minmax(240px, 1fr);
      height: min(64vh, 560px);
    }
    @media (max-width: 820px) {
      .pg-split { grid-template-columns: 1fr; height: auto; }
      .pg-term { height: 46vh; }
      .pg-fs { max-height: 30vh; border-left: none; border-top: 1px solid var(--border); }
    }
    .pg-term {
      display: flex; flex-direction: column; min-height: 0;
      background: var(--code-bg);
      font-family: var(--mono); font-size: .83rem;
    }
    .pg-log {
      flex: 1; overflow-y: auto; padding: .85rem 1rem;
      line-height: 1.5; white-space: pre-wrap; word-break: break-word;
    }
    .pg-entry { margin-bottom: .75rem; }
    .pg-cmd-line { color: var(--accent); font-weight: 600; }
    .pg-cmd-meta { font-size: .72rem; color: var(--muted); font-weight: 400; margin-left: .5rem; }
    .pg-out { color: var(--text); margin: .15rem 0 0; }
    .pg-err { color: var(--syn-kw); margin: .15rem 0 0; }
    .pg-note { color: var(--muted); font-style: italic; font-size: .78rem; }
    .pg-prompt-bar {
      display: flex; align-items: center; gap: .5rem;
      padding: .55rem .85rem;
      border-top: 1px solid var(--border);
      background: var(--surface);
    }
    .pg-prompt-lbl { color: var(--ok); font-weight: 600; white-space: nowrap; font-size: .82rem; }
    .pg-prompt-bar input {
      flex: 1; min-width: 0; font-family: var(--mono); font-size: .84rem;
      background: transparent; border: none; color: var(--text); outline: none;
    }
    .pg-fs {
      display: flex; flex-direction: column; min-height: 0;
      border-left: 1px solid var(--border);
      background: var(--surface);
      font-family: var(--mono); font-size: .78rem;
    }
    .pg-fs-head {
      padding: .55rem .8rem; font-weight: 600; font-size: .78rem;
      border-bottom: 1px solid var(--border);
      background: var(--surface-alt);
      display: flex; justify-content: space-between; align-items: center;
    }
    .pg-tree { flex: 1; overflow-y: auto; padding: .5rem .65rem; }
    .pg-node {
      display: flex; justify-content: space-between; align-items: center; gap: .4rem;
      padding: .22rem .4rem; border-radius: 6px; cursor: pointer;
    }
    .pg-node:hover { background: var(--surface-alt); }
    .pg-node.dir { color: var(--accent); font-weight: 600; cursor: default; }
    .pg-node.link { color: var(--syn-fn); }
    .pg-node-sz { color: var(--muted); font-size: .72rem; flex-shrink: 0; }
    .pg-preview {
      border-top: 1px solid var(--border);
      background: var(--code-bg);
      padding: .55rem .75rem;
      max-height: 38%;
      overflow: auto;
      font-size: .75rem;
      white-space: pre-wrap;
      word-break: break-word;
    }
    .pg-preview-title { color: var(--muted); font-size: .72rem; margin-bottom: .3rem; }
    @media (prefers-reduced-motion: reduce) {
      .card { transition: none; }
      .card:hover { transform: none; }
    }
  </style>
</head>
<body>
  <header>
    <div class="wrap">
      <div class="hero-top">
        <div>
          <h1>coreutils-cpp — Modern C++26 Book</h1>
          <p class="subtitle">
            __COUNT__ completely self-contained, single-file ISO C++26 implementations of classic UNIX Core Utilities.
            Zero <code>#ifdef</code>, zero OS headers, zero external dependencies — compiles identically on Linux, macOS, Windows, and Haiku OS.
          </p>
        </div>
        <nav class="nav-links" aria-label="Project links">
          <select id="theme" class="theme-select" aria-label="Color theme">
            <option value="auto">Theme: Auto</option>
            <option value="light">Theme: Light</option>
            <option value="dark">Theme: Dark</option>
            <option value="nord">Theme: Nord</option>
            <option value="dracula">Theme: Dracula</option>
            <option value="gruvbox">Theme: Gruvbox</option>
            <option value="solarized-light">Theme: Solarized Light</option>
          </select>
          <button type="button" id="open-pg-btn" class="btn btn-play">&#9654; Interactive Playground (Wasm)</button>
          <a class="btn btn-primary" href="https://github.com/maidis/coreutils-cpp">GitHub Repo</a>
          <a class="btn" href="https://github.com/maidis/coreutils-cpp/blob/main/docs/blog/pure-cpp26-coreutils-field-report.md">Field Report</a>
          <a class="btn" href="https://github.com/maidis/coreutils-cpp/blob/main/docs/blog/legacy-cpp-vs-modern-cpp26.md">Legacy vs C++26</a>
          <a class="btn" href="https://github.com/maidis/coreutils-cpp/blob/main/docs/CPP26_GUIDE.md">Learning Guide</a>
          <a class="btn" href="https://github.com/maidis/coreutils-cpp/blob/main/docs/PERFORMANCE.md">Benchmarks</a>
          <a class="btn" href="https://github.com/maidis/coreutils-cpp/releases">Releases</a>
        </nav>
      </div>
      <div class="stats">
        <div class="stat"><strong>__COUNT__</strong><span>Standalone C++26 files</span></div>
        <div class="stat"><strong>__LINES__</strong><span>Total lines (avg ~__AVG__)</span></div>
        <div class="stat"><strong>__ASSERTS__</strong><span>Compile-time static_asserts</span></div>
        <div class="stat"><strong>0</strong><span>#ifdefs / OS headers / deps</span></div>
      </div>
    </div>
  </header>

  <main class="wrap">
    <search aria-label="Filter C++26 utilities">
      <div class="search-row">
        <input id="q" type="search" placeholder="Search utility, algorithm, or std feature (press / to focus)..." aria-label="Search utilities">
        <select id="cat" aria-label="Filter by category">
          <option value="">All Categories</option>
          <option value="Shell & Control">Shell &amp; Control</option>
          <option value="Filesystem">Filesystem</option>
          <option value="Text & Streams">Text &amp; Streams</option>
          <option value="Math, Crypto & Time">Math, Crypto &amp; Time</option>
        </select>
        <select id="lvl" aria-label="Filter by difficulty level">
          <option value="">All Levels</option>
          <option value="1">Level 1 — Foundations (&le;60 lines)</option>
          <option value="2">Level 2 — Streams &amp; Tables (61–135)</option>
          <option value="3">Level 3 — Deep Algorithms (136+)</option>
        </select>
        <button type="button" id="reset" class="btn">Reset</button>
      </div>
      <div class="chips" id="chips" role="group" aria-label="Filter by C++26 feature"></div>
    </search>

    <div class="meta-bar">
      <span id="shown" role="status" aria-live="polite"></span>
      <span>Click any card to read source or launch in Compiler Explorer</span>
    </div>

    <section class="grid" id="grid" aria-label="Utility catalog"></section>
  </main>

  <dialog id="viewer" aria-labelledby="dlg-title">
    <div class="dlg-head">
      <h2 class="dlg-title" id="dlg-title"></h2>
      <div class="dlg-actions">
        <button type="button" class="btn" id="prev-btn" aria-label="Previous utility">&larr; Prev</button>
        <button type="button" class="btn" id="next-btn" aria-label="Next utility">Next &rarr;</button>
        <button type="button" class="btn btn-play" id="try-pg-btn">&#9654; Try in Playground</button>
        <button type="button" class="btn" id="copy-btn">Copy Source</button>
        <a class="btn" id="gh-link" target="_blank" rel="noopener">GitHub</a>
        <a class="btn btn-primary" id="ce-link" target="_blank" rel="noopener">Open in Compiler Explorer</a>
        <button type="button" class="btn" id="close-btn" aria-label="Close">Close</button>
      </div>
    </div>
    <div class="dlg-body">
      <div class="compile-cmd" id="compile-cmd"></div>
      <pre class="code"><code id="code-box"></code></pre>
    </div>
  </dialog>

  <dialog id="playground" aria-labelledby="pg-title">
    <div class="dlg-head">
      <div style="display:flex;align-items:center;gap:.65rem;flex-wrap:wrap">
        <h2 class="dlg-title" id="pg-title">C++26 WebAssembly Playground</h2>
        <span class="pg-status" id="pg-status">Idle</span>
      </div>
      <div class="dlg-actions">
        <button type="button" class="btn" id="pg-stop" disabled>Stop (Ctrl+C)</button>
        <button type="button" class="btn" id="pg-reset-fs">Reset FS</button>
        <button type="button" class="btn" id="pg-clear">Clear</button>
        <button type="button" class="btn" id="pg-close" aria-label="Close playground">Close</button>
      </div>
    </div>
    <div class="pg-presets" id="pg-presets">
      <span style="color:var(--muted);font-weight:600">Try:</span>
    </div>
    <div class="pg-split">
      <div class="pg-term">
        <div class="pg-log" id="pg-log" role="log" aria-live="polite"></div>
        <form class="pg-prompt-bar" id="pg-form" autocomplete="off">
          <span class="pg-prompt-lbl" id="pg-prompt">demo@cpp26:~$</span>
          <input id="pg-in" type="text" spellcheck="false" placeholder="Type any of 66 C++26 commands (Tab to complete, help for list)..." aria-label="Shell command input">
          <button type="submit" class="btn btn-primary" style="padding:.3rem .65rem;font-size:.78rem">Run</button>
        </form>
      </div>
      <aside class="pg-fs" aria-label="Virtual filesystem explorer">
        <div class="pg-fs-head">
          <span>Virtual FS (/home/demo)</span>
          <span style="color:var(--muted);font-weight:400">MEMFS</span>
        </div>
        <div class="pg-tree" id="pg-tree"></div>
        <div class="pg-preview" id="pg-preview">
          <div class="pg-preview-title">Click any file above to inspect contents</div>
        </div>
      </aside>
    </div>
  </dialog>

  <footer>
    Licensed under Boost Software License 1.0 &middot; Built automatically from <code>*/*.cpp</code> with zero frameworks.
  </footer>

  <script id="catalog-data" type="application/json">__JSON_DATA__</script>
  <script>
    const DATA = JSON.parse(document.getElementById('catalog-data').textContent);
    const FEATURE_LIST = [
      'static_assert', 'consteval', 'std::expected', 'std::vformat',
      'std::format', 'std::ranges', 'std::filesystem', 'std::chrono',
      '<bit>', 'std::from_chars', 'concept', 'std::regex', '<random>', 'std::deque'
    ];

    const state = { q: '', cat: '', lvl: '', feature: '' };
    const grid = document.getElementById('grid');
    const shown = document.getElementById('shown');
    const qEl = document.getElementById('q');
    const catEl = document.getElementById('cat');
    const lvlEl = document.getElementById('lvl');
    const themeEl = document.getElementById('theme');
    const chipsEl = document.getElementById('chips');
    const viewer = document.getElementById('viewer');
    const dlgTitle = document.getElementById('dlg-title');
    const compileCmd = document.getElementById('compile-cmd');
    const codeBox = document.getElementById('code-box');
    const ghLink = document.getElementById('gh-link');
    const ceLink = document.getElementById('ce-link');
    const copyBtn = document.getElementById('copy-btn');
    const prevBtn = document.getElementById('prev-btn');
    const nextBtn = document.getElementById('next-btn');
    let activeCode = '';
    let currentFiltered = DATA;
    let activeName = '';

    const PG_EXAMPLES = {
      b2sum: 'b2sum -l 256 README.txt',
      base32: 'echo "Modern C++26" | base32 && echo "Modern C++26" | base32 | base32 -d',
      base64: 'base64 data/hello.bin && base64 data/hello.bin | base64 -d | od -tx1',
      basename: 'basename -s .cpp sha256sum/sha256sum.cpp',
      cat: 'cat -n notes.txt',
      chmod: 'chmod 600 notes.txt && ls -l notes.txt',
      cksum: 'cksum README.txt scores.csv',
      comm: 'comm docs/a.txt docs/b.txt',
      cp: 'cp README.txt copy.txt && ls -lh README.txt copy.txt',
      csplit: 'csplit -f chunk_ logs/app.log /ERROR/ && ls -lh chunk_*',
      cut: 'cut -d, -f1,3 scores.csv',
      date: 'date -u && date -d 2026-01-01T00:00:00Z +%A,%Y-%m-%d',
      df: 'df -h .',
      dirname: 'dirname /home/demo/logs/app.log',
      du: 'du -ah .',
      echo: 'echo -e "Line 1\\nLine 2\\t(C++26)"',
      expand: 'expand -t 4 notes.txt | cat -T',
      expr: 'expr 6 \\* 7 + 100',
      factor: 'factor 561 999999937 2305843009213693951',
      false: 'false || echo "false exited with non-zero status"',
      fmt: 'fmt -w 46 paragraph.txt',
      fold: 'fold -s -w 42 paragraph.txt',
      head: 'head -n 4 scores.csv',
      join: 'join -t, scores.csv teams.csv',
      link: 'link README.txt hardlink.txt && stat README.txt',
      ln: 'ln -s README.txt readme_sym.txt && ls -l readme_sym.txt && readlink readme_sym.txt',
      ls: 'ls -lah',
      md5sum: 'md5sum README.txt scores.csv',
      mkdir: 'mkdir -p sandbox/sub && tree sandbox',
      mktemp: 'mktemp -p . demo_XXXXXX',
      mv: 'cp notes.txt temp.txt && mv temp.txt renamed.txt && ls -l renamed.txt',
      nl: 'nl -ba -w 3 -s ": " notes.txt',
      nproc: 'nproc',
      numfmt: 'echo "1048576 2684354560" | numfmt --to=iec',
      od: 'od -tx1 -tc data/hello.bin',
      paste: 'paste -d " | " docs/a.txt docs/b.txt',
      pathchk: 'pathchk -p README.txt && echo "POSIX portable path OK"',
      pr: 'pr -2 -t scores.csv',
      printf: 'printf "%-10s %04d %#x\\n" "C++26" 42 255',
      pwd: 'pwd',
      readlink: 'ln -s logs/app.log app.lnk && readlink -f app.lnk',
      realpath: 'realpath logs/../README.txt',
      rm: 'touch scratch.tmp && rm -v scratch.tmp',
      rmdir: 'mkdir -p empty_a/empty_b && rmdir -pv empty_a/empty_b',
      seq: 'seq -w 1 2 11',
      sha256sum: 'sha256sum README.txt data/hello.bin',
      shuf: 'shuf -n 4 scores.csv',
      sleep: 'sleep 0.3 && echo "Awake after 300ms inside C++26 Wasm!"',
      sort: 'sort -t, -k3,3nr scores.csv',
      split: 'split -l 3 scores.csv part_ && ls -l part_*',
      stat: 'stat README.txt',
      sum: 'sum -r README.txt && sum -s README.txt',
      tac: 'tac docs/a.txt',
      tail: 'tail -n 3 logs/app.log',
      tee: 'echo "saved via tee" | tee tee_out.txt && cat tee_out.txt',
      test: 'test -f README.txt && echo "README.txt exists"',
      touch: 'touch hello_wasm.txt && ls -l hello_wasm.txt',
      tr: 'cat notes.txt | tr a-z A-Z',
      true: 'true && echo "true exited with 0"',
      truncate: 'cp README.txt trunc.txt && truncate -s 40 trunc.txt && cat trunc.txt',
      tsort: 'tsort deps.txt',
      unexpand: 'expand -t 4 notes.txt | unexpand -a -t 4 | cat -T',
      uniq: 'sort notes.txt | uniq -c',
      unlink: 'touch drop.tmp && unlink drop.tmp && echo "unlinked"',
      wc: 'wc -lwm README.txt scores.csv',
      yes: 'yes "Pure C++26 Wasm!" | head -n 5',
    };

    const PG_PRESETS = [
      ['CSV Pipeline', 'cat scores.csv | cut -d, -f2 | sort | uniq -c'],
      ['SHA-256 + Base64', 'sha256sum README.txt && base64 data/hello.bin | base64 -d | od -tx1'],
      ['Mersenne Prime', 'factor 2305843009213693951'],
      ['Topo Sort', 'tsort deps.txt'],
      ['Knuth-Plass fmt', 'fmt -w 46 paragraph.txt'],
      ['FS Sandbox Ops', 'mkdir -p demo && cp README.txt demo/ && ln -s README.txt link.txt && ls -lh'],
      ['yes | head', 'yes "ISO C++26" | head -n 5'],
    ];

    // Initialize and persist color theme selector
    themeEl.value = document.documentElement.dataset.theme || 'auto';
    themeEl.addEventListener('change', () => {
      const val = themeEl.value;
      if (val === 'auto') delete document.documentElement.dataset.theme;
      else document.documentElement.dataset.theme = val;
      try { localStorage.setItem('cu-theme', val); } catch {}
    });

    const CPP_KW = new Set([
      'alignas','alignof','auto','break','case','catch','class','concept','const',
      'consteval','constexpr','constinit','const_cast','continue','co_await','co_return',
      'co_yield','decltype','default','delete','do','dynamic_cast','else','enum','explicit',
      'export','extern','false','for','friend','goto','if','import','inline','module',
      'mutable','namespace','new','noexcept','nullptr','operator','private','protected',
      'public','reinterpret_cast','requires','return','sizeof','static','static_assert',
      'static_cast','struct','switch','template','this','thread_local','throw','true','try',
      'typedef','typeid','typename','union','using','virtual','volatile','while','final','override'
    ]);
    const CPP_TYPES = new Set([
      'bool','char','char8_t','char16_t','char32_t','double','float','int','long','short',
      'signed','unsigned','void','wchar_t','size_t','ptrdiff_t','int8_t','int16_t','int32_t',
      'int64_t','uint8_t','uint16_t','uint32_t','uint64_t','uintmax_t','intmax_t','streamsize'
    ]);

    function escHtml(s) {
      return s.replace(/[&<>"]/g, ch => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[ch]));
    }

    function highlightCpp(code) {
      const n = code.length;
      let i = 0;
      let out = '';
      const span = (cls, txt) =>
        txt.split('\n').map(part => `<span class="${cls}">${escHtml(part)}</span>`).join('\n');

      while (i < n) {
        const ch = code[i];

        // Line comment
        if (ch === '/' && code[i + 1] === '/') {
          let j = i + 2;
          while (j < n && code[j] !== '\n') ++j;
          out += span('tok-com', code.slice(i, j));
          i = j;
          continue;
        }
        // Block comment
        if (ch === '/' && code[i + 1] === '*') {
          let j = i + 2;
          while (j + 1 < n && !(code[j] === '*' && code[j + 1] === '/')) ++j;
          j = Math.min(n, j + 2);
          out += span('tok-com', code.slice(i, j));
          i = j;
          continue;
        }
        // Preprocessor directive (#include <...>)
        if (ch === '#' && (i === 0 || code[i - 1] === '\n' || /^[ \t]*$/.test(code.slice(code.lastIndexOf('\n', i - 1) + 1, i)))) {
          let j = i + 1;
          while (j < n && /[a-zA-Z_]/.test(code[j])) ++j;
          const dir = code.slice(i, j);
          out += span('tok-pre', dir);
          i = j;
          if (dir === '#include') {
            let k = i;
            while (k < n && (code[k] === ' ' || code[k] === '\t')) ++k;
            out += code.slice(i, k);
            i = k;
            if (code[i] === '<' || code[i] === '"') {
              const endCh = code[i] === '<' ? '>' : '"';
              let e = i + 1;
              while (e < n && code[e] !== endCh && code[e] !== '\n') ++e;
              if (e < n && code[e] === endCh) ++e;
              out += span('tok-str', code.slice(i, e));
              i = e;
            }
          }
          continue;
        }
        // Raw string literal R"delim(...)delim"
        if (ch === 'R' && code[i + 1] === '"') {
          let d = i + 2;
          while (d < n && code[d] !== '(' && code[d] !== '\n') ++d;
          if (code[d] === '(') {
            const closing = ')' + code.slice(i + 2, d) + '"';
            const endIdx = code.indexOf(closing, d + 1);
            const j = endIdx >= 0 ? endIdx + closing.length : n;
            out += span('tok-str', code.slice(i, j));
            i = j;
            continue;
          }
        }
        // String or char literal
        if (ch === '"' || ch === "'") {
          let j = i + 1;
          while (j < n && code[j] !== ch && code[j] !== '\n') {
            if (code[j] === '\\' && j + 1 < n) j += 2;
            else ++j;
          }
          if (j < n && code[j] === ch) ++j;
          out += span('tok-str', code.slice(i, j));
          i = j;
          continue;
        }
        // Numeric literal
        if ((ch >= '0' && ch <= '9') && (i === 0 || !/[a-zA-Z0-9_]/.test(code[i - 1]))) {
          let j = i + 1;
          while (j < n && /[0-9a-fA-FxXbB._uUlLfF']/.test(code[j])) ++j;
          out += span('tok-num', code.slice(i, j));
          i = j;
          continue;
        }
        // Identifiers, keywords, std::*, types, function calls
        if (/[a-zA-Z_]/.test(ch)) {
          let j = i + 1;
          while (j < n && /[a-zA-Z0-9_]/.test(code[j])) ++j;
          const word = code.slice(i, j);
          if ((word === 'std' || word === 'fs') && code[j] === ':' && code[j + 1] === ':') {
            let k = j + 2;
            while (k < n && /[a-zA-Z0-9_:]/.test(code[k])) ++k;
            out += span('tok-std', code.slice(i, k));
            i = k;
            continue;
          }
          if (CPP_KW.has(word)) {
            out += span('tok-kw', word);
          } else if (CPP_TYPES.has(word) || /^[A-Z][a-zA-Z0-9_]*$/.test(word)) {
            out += span('tok-type', word);
          } else if (code[j] === '(') {
            out += span('tok-fn', word);
          } else {
            out += escHtml(word);
          }
          i = j;
          continue;
        }

        out += escHtml(ch);
        ++i;
      }

      const lines = out.split('\n');
      if (lines.length > 1 && lines[lines.length - 1] === '') lines.pop();
      return lines
        .map((line, idx) => `<span class="code-line"><span class="ln">${idx + 1}</span>${line}</span>`)
        .join('');
    }

    for (const f of FEATURE_LIST) {
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'chip';
      btn.textContent = f;
      btn.setAttribute('aria-pressed', 'false');
      btn.addEventListener('click', () => {
        state.feature = (state.feature === f) ? '' : f;
        for (const c of chipsEl.children) {
          c.setAttribute('aria-pressed', String(c.textContent === state.feature));
        }
        render();
      });
      chipsEl.appendChild(btn);
    }

    function godboltUrl(code) {
      const clientState = {
        sessions: [{
          id: 1,
          language: 'c++',
          source: code,
          compilers: [{ id: 'g153', options: '-std=c++26 -O2 -Wall -Wextra -Wpedantic' }]
        }]
      };
      const bytes = new TextEncoder().encode(JSON.stringify(clientState));
      let bin = '';
      for (const b of bytes) bin += String.fromCharCode(b);
      return 'https://godbolt.org/clientstate/' + encodeURIComponent(btoa(bin));
    }

    function openItem(item, updateHash = true) {
      activeCode = item.code;
      activeName = item.name;
      dlgTitle.textContent = `${item.path} (${item.lines} lines)`;
      compileCmd.textContent = `g++ -std=c++26 -O2 -Wall -Wextra -Wpedantic ${item.path} -o ${item.name}`;
      codeBox.innerHTML = highlightCpp(item.code);
      ghLink.href = `https://github.com/maidis/coreutils-cpp/blob/main/${item.path}`;
      ceLink.href = godboltUrl(item.code);
      copyBtn.textContent = 'Copy Source';
      const list = currentFiltered.some(x => x.name === item.name) ? currentFiltered : DATA;
      const idx = list.findIndex(x => x.name === item.name);
      prevBtn.disabled = idx <= 0;
      nextBtn.disabled = idx < 0 || idx >= list.length - 1;
      if (updateHash && location.hash !== `#${item.name}`) {
        history.replaceState(null, '', `#${item.name}`);
      }
      if (!viewer.open) viewer.showModal();
    }

    function stepViewer(delta) {
      if (!viewer.open || !activeName) return;
      const list = currentFiltered.some(x => x.name === activeName) ? currentFiltered : DATA;
      const idx = list.findIndex(x => x.name === activeName);
      const next = idx + delta;
      if (next >= 0 && next < list.length) openItem(list[next]);
    }

    function render() {
      const q = state.q.trim().toLowerCase();
      const filtered = DATA.filter(item => {
        if (state.cat && item.category !== state.cat) return false;
        if (state.lvl && String(item.level) !== state.lvl) return false;
        if (state.feature && !item.features.includes(state.feature)) return false;
        if (q) {
          const hay = `${item.name} ${item.summary} ${item.showcase} ${item.category} ${item.features.join(' ')}`.toLowerCase();
          if (!hay.includes(q)) return false;
        }
        return true;
      });

      currentFiltered = filtered;
      shown.textContent = `Showing ${filtered.length} of ${DATA.length} utilities`;
      grid.innerHTML = '';

      for (const item of filtered) {
        const card = document.createElement('article');
        card.className = 'card';
        card.tabIndex = 0;
        card.setAttribute('role', 'button');
        card.setAttribute('aria-label', `Inspect ${item.name}`);

        const head = document.createElement('div');
        head.className = 'card-head';
        const h2 = document.createElement('h2');
        h2.textContent = item.name;
        const meta = document.createElement('span');
        meta.className = item.asserts > 0 ? 'badge badge-ok' : 'badge';
        meta.textContent = item.asserts > 0
          ? `L${item.level} · ${item.lines}L · ${item.asserts} static_assert`
          : `L${item.level} · ${item.lines} lines`;
        head.append(h2, meta);

        const p = document.createElement('p');
        p.textContent = item.summary || item.showcase;

        const tags = document.createElement('div');
        tags.className = 'card-tags';
        for (const t of item.features.slice(0, 6)) {
          const s = document.createElement('span');
          s.className = 'tag';
          s.textContent = t;
          tags.appendChild(s);
        }

        card.append(head, p, tags);
        card.addEventListener('click', () => openItem(item));
        card.addEventListener('keydown', e => {
          if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); openItem(item); }
        });
        grid.appendChild(card);
      }
    }

    qEl.addEventListener('input', e => { state.q = e.target.value; render(); });
    catEl.addEventListener('change', e => { state.cat = e.target.value; render(); });
    lvlEl.addEventListener('change', e => { state.lvl = e.target.value; render(); });
    document.getElementById('reset').addEventListener('click', () => {
      state.q = state.cat = state.lvl = state.feature = '';
      qEl.value = catEl.value = lvlEl.value = '';
      for (const c of chipsEl.children) c.setAttribute('aria-pressed', 'false');
      render();
    });
    document.getElementById('close-btn').addEventListener('click', () => viewer.close());
    viewer.addEventListener('click', e => { if (e.target === viewer) viewer.close(); });
    viewer.addEventListener('close', () => {
      if (location.hash) history.replaceState(null, '', location.pathname + location.search);
    });
    copyBtn.addEventListener('click', async () => {
      try {
        await navigator.clipboard.writeText(activeCode);
        copyBtn.textContent = 'Copied!';
      } catch {
        copyBtn.textContent = 'Copy Failed';
      }
    });
    prevBtn.addEventListener('click', () => stepViewer(-1));
    nextBtn.addEventListener('click', () => stepViewer(1));
    document.addEventListener('keydown', e => {
      if (playground.open) {
        if (e.ctrlKey && e.key.toLowerCase() === 'c' && pgBusy) { e.preventDefault(); stopPgCommand(); }
        else if (e.ctrlKey && e.key.toLowerCase() === 'l') { e.preventDefault(); pgLog.innerHTML = ''; }
        return;
      }
      if (viewer.open) {
        if (e.key === 'ArrowLeft') { e.preventDefault(); stepViewer(-1); }
        else if (e.key === 'ArrowRight') { e.preventDefault(); stepViewer(1); }
        return;
      }
      if (e.key === '/' && document.activeElement !== qEl) {
        e.preventDefault();
        qEl.focus();
      }
    });

    // --- Interactive C++26 WebAssembly Playground Controller ---
    const playground = document.getElementById('playground');
    const pgStatus = document.getElementById('pg-status');
    const pgLog = document.getElementById('pg-log');
    const pgForm = document.getElementById('pg-form');
    const pgIn = document.getElementById('pg-in');
    const pgPrompt = document.getElementById('pg-prompt');
    const pgTree = document.getElementById('pg-tree');
    const pgPreview = document.getElementById('pg-preview');
    const pgStop = document.getElementById('pg-stop');
    const pgPresetsEl = document.getElementById('pg-presets');

    let pgWorker = null;
    let pgReady = false;
    let pgBusy = false;
    let pgSnapshot = null;
    let pgCwd = '/home/demo';
    let pgTreeData = [];
    let pgHistory = [];
    let pgHistIdx = -1;
    let pgReqId = 0;
    let pgPendingCmd = null;

    for (const [label, cmd] of PG_PRESETS) {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'chip';
      b.textContent = label;
      b.title = cmd;
      b.addEventListener('click', () => runPgCommand(cmd));
      pgPresetsEl.appendChild(b);
    }

    function setPgStatus(text, cls = '') {
      pgStatus.textContent = text;
      pgStatus.className = 'pg-status' + (cls ? ' ' + cls : '');
    }

    function formatPrompt(cwd) {
      const pretty = cwd === '/home/demo' ? '~' : cwd.startsWith('/home/demo/') ? '~/' + cwd.slice(11) : cwd;
      return `demo@cpp26:${pretty}$`;
    }

    function appendPgNote(text, isErr = false) {
      const div = document.createElement('div');
      div.className = 'pg-entry ' + (isErr ? 'pg-err' : 'pg-note');
      div.textContent = text;
      pgLog.appendChild(div);
      pgLog.scrollTop = pgLog.scrollHeight;
    }

    function renderTree(nodes, depth = 0) {
      const frag = document.createDocumentFragment();
      for (const n of nodes) {
        const row = document.createElement('div');
        row.className = 'pg-node ' + n.type;
        row.style.paddingLeft = (0.4 + depth * 0.9) + 'rem';
        const left = document.createElement('span');
        left.textContent = n.type === 'dir' ? `${n.name}/` : n.type === 'link' ? `${n.name} → ${n.target}` : n.name;
        const right = document.createElement('span');
        right.className = 'pg-node-sz';
        right.textContent = n.type === 'file' ? `${n.size}B` : '';
        row.append(left, right);
        if (n.type === 'file') {
          row.title = `Inspect ${n.rel}`;
          row.addEventListener('click', () => {
            if (pgWorker && pgReady) pgWorker.postMessage({ type: 'readFile', path: n.path });
          });
        }
        frag.appendChild(row);
        if (n.children && n.children.length) frag.appendChild(renderTree(n.children, depth + 1));
      }
      return frag;
    }

    function updateFsView(cwd, tree, snap) {
      pgCwd = cwd || '/home/demo';
      pgPrompt.textContent = formatPrompt(pgCwd);
      pgTreeData = tree || [];
      if (snap) pgSnapshot = snap;
      pgTree.innerHTML = '';
      pgTree.appendChild(renderTree(pgTreeData));
    }

    function spawnPgWorker(restoreSnap = null) {
      if (pgWorker) pgWorker.terminate();
      pgReady = false;
      pgBusy = false;
      pgStop.disabled = true;
      setPgStatus('Loading coreutils.wasm...', 'busy');
      try {
        pgWorker = new Worker('playground_worker.js');
      } catch (err) {
        setPgStatus('Wasm unavailable', '');
        appendPgNote(`Could not start Web Worker (${err.message}). Serve over HTTP(S) or visit https://maidis.github.io/coreutils-cpp/.`, true);
        return;
      }

      pgWorker.onmessage = (ev) => {
        const msg = ev.data || {};
        if (msg.type === 'ready') {
          pgReady = true;
          setPgStatus(`Ready · 66 C++26 binaries (${msg.loadMs}ms)`, 'ok');
          updateFsView(msg.cwd, msg.tree, msg.snapshot);
          if (!pgLog.children.length) {
            appendPgNote('Real ISO C++26 coreutils.wasm loaded on in-memory MEMFS (/home/demo). Type "help" or click any preset above.');
          }
          if (pgPendingCmd) {
            const c = pgPendingCmd;
            pgPendingCmd = null;
            runPgCommand(c);
          }
          return;
        }
        if (msg.type === 'result') {
          pgBusy = false;
          pgStop.disabled = true;
          setPgStatus('Ready · 66 C++26 binaries', 'ok');
          updateFsView(msg.cwd, msg.tree, msg.snapshot);
          if (msg.clear) {
            pgLog.innerHTML = '';
            return;
          }
          const entry = pgLog.querySelector(`[data-req="${msg.id}"]`);
          if (entry) {
            const meta = entry.querySelector('.pg-cmd-meta');
            if (meta) meta.textContent = `exit ${msg.rc} · ${msg.elapsedMs} ms`;
            if (msg.stdout) {
              const outEl = document.createElement('div');
              outEl.className = 'pg-out';
              outEl.textContent = msg.stdout;
              entry.appendChild(outEl);
            }
            if (msg.stderr) {
              const errEl = document.createElement('div');
              errEl.className = 'pg-err';
              errEl.textContent = msg.stderr;
              entry.appendChild(errEl);
            }
            if (msg.truncated) {
              const note = document.createElement('div');
              note.className = 'pg-note';
              note.textContent = '[output capped cleanly by virtual stdout device]';
              entry.appendChild(note);
            }
          }
          pgLog.scrollTop = pgLog.scrollHeight;
          return;
        }
        if (msg.type === 'fileContent') {
          pgPreview.innerHTML = '';
          const title = document.createElement('div');
          title.className = 'pg-preview-title';
          title.textContent = `${msg.path} (${msg.size} bytes${msg.isBinary ? ', hex preview' : ''})`;
          const pre = document.createElement('div');
          pre.textContent = msg.preview || '(empty file)';
          pgPreview.append(title, pre);
          return;
        }
        if (msg.type === 'resetDone') {
          updateFsView(msg.cwd, msg.tree, msg.snapshot);
          pgPreview.innerHTML = '<div class="pg-preview-title">Sandbox reset to initial /home/demo files</div>';
          appendPgNote('Virtual filesystem reset.');
          return;
        }
        if (msg.type === 'error') {
          pgBusy = false;
          pgStop.disabled = true;
          setPgStatus('Wasm error', '');
          appendPgNote(`Playground error: ${msg.message}\n(If running locally without Wasm built, run: python3 docs/wasm/build_wasm.py --out _site)`, true);
        }
      };

      pgWorker.onerror = (err) => {
        pgBusy = false;
        pgStop.disabled = true;
        setPgStatus('Wasm unavailable', '');
        appendPgNote(`Worker load failed: ${err.message || 'coreutils.wasm not found'}. On GitHub Pages it builds automatically via Emscripten.`, true);
      };

      pgWorker.postMessage({ type: 'init', snapshot: restoreSnap });
    }

    function runPgCommand(cmd) {
      const trimmed = (cmd || '').trim();
      if (!trimmed) return;
      if (!pgWorker) {
        pgPendingCmd = trimmed;
        spawnPgWorker(pgSnapshot);
        return;
      }
      if (!pgReady) {
        pgPendingCmd = trimmed;
        return;
      }
      if (pgBusy) return;

      if (pgHistory[pgHistory.length - 1] !== trimmed) pgHistory.push(trimmed);
      pgHistIdx = pgHistory.length;

      const id = ++pgReqId;
      const entry = document.createElement('div');
      entry.className = 'pg-entry';
      entry.dataset.req = String(id);

      const header = document.createElement('div');
      header.className = 'pg-cmd-line';
      header.textContent = `${formatPrompt(pgCwd)} ${trimmed}`;
      const meta = document.createElement('span');
      meta.className = 'pg-cmd-meta';
      meta.textContent = 'running...';
      header.appendChild(meta);
      entry.appendChild(header);
      pgLog.appendChild(entry);
      pgLog.scrollTop = pgLog.scrollHeight;

      pgBusy = true;
      pgStop.disabled = false;
      setPgStatus('Running C++26 Wasm...', 'busy');
      pgWorker.postMessage({ type: 'exec', id, command: trimmed });
    }

    function stopPgCommand() {
      if (!pgBusy) return;
      appendPgNote('^C — terminated worker and restored virtual filesystem.');
      spawnPgWorker(pgSnapshot);
    }

    function openPlayground(initialCmd = null) {
      if (viewer.open) viewer.close();
      if (!playground.open) playground.showModal();
      if (!pgWorker) spawnPgWorker(pgSnapshot);
      if (initialCmd) {
        pgIn.value = '';
        runPgCommand(initialCmd);
      }
      setTimeout(() => pgIn.focus(), 30);
    }

    document.getElementById('open-pg-btn').addEventListener('click', () => openPlayground(null));
    document.getElementById('try-pg-btn').addEventListener('click', () => {
      const name = activeName || 'ls';
      openPlayground(PG_EXAMPLES[name] || `${name} --help`);
    });
    document.getElementById('pg-close').addEventListener('click', () => playground.close());
    playground.addEventListener('click', e => { if (e.target === playground) playground.close(); });
    pgStop.addEventListener('click', stopPgCommand);
    document.getElementById('pg-clear').addEventListener('click', () => { pgLog.innerHTML = ''; pgIn.focus(); });
    document.getElementById('pg-reset-fs').addEventListener('click', () => {
      if (pgWorker && pgReady && !pgBusy) pgWorker.postMessage({ type: 'reset' });
      else spawnPgWorker(null);
      pgIn.focus();
    });

    pgForm.addEventListener('submit', e => {
      e.preventDefault();
      const cmd = pgIn.value;
      pgIn.value = '';
      runPgCommand(cmd);
    });

    pgIn.addEventListener('keydown', e => {
      if (e.key === 'ArrowUp') {
        if (!pgHistory.length) return;
        e.preventDefault();
        pgHistIdx = Math.max(0, pgHistIdx - 1);
        pgIn.value = pgHistory[pgHistIdx] || '';
      } else if (e.key === 'ArrowDown') {
        if (!pgHistory.length) return;
        e.preventDefault();
        pgHistIdx = Math.min(pgHistory.length, pgHistIdx + 1);
        pgIn.value = pgHistory[pgHistIdx] || '';
      } else if (e.key === 'Tab') {
        e.preventDefault();
        const val = pgIn.value;
        const parts = val.split(/\s+/);
        const last = parts[parts.length - 1] || '';
        const candidates = parts.length <= 1
          ? [...DATA.map(d => d.name), 'cd', 'clear', 'help', 'reset', 'tree', 'which']
          : (function flatten(nodes) {
              const out = [];
              for (const n of nodes) {
                out.push(n.type === 'dir' ? n.rel + '/' : n.rel);
                if (n.children) out.push(...flatten(n.children));
              }
              return out;
            })(pgTreeData);
        const matches = candidates.filter(c => c.startsWith(last));
        if (matches.length === 1) {
          parts[parts.length - 1] = matches[0];
          pgIn.value = parts.join(' ');
        } else if (matches.length > 1) {
          appendPgNote(matches.slice(0, 20).join('  '));
        }
      }
    });

    function openFromHash() {
      const target = decodeURIComponent(location.hash.replace(/^#/, ''));
      if (!target) return;
      const found = DATA.find(item => item.name === target);
      if (found) openItem(found, false);
    }
    window.addEventListener('hashchange', openFromHash);

    render();
    openFromHash();
  </script>
</body>
</html>
"""


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", type=Path, default=Path(__file__).resolve().parent.parent)
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()

    items = scan_utilities(args.repo)
    total_lines = sum(i["lines"] for i in items)
    total_asserts = sum(i["asserts"] for i in items)
    avg_lines = round(total_lines / len(items)) if items else 0

    safe_json = json.dumps(items, ensure_ascii=False).replace("</", "<\\/")
    page = (
        HTML_TEMPLATE
        .replace("__COUNT__", str(len(items)))
        .replace("__LINES__", f"{total_lines:,}")
        .replace("__AVG__", str(avg_lines))
        .replace("__ASSERTS__", str(total_asserts))
        .replace("__JSON_DATA__", safe_json)
    )

    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "index.html").write_text(page, encoding="utf-8")
    (args.out / ".nojekyll").write_text("", encoding="utf-8")
    social_src = args.repo / "docs" / "assets" / "social-preview.png"
    if social_src.exists():
        (args.out / "social-preview.png").write_bytes(social_src.read_bytes())
    worker_src = args.repo / "docs" / "wasm" / "playground_worker.js"
    if worker_src.exists():
        (args.out / "playground_worker.js").write_bytes(worker_src.read_bytes())
    print(f"Generated interactive C++26 book at {args.out / 'index.html'} ({len(items)} utilities, {total_asserts} static_asserts)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
