// ============================================================================
// tee - read from standard input and write to standard output and files
// ============================================================================
//
// Utility overview:
//   Copies standard input simultaneously to standard output and any number of
//   specified output files. Supports append mode (-a), ignoring SIGINT (-i),
//   pipe error handling (-p and --output-error), and '-' as an explicit
//   additional stdout target.
//
// Key C++26 concepts & design:
//   - Raw unbuffered reads up to 64 KiB (coreutils::io::kBufferSize) via POSIX
//     read() / Win32 _read() so interactive pipelines flush immediately with
//     zero buffering latency while bulk transfers run at full throughput.
//   - SIGPIPE suppression on POSIX so broken pipes are diagnosed cleanly and
//     remaining live outputs continue receiving data.
//   - RAII coreutils::io::UniqueFile output handles with per-sink error state.
// ============================================================================

#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <expected>
#include <format>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

enum OptId {
    kOptHelp = 256,
    kOptVersion,
    kOptOutputError,
};

constexpr std::array<coreutils::args::OptionSpec, 6> kOptionSpecs = {{
    {'a', "append",            coreutils::args::ArgRequirement::None,     'a'},
    {'i', "ignore-interrupts", coreutils::args::ArgRequirement::None,     'i'},
    {'p', "",                  coreutils::args::ArgRequirement::None,     'p'},
    {'\0', "output-error",     coreutils::args::ArgRequirement::Optional, kOptOutputError},
    {'\0', "help",             coreutils::args::ArgRequirement::None,     kOptHelp},
    {'\0', "version",          coreutils::args::ArgRequirement::None,     kOptVersion},
}};

void print_help(std::string_view prog) {
    std::println("Usage: {} [OPTION]... [FILE]...", prog);
    std::println("Copy standard input to each FILE, and also to standard output.");
    std::println("");
    std::println("  -a, --append              append to the given FILEs, do not overwrite");
    std::println("  -i, --ignore-interrupts   ignore interrupt signals");
    std::println("  -p                        diagnose errors writing to non pipes");
    std::println("      --output-error[=MODE] set behavior on write error:");
    std::println("                              'warn', 'warn-nopipe', 'exit', 'exit-nopipe'");
    std::println("      --help                display this help and exit");
    std::println("      --version             output version information and exit");
}

enum class OutputErrorMode {
    Default,
    Warn,
    WarnNoPipe,
    Exit,
    ExitNoPipe,
};

struct OutputSink {
    std::string name;
    coreutils::io::UniqueFile file;
    bool alive = true;
};

std::expected<OutputErrorMode, std::string> parse_error_mode(std::string_view s) {
    if (s == "warn") return OutputErrorMode::Warn;
    if (s == "warn-nopipe") return OutputErrorMode::WarnNoPipe;
    if (s == "exit") return OutputErrorMode::Exit;
    if (s == "exit-nopipe") return OutputErrorMode::ExitNoPipe;
    return std::unexpected(std::format("invalid argument '{}' for '--output-error'", s));
}

std::ptrdiff_t read_stdin_chunk(std::byte* buf, std::size_t max_len) noexcept {
#if defined(_WIN32)
    return static_cast<std::ptrdiff_t>(_read(0, buf, static_cast<unsigned int>(max_len)));
#else
    for (;;) {
        const ssize_t n = ::read(STDIN_FILENO, buf, max_len);
        if (n < 0 && errno == EINTR) continue;
        return static_cast<std::ptrdiff_t>(n);
    }
#endif
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(true, true);
    const std::string prog = coreutils::args::program_name(argc, argv, "tee");

    auto parsed = coreutils::args::parse(argc, argv, kOptionSpecs);
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kFailure;
    }

    if (parsed->has_id(kOptHelp)) {
        print_help(prog);
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(kOptVersion)) {
        coreutils::print_version("tee");
        return coreutils::exit_code::kSuccess;
    }

    bool append = false;
    bool ignore_interrupts = false;
    OutputErrorMode err_mode = OutputErrorMode::Default;

    for (const auto& opt : parsed->options) {
        switch (opt.id) {
            case 'a': append = true; break;
            case 'i': ignore_interrupts = true; break;
            case 'p': err_mode = OutputErrorMode::WarnNoPipe; break;
            case kOptOutputError:
                if (!opt.value) {
                    err_mode = OutputErrorMode::Warn;
                } else {
                    auto m = parse_error_mode(*opt.value);
                    if (!m) {
                        coreutils::error_msg(prog, "{}", m.error());
                        coreutils::print_try_help(prog);
                        return coreutils::exit_code::kFailure;
                    }
                    err_mode = *m;
                }
                break;
            default: break;
        }
    }

    if (ignore_interrupts) {
        std::signal(SIGINT, SIG_IGN);
    }
#if defined(SIGPIPE)
    if (err_mode != OutputErrorMode::Default) {
        std::signal(SIGPIPE, SIG_IGN);
    }
#endif

    int exit_status = coreutils::exit_code::kSuccess;
    std::vector<OutputSink> sinks;
    sinks.reserve(1 + parsed->operands.size());

    // First sink is always standard output.
    sinks.push_back(OutputSink{
        .name = "standard output",
        .file = coreutils::io::UniqueFile(stdout, coreutils::io::FileCloser{false}),
        .alive = true,
    });

    for (const auto& operand : parsed->operands) {
        if (operand == "-") {
            sinks.push_back(OutputSink{
                .name = "standard output",
                .file = coreutils::io::UniqueFile(stdout, coreutils::io::FileCloser{false}),
                .alive = true,
            });
            continue;
        }
        auto fp = coreutils::io::open_output(operand, true, append);
        if (!fp) {
            coreutils::error_msg(prog, "{}: {}", operand, fp.error());
            exit_status = coreutils::exit_code::kFailure;
            continue;
        }
        sinks.push_back(OutputSink{
            .name = operand,
            .file = std::move(*fp),
            .alive = true,
        });
    }

    std::size_t live_sinks = sinks.size();
    std::array<std::byte, coreutils::io::kBufferSize> buf{};

    while (live_sinks > 0) {
        const std::ptrdiff_t n = read_stdin_chunk(buf.data(), buf.size());
        if (n < 0) {
            coreutils::error_msg(prog, "standard input: {}", coreutils::io::errno_message(errno));
            exit_status = coreutils::exit_code::kFailure;
            break;
        }
        if (n == 0) break; // EOF

        const std::span<const std::byte> chunk(buf.data(), static_cast<std::size_t>(n));
        bool abort_early = false;

        for (auto& sink : sinks) {
            if (!sink.alive) continue;

            errno = 0;
            const std::size_t written = std::fwrite(chunk.data(), 1, chunk.size(), sink.file.get());
            const bool flush_ok = (written == chunk.size()) && (std::fflush(sink.file.get()) == 0);
            if (!flush_ok) {
                const int err = errno;
                const bool is_pipe_err = (err == EPIPE);
                const bool suppress_pipe =
                    is_pipe_err && (err_mode == OutputErrorMode::WarnNoPipe ||
                                    err_mode == OutputErrorMode::ExitNoPipe);

                if (!suppress_pipe) {
                    coreutils::error_msg(prog, "{}: {}", sink.name,
                                         err ? coreutils::io::errno_message(err) : "write error");
                    exit_status = coreutils::exit_code::kFailure;
                }

                sink.alive = false;
                sink.file.reset();
                --live_sinks;

                if (!suppress_pipe &&
                    (err_mode == OutputErrorMode::Exit || err_mode == OutputErrorMode::ExitNoPipe)) {
                    abort_early = true;
                    break;
                }
            }
        }

        if (abort_early) break;
    }

    // Explicitly close remaining files and verify no delayed flush errors occurred.
    for (auto& sink : sinks) {
        if (!sink.alive || !sink.file) continue;
        if (sink.file.get() == stdout) {
            if (std::fflush(stdout) != 0) {
                coreutils::error_msg(prog, "standard output: {}", coreutils::io::errno_message(errno));
                exit_status = coreutils::exit_code::kFailure;
            }
        } else {
            std::FILE* raw = sink.file.release();
            if (std::fclose(raw) != 0) {
                coreutils::error_msg(prog, "{}: {}", sink.name, coreutils::io::errno_message(errno));
                exit_status = coreutils::exit_code::kFailure;
            }
        }
    }

    return exit_status;
}
