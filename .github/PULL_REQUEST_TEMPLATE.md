## Summary

<!-- Briefly describe what this PR fixes or improves. -->

## Pure C++26 Purity Checklist

Every PR must pass CI and satisfy all five rules in [CONTRIBUTING.md](CONTRIBUTING.md):

- [ ] **Zero `#if` / `#ifdef` / `#ifndef` / `#pragma`** in `*/*.cpp`
- [ ] **Zero OS headers** (`<unistd.h>`, `<windows.h>`, `<sys/*>`, etc.) and **zero external dependencies**
- [ ] **Zero `reinterpret_cast`** (use `std::as_bytes`, `std::bit_cast`, or typed buffers)
- [ ] **Single standalone `.cpp` file** compiling directly via `g++ -std=c++26 -O2 -Wall -Wextra -Wpedantic -Werror <util>/<util>.cpp`
- [ ] Isolated test(s) added/updated in `tests/test_runner.py` (strictly inside `TemporaryDirectory`)
