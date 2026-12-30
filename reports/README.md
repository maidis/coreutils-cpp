# GNU Coreutils Differential Reports

This directory stores automated cross-platform compatibility reports comparing **coreutils-cpp** against real **GNU Coreutils** (`exit code`, `stdout`, `stderr`, and post-execution filesystem state) across all **90 utilities**:

* `gnu-diff-linux.md` — Linux (`ubuntu-24.04`, GCC C++26 vs native GNU Coreutils)
* `gnu-diff-macos.md` — macOS (`macos-15`, Apple Clang C++26 vs Homebrew GNU Coreutils)
* `gnu-diff-windows.md` — Windows (`windows-2025`, MSVC C++26 vs Git for Windows / MSYS2 GNU Coreutils)

These three files are updated automatically by the GitHub Actions workflow (`.github/workflows/ci.yml`) on every push to `main` (and via manual `workflow_dispatch`), and are also attached as downloadable CI artifacts on pull requests.

## Running Locally

```bash
# Linux (native /usr/bin)
python3 tests/gnu_diff_runner.py --bin-dir build/bin --os-name linux --report reports/gnu-diff-linux.md

# macOS (after `brew install coreutils`)
python3 tests/gnu_diff_runner.py --bin-dir build/bin --os-name macos --report reports/gnu-diff-macos.md

# Windows (with Git for Windows / MSYS2)
python tests/gnu_diff_runner.py --bin-dir build/bin/Release --os-name windows --report reports/gnu-diff-windows.md
```
