// libstdbuf — POSIX preload shared library used by `stdbuf` to adjust stdio
// buffering of child executables before main() runs.
//
// Reads _STDBUF_I, _STDBUF_O, and _STDBUF_E from the process environment:
//   "0" -> unbuffered (_IONBF)
//   "L" -> line-buffered (_IOLBF)
//   N   -> fully buffered (_IOFBF) with N-byte buffer

#if !defined(_WIN32)

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

void apply_stream_mode(std::FILE* fp, const char* env_name) noexcept {
    const char* val = std::getenv(env_name);
    if (!val || !*val) return;

    if (std::strcmp(val, "0") == 0) {
        (void)std::setvbuf(fp, nullptr, _IONBF, 0);
        return;
    }
    if (std::strcmp(val, "L") == 0) {
        (void)std::setvbuf(fp, nullptr, _IOLBF, 0);
        return;
    }
    char* end = nullptr;
    const unsigned long long sz = std::strtoull(val, &end, 10);
    if (end && *end == '\0' && sz > 0) {
        // Clamp to a sane maximum allocation (64 MiB) to avoid OOM in constructor
        constexpr unsigned long long kMaxBuf = 64ULL * 1024ULL * 1024ULL;
        const std::size_t n = static_cast<std::size_t>(sz > kMaxBuf ? kMaxBuf : sz);
        char* buf = static_cast<char*>(std::malloc(n));
        if (buf) {
            if (std::setvbuf(fp, buf, _IOFBF, n) != 0) {
                std::free(buf);
            }
        }
    }
}

__attribute__((constructor))
void coreutils_stdbuf_init() noexcept {
    apply_stream_mode(stdin,  "_STDBUF_I");
    apply_stream_mode(stdout, "_STDBUF_O");
    apply_stream_mode(stderr, "_STDBUF_E");
}

} // namespace

#endif
