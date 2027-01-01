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


HTML_TEMPLATE = """<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>coreutils-cpp — Modern C++26 Standard Library Book</title>
  <meta name="description" content="Interactive textbook showcase of 66 standalone, single-file, zero-dependency ISO C++26 Core Utilities.">
  <style>
    :root {
      color-scheme: light dark;
      --bg: light-dark(#f8fafc, #0b1120);
      --surface: light-dark(#ffffff, #111827);
      --surface-alt: light-dark(#f1f5f9, #1e293b);
      --text: light-dark(#0f172a, #e2e8f0);
      --muted: light-dark(#475569, #94a3b8);
      --border: light-dark(#cbd5e1, #334155);
      --accent: light-dark(#2563eb, #60a5fa);
      --accent-soft: light-dark(#dbeafe, #1e3a8a);
      --ok: light-dark(#15803d, #4ade80);
      --radius: 12px;
      --mono: ui-monospace, SFMono-Regular, Menlo, Consolas, monospace;
      --sans: system-ui, -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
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
      padding: 1rem;
      border-radius: 8px;
      border: 1px solid var(--border);
      background: var(--bg);
      font-family: var(--mono);
      font-size: .82rem;
      line-height: 1.48;
      overflow-x: auto;
      tab-size: 4;
    }
    footer {
      border-top: 1px solid var(--border);
      padding: 1.5rem 1.25rem;
      color: var(--muted);
      font-size: .88rem;
      text-align: center;
    }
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
          <a class="btn btn-primary" href="https://github.com/maidis/coreutils-cpp">GitHub Repo</a>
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
    const chipsEl = document.getElementById('chips');
    const viewer = document.getElementById('viewer');
    const dlgTitle = document.getElementById('dlg-title');
    const compileCmd = document.getElementById('compile-cmd');
    const codeBox = document.getElementById('code-box');
    const ghLink = document.getElementById('gh-link');
    const ceLink = document.getElementById('ce-link');
    const copyBtn = document.getElementById('copy-btn');
    let activeCode = '';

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
          compilers: [{ id: 'g151', options: '-std=c++26 -O2 -Wall -Wextra -Wpedantic' }]
        }]
      };
      const bytes = new TextEncoder().encode(JSON.stringify(clientState));
      let bin = '';
      for (const b of bytes) bin += String.fromCharCode(b);
      return 'https://godbolt.org/clientstate/' + encodeURIComponent(btoa(bin));
    }

    function openItem(item) {
      activeCode = item.code;
      dlgTitle.textContent = `${item.path} (${item.lines} lines)`;
      compileCmd.textContent = `g++ -std=c++26 -O2 -Wall -Wextra -Wpedantic ${item.path} -o ${item.name}`;
      codeBox.textContent = item.code;
      ghLink.href = `https://github.com/maidis/coreutils-cpp/blob/main/${item.path}`;
      ceLink.href = godboltUrl(item.code);
      copyBtn.textContent = 'Copy Source';
      viewer.showModal();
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
    copyBtn.addEventListener('click', async () => {
      try {
        await navigator.clipboard.writeText(activeCode);
        copyBtn.textContent = 'Copied!';
      } catch {
        copyBtn.textContent = 'Copy Failed';
      }
    });
    document.addEventListener('keydown', e => {
      if (e.key === '/' && document.activeElement !== qEl && !viewer.open) {
        e.preventDefault();
        qEl.focus();
      }
    });

    render();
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
    print(f"Generated interactive C++26 book at {args.out / 'index.html'} ({len(items)} utilities, {total_asserts} static_asserts)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
