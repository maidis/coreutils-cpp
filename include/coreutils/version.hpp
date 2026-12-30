#pragma once

#include <cstdlib>
#include <print>
#include <string_view>

namespace coreutils {

inline constexpr std::string_view kPackageName = "coreutils-cpp";
inline constexpr std::string_view kPackageVersion = "2.0.0";
inline constexpr std::string_view kCppStandard = "C++26";

/// Standard exit codes following GNU Coreutils conventions.
namespace exit_code {
inline constexpr int kSuccess = 0;
inline constexpr int kFailure = 1;
inline constexpr int kMisuse = 2;       // Syntax / CLI usage error (e.g., expr, ls)
inline constexpr int kCannotInvoke = 126;
inline constexpr int kNotFound = 127;
inline constexpr int kTimeout = 124;
inline constexpr int kInternalError = 125;
} // namespace exit_code

/// Print GNU-style --version output to stdout.
inline void print_version(std::string_view utility_name) {
    std::println("{} ({}) {}", utility_name, kPackageName, kPackageVersion);
    std::println("License BSL-1.0: Boost Software License 1.0 <https://www.boost.org/LICENSE_1_0.txt>.");
    std::println("Written in Modern {} for Windows, Linux, and macOS.", kCppStandard);
}

/// Print a GNU-style error diagnostic to stderr.
template <typename... Args>
inline void error_msg(std::string_view program, std::format_string<Args...> fmt, Args&&... args) {
    std::print(stderr, "{}: ", program);
    std::println(stderr, fmt, std::forward<Args>(args)...);
}

/// Print the standard GNU "Try '<prog> --help' for more information." hint to stderr.
inline void print_try_help(std::string_view program) {
    std::println(stderr, "Try '{} --help' for more information.", program);
}

} // namespace coreutils
