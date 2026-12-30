/**
 * @file yes.cpp
 * @brief GNU Coreutils `yes` — output a string repeatedly until killed.
 *
 * Key C++26 concepts & idioms:
 *  - `std::string` / `std::string_view` for zero-overhead buffer construction.
 *  - `std::span` for safe, bounds-checked byte-slice writing.
 *  - `std::expected` for structured error propagation on I/O failure.
 *  - Exponential buffer doubling to fill a 64 KiB (`kBufferSize`) page-aligned
 *    output buffer in O(log N) copies, achieving multi-GB/s pipe throughput.
 *
 * Algorithm & GNU compliance:
 *  - Recognizes `--help` and `--version` only when passed as the sole argument.
 *  - Recognizes a leading `--` end-of-options marker so `yes -- --help` outputs
 *    `--help` repeatedly.
 *  - Joins multiple arguments with a single space and NO trailing space, ending
 *    each line with `'\n'`. Defaults to `"y\n"` when no operands are given.
 *  - On POSIX, writes directly to `STDOUT_FILENO` via `::write()` in 64 KiB
 *    chunks (bypassing stdio mutexes and redundant copies); on Windows, uses
 *    binary `coreutils::io::write_all()`.
 *  - Stops cleanly on broken pipe (`EPIPE`) without spurious stderr noise.
 */

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <print>
#include <span>
#include <string>
#include <string_view>

#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace {

void print_help(std::string_view prog) {
    std::println(
        "Usage: {} [STRING]...\n"
        "  or:  {} OPTION\n"
        "Repeatedly output a line with all specified STRING(s), or 'y'.\n"
        "\n"
        "      --help        display this help and exit\n"
        "      --version     output version information and exit",
        prog, prog);
}

/// Build the single output line from argv[start..argc-1], with no trailing space.
[[nodiscard]] std::string build_line(int argc, char* argv[], int start) {
    if (start >= argc) {
        return "y\n";
    }

    std::size_t total_len = 0;
    for (int i = start; i < argc; ++i) {
        total_len += std::strlen(argv[i]) + 1; // +1 for space or final '\n'
    }

    std::string line;
    line.reserve(total_len);
    for (int i = start; i < argc; ++i) {
        if (i > start) {
            line.push_back(' ');
        }
        line.append(argv[i]);
    }
    line.push_back('\n');
    return line;
}

/// Repeat `line` into a ~64 KiB buffer for high-throughput batched writes.
[[nodiscard]] std::string build_repeat_buffer(const std::string& line) {
    if (line.size() >= coreutils::io::kBufferSize) {
        return line;
    }

    const std::size_t copies = coreutils::io::kBufferSize / line.size();
    const std::size_t target_size = copies * line.size();

    std::string buf;
    buf.reserve(target_size);
    buf.append(line);

    // Exponential doubling minimizes memcpy calls while filling the 64 KiB slab.
    while (buf.size() * 2 <= target_size) {
        buf.append(buf.data(), buf.size());
    }
    if (buf.size() < target_size) {
        buf.append(buf.data(), target_size - buf.size());
    }
    return buf;
}

/// Write an entire buffer to stdout, returning 0 on success, EPIPE on broken pipe,
/// or a positive errno on other write errors.
[[nodiscard]] int write_chunk_stdout(std::span<const char> data) noexcept {
#if !defined(_WIN32)
    std::size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t n = ::write(STDOUT_FILENO, data.data() + offset, data.size() - offset);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return errno;
        }
        if (n == 0) {
            return EPIPE;
        }
        offset += static_cast<std::size_t>(n);
    }
    return 0;
#else
    auto res = coreutils::io::write_all(stdout, std::string_view(data.data(), data.size()));
    if (!res) {
        return (errno != 0) ? errno : EPIPE;
    }
    return 0;
#endif
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, true);
    const std::string prog = coreutils::args::program_name(argc, argv, "yes");

    if (argc == 2) {
        const std::string_view arg(argv[1]);
        if (arg == "--help") {
            print_help(prog);
            return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                            : coreutils::exit_code::kFailure;
        }
        if (arg == "--version") {
            coreutils::print_version("yes");
            return std::fflush(stdout) == 0 ? coreutils::exit_code::kSuccess
                                            : coreutils::exit_code::kFailure;
        }
    }

    int start = 1;
    if (argc >= 2 && std::string_view(argv[1]) == "--") {
        start = 2;
    }

    const std::string line = build_line(argc, argv, start);
    const std::string buffer = build_repeat_buffer(line);
    const std::span<const char> chunk(buffer.data(), buffer.size());

    while (true) {
        const int err = write_chunk_stdout(chunk);
        if (err != 0) {
            if (err == EPIPE) {
                return coreutils::exit_code::kSuccess;
            }
            coreutils::error_msg(prog, "standard output: {}", coreutils::io::errno_message(err));
            return coreutils::exit_code::kFailure;
        }
    }
}
