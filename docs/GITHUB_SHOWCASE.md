# GitHub Repository Showcase & Launch Kit

Everything ready to configure in GitHub Repository Settings (and share with the C++ / UNIX / Haiku communities).

---

## 1. GitHub Repository Settings Checklist

### About Sidebar (Repository Home → Gear Icon)
* **Description:**
  ```text
  66 standalone, single-file UNIX Core Utilities in pure ISO C++26 — 0 #ifdef, 0 OS headers, 0 external deps, 0 reinterpret_cast, 43 compile-time static_asserts.
  ```
* **Website:**
  ```text
  https://maidis.github.io/coreutils-cpp/
  ```
* **Topics (paste individually):**
  `cpp26`, `modern-cpp`, `coreutils`, `standard-library`, `constexpr`, `educational`, `unix`, `cli`, `zero-dependencies`, `haiku-os`

### Social Preview Image (`Settings → General → Social preview → Edit → Upload an image...`)
* Upload: [`docs/assets/social-preview.png`](assets/social-preview.png) *(exact 1280×640 PNG, 686 KB — also embedded automatically in the GitHub Pages book's `og:image` / `twitter:image` meta tags).*

### Features Enabled in Repository
* **Citation widget:** Automatically activated via [`CITATION.cff`](../CITATION.cff).
* **Structured Issue Forms & PR Purity Checklist:** Activated via [`.github/ISSUE_TEMPLATE/`](../.github/ISSUE_TEMPLATE/) and [`.github/PULL_REQUEST_TEMPLATE.md`](../.github/PULL_REQUEST_TEMPLATE.md).

---

## 2. Ready-to-Post Community Announcements

### Hacker News (`Show HN`)
* **Title:**
  `Show HN: 66 UNIX Coreutils in Pure Standard C++26 (0 #ifdef, 0 OS Headers, 0 Deps)`
* **URL:** `https://maidis.github.io/coreutils-cpp/` *(or link directly to the field report)*
* **First comment:**
  > Hi HN! I built `coreutils-cpp` as a textbook showcase of how far the ISO C++26 Standard Library alone can take you on classic UNIX utilities — with zero `#ifdef`, zero OS headers, zero external libraries, zero `reinterpret_cast`, and zero shared framework boilerplate.
  >
  > Every utility is a single standalone `.cpp` file (14–284 lines, average ~128 lines) that compiles directly (`g++ -std=c++26 -O2 sha256sum/sha256sum.cpp`) across Linux (GCC 15), macOS (Apple Clang), Windows (MSVC), and Haiku OS (`x86_64` GCC 15.3) from identical source.
  >
  > Highlights & honest trade-offs:
  > - 43 compile-time `static_assert` self-tests (CRC-32, MD5, SHA-256, BLAKE2b, Base64, Base32, Mersenne M61 primality, overflow-checked `expr`).
  > - 41 OS-dependent utilities (`env`, `kill`, `stty`, `chown`, `who`, etc.) are intentionally deferred with a WG21 proposal tracker (`P1750`, `P1275`, `SG16`, etc.).
  > - Real-world C++26 cross-stdlib splits we hit in CI (e.g., `P2497R0` missing in MSVC STL, `from_chars(double)` missing in Xcode 16.4 `libc++`, `std::runtime_format` pending in `libstdc++`, `std::inplace_vector` pending in `libc++`/MSVC).
  >
  > Full field report: https://github.com/maidis/coreutils-cpp/blob/main/docs/blog/pure-cpp26-coreutils-field-report.md
  > Legacy vs. Modern C++26 comparison: https://github.com/maidis/coreutils-cpp/blob/main/docs/blog/legacy-cpp-vs-modern-cpp26.md

### Reddit (`r/cpp`)
* **Title:**
  `Field report: I built 66 single-file UNIX Coreutils in pure Standard C++26 (0 #ifdef, 0 OS headers, 0 reinterpret_cast) — where std shines and where stdlibs still diverge`
* **Body:** Link the [Field Report](blog/pure-cpp26-coreutils-field-report.md), the [Legacy vs. Modern C++26 guide](blog/legacy-cpp-vs-modern-cpp26.md), and the [Interactive Book](https://maidis.github.io/coreutils-cpp/). Highlight the cross-stdlib C++26 convergence matrix (`libstdc++` vs `libc++` vs `MSVC STL`) and invite feedback on idioms.

### Haiku OS Forum (`discuss.haiku-os.org`)
* **Title:**
  `coreutils-cpp: 66 pure C++26 UNIX utilities cross-compiled for Haiku x86_64 with zero #ifdef`
* **Body:** Share that all 66 single-file utilities compile for Haiku `x86_64` via GCC 15.3 with zero platform conditionals, link the GitHub Release archive and `packaging/haiku/coreutils_cpp.recipe`, and invite HaikuPorts feedback.
