// stdbuf — run COMMAND with modified stdio buffering operations.
#include "coreutils/args.hpp"
#include "coreutils/io.hpp"
#include "coreutils/parse.hpp"
#include "coreutils/platform.hpp"
#include "coreutils/version.hpp"

#include <array>
#include <filesystem>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::optional<std::filesystem::path> find_libstdbuf(const char* argv0) {
#if defined(_WIN32)
    (void)argv0;
    return std::nullopt;
#else
#  if defined(__APPLE__)
    constexpr std::string_view kLibName = "libstdbuf.dylib";
#  else
    constexpr std::string_view kLibName = "libstdbuf.so";
#  endif
    std::error_code ec;
    std::vector<std::filesystem::path> candidates;
    if (argv0 && *argv0) {
        std::filesystem::path exe_dir = std::filesystem::weakly_canonical(argv0, ec).parent_path();
        if (!exe_dir.empty()) {
            candidates.push_back(exe_dir / kLibName);
            candidates.push_back(exe_dir / ".." / "lib" / "coreutils-cpp" / kLibName);
            candidates.push_back(exe_dir / ".." / "lib" / kLibName);
        }
    }
    for (const auto& c : candidates) {
        if (std::filesystem::is_regular_file(c, ec) && !ec) {
            return std::filesystem::weakly_canonical(c, ec);
        }
    }
    return std::nullopt;
#endif
}

std::expected<std::string, std::string> parse_buf_mode(std::string_view mode, bool allow_line) {
    if (mode == "0") return "0";
    if (mode == "L") {
        if (!allow_line) return std::unexpected("line buffering stdin is meaningless");
        return "L";
    }
    auto sz = coreutils::parse::parse_size(mode);
    if (!sz) return std::unexpected(std::format("invalid mode '{}'", mode));
    return std::to_string(*sz);
}

} // namespace

int main(int argc, char* argv[]) {
    coreutils::io::init_stdio(false, false);
    const std::string prog = coreutils::args::program_name(argc, argv, "stdbuf");

    constexpr std::array<coreutils::args::OptionSpec, 5> kOpts = {{
        {'i', "input",  coreutils::args::ArgRequirement::Required, 'i'},
        {'o', "output", coreutils::args::ArgRequirement::Required, 'o'},
        {'e', "error",  coreutils::args::ArgRequirement::Required, 'e'},
        {'\0', "help",  coreutils::args::ArgRequirement::None, 1000},
        {'\0', "version", coreutils::args::ArgRequirement::None, 1001},
    }};
    auto parsed = coreutils::args::parse(argc, argv, kOpts, {.stop_at_first_operand = true});
    if (!parsed) {
        coreutils::error_msg(prog, "{}", parsed.error());
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kInternalError;
    }
    if (parsed->has_id(1000)) {
        std::println("Usage: {} OPTION... COMMAND", prog);
        std::println("Run COMMAND, with modified buffering operations for its standard streams.\n");
        std::println("  -i, --input=MODE   adjust standard input stream buffering");
        std::println("  -o, --output=MODE  adjust standard output stream buffering");
        std::println("  -e, --error=MODE   adjust standard error stream buffering");
        std::println("      --help         display this help and exit");
        std::println("      --version      output version information and exit\n");
        std::println("MODE may be 'L' (line buffered), '0' (unbuffered), or a byte SIZE.");
        return coreutils::exit_code::kSuccess;
    }
    if (parsed->has_id(1001)) {
        coreutils::print_version("stdbuf");
        return coreutils::exit_code::kSuccess;
    }

    std::optional<std::string> in_mode, out_mode, err_mode;
    for (const auto& o : parsed->options) {
        if (o.id == 'i') {
            auto m = parse_buf_mode(*o.value, false);
            if (!m) { coreutils::error_msg(prog, "{}", m.error()); return coreutils::exit_code::kInternalError; }
            in_mode = *m;
        } else if (o.id == 'o') {
            auto m = parse_buf_mode(*o.value, true);
            if (!m) { coreutils::error_msg(prog, "{}", m.error()); return coreutils::exit_code::kInternalError; }
            out_mode = *m;
        } else if (o.id == 'e') {
            auto m = parse_buf_mode(*o.value, true);
            if (!m) { coreutils::error_msg(prog, "{}", m.error()); return coreutils::exit_code::kInternalError; }
            err_mode = *m;
        }
    }

    if (!in_mode && !out_mode && !err_mode) {
        coreutils::error_msg(prog, "you must specify a buffering mode option");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kInternalError;
    }
    if (parsed->operands.empty()) {
        coreutils::error_msg(prog, "missing operand");
        coreutils::print_try_help(prog);
        return coreutils::exit_code::kInternalError;
    }

    if (in_mode)  (void)coreutils::platform::set_env_var("_STDBUF_I", *in_mode);
    if (out_mode) (void)coreutils::platform::set_env_var("_STDBUF_O", *out_mode);
    if (err_mode) (void)coreutils::platform::set_env_var("_STDBUF_E", *err_mode);

#if !defined(_WIN32)
    // Avoid preloading non-ASan libstdbuf ahead of libasan.so in AddressSanitizer test builds
#  if defined(__SANITIZE_ADDRESS__)
    constexpr bool kUnderAsan = true;
#  elif defined(__has_feature)
#    if __has_feature(address_sanitizer)
    constexpr bool kUnderAsan = true;
#    else
    constexpr bool kUnderAsan = false;
#    endif
#  else
    constexpr bool kUnderAsan = false;
#  endif
    if (!kUnderAsan) {
        if (auto lib = find_libstdbuf(argc > 0 ? argv[0] : nullptr)) {
#  if defined(__APPLE__)
            constexpr std::string_view kPreloadVar = "DYLD_INSERT_LIBRARIES";
#  else
            constexpr std::string_view kPreloadVar = "LD_PRELOAD";
#  endif
            std::string val = lib->string();
            if (auto prev = coreutils::platform::get_env_var(kPreloadVar); prev && !prev->empty()) {
                val += ":";
                val += *prev;
            }
            (void)coreutils::platform::set_env_var(kPreloadVar, val);
        }
    }
#endif

    auto rc = coreutils::platform::exec_command(parsed->operands);
    if (!rc) {
        coreutils::error_msg(prog, "failed to run command {}", rc.error());
        return rc.error().find("No such file") != std::string::npos
            ? coreutils::exit_code::kNotFound
            : coreutils::exit_code::kCannotInvoke;
    }
    return *rc;
}
