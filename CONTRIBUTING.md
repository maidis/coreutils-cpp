# Contributing to `coreutils-cpp`

`coreutils-cpp` is a **textbook showcase of Modern C++26 and the C++ Standard Library (`std`)**, not a drop-in GNU clone. Every contribution must protect the repository's core educational values: clarity, standard purity, and zero boilerplate.

---

## The Five Rules (Enforced in CI)

1. **100% Pure ISO C++26 Standard Library:**
   * **Zero `#if` / `#ifdef` / `#ifndef` / `#pragma`** anywhere in `*/*.cpp`.
   * **Zero OS headers** (`<unistd.h>`, `<windows.h>`, `<sys/*>`, `<fcntl.h>`, `<termios.h>`, `<dirent.h>`, etc.).
   * **Zero external libraries** (no Boost, OpenSSL, PCRE2, or third-party headers).
   * **Zero `reinterpret_cast`** (use `std::as_bytes`, `std::bit_cast`, or typed buffers).
2. **One Utility = One Self-Contained `.cpp` File:**
   * Every tool lives in `<name>/<name>.cpp` and must compile directly without CMake:
     ```bash
     g++ -std=c++26 -O2 -Wall -Wextra -Wpedantic -Werror <name>/<name>.cpp -o <name>
     ```
   * No shared `include/` or `src/` helper libraries — readers should be able to open a single file and understand everything top-to-bottom.
3. **Textbook Size & Clarity:**
   * Aim for **15–250 lines** per utility.
   * Prefer clear standard algorithms (`std::ranges`, `std::expected`, `std::chrono`, `std::filesystem`, `<bit>`, `std::print`, `std::format`, `std::from_chars`) over hand-rolled C loops.
   * Use `constexpr` + `static_assert` self-tests whenever a utility contains a pure algorithmic core (parsers, encoders, checksums, hashes, math, path logic).
4. **Zero Compiler Warnings & Zero Sanitizer Findings:**
   * Must compile warning-free under GCC 15 (`-Wall -Wextra -Wpedantic -Werror`), Apple Clang (`-Wall -Wextra -Wpedantic`), and MSVC (`/std:c++latest /W4`).
   * Must pass all checks under AddressSanitizer + UndefinedBehaviorSanitizer (`ASan + UBSan`).
5. **Style & Tests:**
   * Follow [.clang-format](.clang-format) (LLVM base, 4-space indent, 120-column limit, C++26).
   * Add isolated tests in [tests/test_runner.py](tests/test_runner.py) running strictly inside `tempfile.TemporaryDirectory()` (never touch real user/system files!).

---

## What Belongs Here (and What Doesn't)

* **Great PRs:**
  * Making an existing implementation cleaner, shorter, or more idiomatic C++26 (e.g., monadic `std::expected`, `constexpr` + `static_assert`, better `std::ranges` usage).
  * Fixing bugs or subtle edge cases (empty inputs, missing trailing newline, Windows CRLF/path handling, `--` option terminator).
  * Adding a new utility **only** if it can be expressed cleanly in pure Standard C++26 (zero `#ifdef`, zero OS headers) and teaches a distinct algorithm or `std` capability.
* **Not accepted:**
  * Re-introducing `#ifdef _WIN32` / `#ifdef __linux__` or POSIX/Win32 syscall wrappers.
  * Adding obscure GNU-only flags that bloat a concise textbook file into 1,000+ lines.
  * Adding third-party dependencies.

---

## Local Verification Checklist

```bash
# 1. Purity check (must print nothing and exit 0)
! grep -rnE '^\s*#\s*(if|ifdef|ifndef|elif|pragma)\b' */*.cpp
! grep -rnE '#\s*include\s*[<"](unistd|windows|win32|sys/|fcntl|termios|dirent|pwd|grp|pthread|dlfcn|boost/)' */*.cpp
! grep -rnE '\breinterpret_cast\s*<' */*.cpp

# 2. Build & run test suite
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure -V
```
