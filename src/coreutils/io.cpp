#include "coreutils/io.hpp"

#include <cerrno>
#include <cstring>
#include <format>
#include <iostream>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

namespace coreutils::io {

void set_binary_mode(std::FILE* stream) noexcept {
#if defined(_WIN32)
    if (stream) {
        _setmode(_fileno(stream), _O_BINARY);
    }
#else
    (void)stream;
#endif
}

void init_stdio(bool binary_stdin, bool binary_stdout) noexcept {
    std::ios_base::sync_with_stdio(false);
    std::cin.tie(nullptr);
    if (binary_stdin) set_binary_mode(stdin);
    if (binary_stdout) set_binary_mode(stdout);
}

std::string errno_message(int err_num) {
    char buf[256]{};
#if defined(_WIN32)
    if (strerror_s(buf, sizeof(buf), err_num) == 0) {
        return std::string(buf);
    }
    return std::format("error {}", err_num);
#elif defined(__GLIBC__) && defined(_GNU_SOURCE)
    const char* msg = strerror_r(err_num, buf, sizeof(buf));
    return msg ? std::string(msg) : std::format("error {}", err_num);
#else
    if (strerror_r(err_num, buf, sizeof(buf)) == 0) {
        return std::string(buf);
    }
    return std::format("error {}", err_num);
#endif
}

std::expected<UniqueFile, std::string> open_input(std::string_view path, bool binary) {
    if (path == "-") {
        if (binary) set_binary_mode(stdin);
        return UniqueFile(stdin, FileCloser{false});
    }
    std::string p(path);
    std::FILE* fp = std::fopen(p.c_str(), binary ? "rb" : "r");
    if (!fp) {
        return std::unexpected(std::format("{}: {}", path, errno_message(errno)));
    }
    return UniqueFile(fp, FileCloser{true});
}

std::expected<UniqueFile, std::string> open_output(std::string_view path, bool binary, bool append) {
    if (path == "-") {
        if (binary) set_binary_mode(stdout);
        return UniqueFile(stdout, FileCloser{false});
    }
    std::string p(path);
    const char* mode = append ? (binary ? "ab" : "a") : (binary ? "wb" : "w");
    std::FILE* fp = std::fopen(p.c_str(), mode);
    if (!fp) {
        return std::unexpected(std::format("{}: {}", path, errno_message(errno)));
    }
    return UniqueFile(fp, FileCloser{true});
}

std::expected<std::string, std::string> read_all(std::FILE* fp) {
    std::string out;
    char buf[kBufferSize];
    while (true) {
        const std::size_t n = std::fread(buf, 1, sizeof(buf), fp);
        if (n > 0) {
            out.append(buf, n);
        }
        if (n < sizeof(buf)) {
            if (std::ferror(fp)) {
                return std::unexpected(errno_message(errno));
            }
            break;
        }
    }
    return out;
}

std::expected<std::string, std::string> read_all_file(std::string_view path, bool binary) {
    auto fp = open_input(path, binary);
    if (!fp) return std::unexpected(fp.error());
    return read_all(fp->get());
}

std::expected<void, std::string> write_all(std::FILE* fp, std::span<const std::byte> data) {
    std::size_t offset = 0;
    while (offset < data.size()) {
        const std::size_t written = std::fwrite(data.data() + offset, 1, data.size() - offset, fp);
        if (written == 0) {
            return std::unexpected(errno_message(errno));
        }
        offset += written;
    }
    return {};
}

std::expected<bool, std::string> read_record(std::FILE* fp, std::string& out, char delim) {
    out.clear();
    const unsigned char target = static_cast<unsigned char>(delim);
    while (true) {
        const int ch = std::fgetc(fp);
        if (ch == EOF) {
            if (std::ferror(fp)) {
                return std::unexpected(errno_message(errno));
            }
            return !out.empty();
        }
        out.push_back(static_cast<char>(ch));
        if (static_cast<unsigned char>(ch) == target) {
            return true;
        }
    }
}

bool is_directory_path(const std::filesystem::path& p) noexcept {
    std::error_code ec;
    return std::filesystem::is_directory(p, ec);
}

} // namespace coreutils::io
