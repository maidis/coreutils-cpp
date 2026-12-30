#pragma once

#include <cstddef>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <fstream>
#include <istream>
#include <memory>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace coreutils::io {

/// Recommended I/O buffer size (64 KiB) for high-throughput streaming utilities.
inline constexpr std::size_t kBufferSize = 64 * 1024;

/// Configure stdio for predictable cross-platform behavior (e.g., disable C/C++ sync when safe).
/// Call at the start of main() in every utility.
void init_stdio(bool binary_stdin = false, bool binary_stdout = false) noexcept;

/// Put stdin and/or stdout into binary mode on Windows (no-op on POSIX).
/// Essential for binary utilities (base64, cat, cksum, dd, md5sum, od, split, tr, etc.).
void set_binary_mode(std::FILE* stream) noexcept;

/// RAII wrapper around std::FILE* for fast, zero-overhead buffered C I/O.
struct FileCloser {
    bool should_close = true;
    void operator()(std::FILE* fp) const noexcept {
        if (fp && should_close) {
            std::fclose(fp);
        }
    }
};

using UniqueFile = std::unique_ptr<std::FILE, FileCloser>;

/// Open a file path for binary/text reading, or return stdin when path is "-".
[[nodiscard]] std::expected<UniqueFile, std::string>
open_input(std::string_view path, bool binary = true);

/// Open a file path for writing, or return stdout when path is "-".
[[nodiscard]] std::expected<UniqueFile, std::string>
open_output(std::string_view path, bool binary = true, bool append = false);

/// Read an entire FILE* stream into a byte buffer efficiently.
[[nodiscard]] std::expected<std::string, std::string>
read_all(std::FILE* fp);

/// Read an entire file path (or stdin if "-") into a string.
[[nodiscard]] std::expected<std::string, std::string>
read_all_file(std::string_view path, bool binary = true);

/// Write all bytes in `data` to `fp`, returning an error on short write / broken pipe.
[[nodiscard]] std::expected<void, std::string>
write_all(std::FILE* fp, std::span<const std::byte> data);

[[nodiscard]] inline std::expected<void, std::string>
write_all(std::FILE* fp, std::string_view data) {
    return write_all(fp, std::as_bytes(std::span{data.data(), data.size()}));
}

/// Read a single record delimited by `delim` (default '\n', or '\0' for -z).
/// Preserves the delimiter at the end of `out` if present in the input.
/// Returns true if any bytes were read, false on clean EOF.
[[nodiscard]] std::expected<bool, std::string>
read_record(std::FILE* fp, std::string& out, char delim = '\n');

/// Return a human-readable message for an errno value (thread-safe).
[[nodiscard]] std::string errno_message(int err_num);

/// Check if a path refers to a directory.
[[nodiscard]] bool is_directory_path(const std::filesystem::path& p) noexcept;

} // namespace coreutils::io
