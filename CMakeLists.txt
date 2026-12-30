cmake_minimum_required(VERSION 3.25)

project(coreutils-cpp
    VERSION 2.1.0
    DESCRIPTION "GNU Core Utilities 9.x reimplemented in Modern C++26 for Windows, Linux, and macOS"
    LANGUAGES CXX
)

# ---------------------------------------------------------------------------
# C++26 standard configuration (portable across Clang, GCC, and MSVC)
# ---------------------------------------------------------------------------
if(MSVC)
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
else()
    set(CMAKE_CXX_STANDARD 26)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()
set(CMAKE_CXX_EXTENSIONS OFF)

option(COREUTILS_BUILD_TESTS "Build unit and integration test suite" ON)
option(COREUTILS_USE_BOOST "Use Boost.Multiprecision if found" ON)
option(COREUTILS_BUILD_STANDALONE "Build 107 standalone utility executables" ON)
option(COREUTILS_MULTICALL "Build BusyBox/uutils-style single multicall 'coreutils' binary" OFF)
option(COREUTILS_ENABLE_SANITIZERS "Enable ASan + UBSan (GCC/Clang)" OFF)
option(COREUTILS_ENABLE_TSAN "Enable ThreadSanitizer (GCC/Clang)" OFF)
option(COREUTILS_ENABLE_COVERAGE "Enable code coverage instrumentation (GCC/Clang)" OFF)
option(COREUTILS_BUILD_FUZZERS "Build libFuzzer targets (Clang only)" OFF)
option(COREUTILS_INSTALL_PREFIX_G "Prefix installed binaries with 'g' (e.g., gls)" OFF)
option(COREUTILS_INSTALL_SYMLINKS "Install multicall symlinks for all 107 utilities + [" OFF)

# Optional Boost (only header-only Boost.Multiprecision used when available)
set(COREUTILS_BOOST_FOUND OFF)
if(COREUTILS_USE_BOOST)
    find_package(Boost CONFIG QUIET)
    if(Boost_FOUND)
        set(COREUTILS_BOOST_FOUND ON)
        message(STATUS "Boost ${Boost_VERSION} found: enabling Boost.Multiprecision support")
    else()
        message(STATUS "Boost not found: using pure C++26 BigInt implementation")
    endif()
endif()

# ---------------------------------------------------------------------------
# Shared coreutils_common static library (modular POSIX / Win32 / Unicode / Crypto)
# ---------------------------------------------------------------------------
add_library(coreutils_common STATIC
    src/coreutils/args.cpp
    src/coreutils/io.cpp
    src/coreutils/parse.cpp
    src/coreutils/platform_common.cpp
    src/coreutils/platform_posix.cpp
    src/coreutils/platform_win32.cpp
    src/coreutils/human.cpp
    src/coreutils/hash.cpp
    src/coreutils/unicode.cpp
)

add_library(coreutils_ls_engine STATIC src/coreutils/ls_engine.cpp)
target_link_libraries(coreutils_ls_engine PUBLIC coreutils_common)

target_include_directories(coreutils_common PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

if(COREUTILS_BOOST_FOUND)
    if(TARGET Boost::headers)
        target_link_libraries(coreutils_common PUBLIC Boost::headers)
    elseif(Boost_INCLUDE_DIRS)
        target_include_directories(coreutils_common PUBLIC ${Boost_INCLUDE_DIRS})
    endif()
    target_compile_definitions(coreutils_common PUBLIC COREUTILS_HAS_BOOST_MULTIPRECISION=1)
endif()

if(MSVC)
    target_compile_options(coreutils_common PUBLIC /std:c++latest /Zc:__cplusplus /W4 /utf-8 /permissive-)
    target_compile_definitions(coreutils_common PUBLIC _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(coreutils_common PUBLIC -Wall -Wextra -Wpedantic)
    if(COREUTILS_ENABLE_SANITIZERS)
        target_compile_options(coreutils_common PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer -g)
        target_link_options(coreutils_common PUBLIC -fsanitize=address,undefined)
    elseif(COREUTILS_ENABLE_TSAN)
        target_compile_options(coreutils_common PUBLIC -fsanitize=thread -fno-omit-frame-pointer -g)
        target_link_options(coreutils_common PUBLIC -fsanitize=thread)
    endif()
    if(COREUTILS_ENABLE_COVERAGE)
        target_compile_options(coreutils_common PUBLIC --coverage -O0 -g)
        target_link_options(coreutils_common PUBLIC --coverage)
    endif()
endif()

if(WIN32)
    target_link_libraries(coreutils_common PUBLIC advapi32)
endif()

# ---------------------------------------------------------------------------
# All 107 GNU Core Utilities 9.x targets
# ---------------------------------------------------------------------------
set(COREUTILS_ALL_UTILITIES
    arch b2sum base32 base64 basename basenc cat chcon chgrp chmod
    chown chroot cksum comm cp csplit cut date dd df
    dir dircolors dirname du echo env expand expr factor false
    fmt fold groups head hostid hostname id install join kill
    link ln logname ls md5sum mkdir mkfifo mknod mktemp mv
    nice nl nohup nproc numfmt od paste pathchk pinky pr
    printenv printf ptx pwd readlink realpath rm rmdir runcon seq
    sha1sum sha224sum sha256sum sha384sum sha512sum shred shuf sleep sort split
    stat stdbuf stty sum sync tac tail tee test timeout
    touch tr true truncate tsort tty uname unexpand uniq unlink
    uptime users vdir wc who whoami yes
)

set(COREUTILS_BIN_DIR "${CMAKE_BINARY_DIR}/bin")
set(COREUTILS_BUILT_UTILITIES "")
set(COREUTILS_MULTICALL_OBJECTS "")

foreach(util IN LISTS COREUTILS_ALL_UTILITIES)
    set(src_file "${CMAKE_CURRENT_SOURCE_DIR}/${util}/${util}.cpp")
    if(EXISTS "${src_file}")
        if(COREUTILS_BUILD_STANDALONE)
            set(target_name "cu_${util}")
            add_executable(${target_name} "${src_file}")
            if(util STREQUAL "ls" OR util STREQUAL "dir" OR util STREQUAL "vdir")
                target_link_libraries(${target_name} PRIVATE coreutils_ls_engine)
            else()
                target_link_libraries(${target_name} PRIVATE coreutils_common)
            endif()
            set(out_name "${util}")
            if(COREUTILS_INSTALL_PREFIX_G)
                set(out_name "g${util}")
            endif()
            set_target_properties(${target_name} PROPERTIES
                OUTPUT_NAME "${out_name}"
                RUNTIME_OUTPUT_DIRECTORY "${COREUTILS_BIN_DIR}"
            )
            install(TARGETS ${target_name} RUNTIME DESTINATION bin)
        endif()

        if(COREUTILS_MULTICALL)
            set(obj_target "cu_obj_${util}")
            add_library(${obj_target} OBJECT "${src_file}")
            target_link_libraries(${obj_target} PRIVATE coreutils_common)
            target_compile_definitions(${obj_target} PRIVATE "main=cu_main_${util}")
            list(APPEND COREUTILS_MULTICALL_OBJECTS $<TARGET_OBJECTS:${obj_target}>)
        endif()

        list(APPEND COREUTILS_BUILT_UTILITIES ${util})
    endif()
endforeach()

if(COREUTILS_MULTICALL)
    add_executable(coreutils_multicall src/coreutils/multicall_main.cpp ${COREUTILS_MULTICALL_OBJECTS})
    target_link_libraries(coreutils_multicall PRIVATE coreutils_ls_engine)
    set_target_properties(coreutils_multicall PROPERTIES
        OUTPUT_NAME "coreutils"
        RUNTIME_OUTPUT_DIRECTORY "${COREUTILS_BIN_DIR}"
    )
    install(TARGETS coreutils_multicall RUNTIME DESTINATION bin)
    if(COREUTILS_INSTALL_SYMLINKS AND NOT WIN32)
        set(_symlink_prefix "")
        if(COREUTILS_INSTALL_PREFIX_G)
            set(_symlink_prefix "g")
        endif()
        foreach(util IN LISTS COREUTILS_BUILT_UTILITIES)
            install(CODE "execute_process(COMMAND ${CMAKE_COMMAND} -E create_symlink coreutils \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/bin/${_symlink_prefix}${util}\")")
        endforeach()
        install(CODE "execute_process(COMMAND ${CMAKE_COMMAND} -E create_symlink coreutils \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/bin/${_symlink_prefix}[\")")
    endif()
endif()

# POSIX preload shared library for `stdbuf`
if(NOT WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/coreutils/libstdbuf.cpp")
    add_library(cu_libstdbuf SHARED src/coreutils/libstdbuf.cpp)
    set_target_properties(cu_libstdbuf PROPERTIES
        OUTPUT_NAME "stdbuf"
        PREFIX "lib"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib/coreutils-cpp"
    )
    install(TARGETS cu_libstdbuf LIBRARY DESTINATION lib/coreutils-cpp)
endif()

list(LENGTH COREUTILS_BUILT_UTILITIES BUILT_COUNT)
message(STATUS "Configured ${BUILT_COUNT} / 107 coreutils-cpp utilities (standalone=${COREUTILS_BUILD_STANDALONE}, multicall=${COREUTILS_MULTICALL})")

# ---------------------------------------------------------------------------
# LibFuzzer Targets (Clang only, opt-in)
# ---------------------------------------------------------------------------
if(COREUTILS_BUILD_FUZZERS AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    foreach(fz fuzz_args fuzz_parse fuzz_hash)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/${fz}.cpp")
            add_executable(${fz} "tests/fuzz/${fz}.cpp")
            target_link_libraries(${fz} PRIVATE coreutils_common)
            target_compile_options(${fz} PRIVATE -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer -g)
            target_link_options(${fz} PRIVATE -fsanitize=fuzzer,address,undefined)
        endif()
    endforeach()
endif()

# ---------------------------------------------------------------------------
# Testing (CTest)
# ---------------------------------------------------------------------------
if(COREUTILS_BUILD_TESTS)
    enable_testing()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit_tests.cpp")
        add_executable(coreutils_unit_tests tests/unit_tests.cpp)
        target_link_libraries(coreutils_unit_tests PRIVATE coreutils_common)
        add_test(NAME coreutils_unit_tests COMMAND coreutils_unit_tests)
    endif()

    find_package(Python3 COMPONENTS Interpreter QUIET)
    option(COREUTILS_ALLOW_CI_PRIVILEGED_TESTS "Allow sandboxed tests under CI Administrator/root (CI VMs only)" OFF)
    set(_ci_priv_flag "")
    if(COREUTILS_ALLOW_CI_PRIVILEGED_TESTS)
        list(APPEND _ci_priv_flag "--i-know-what-i-am-doing-allow-root")
    endif()
    if(Python3_FOUND AND COREUTILS_BUILD_STANDALONE AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_runner.py")
        add_test(
            NAME coreutils_integration_tests
            COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_runner.py"
                    --bin-dir "$<TARGET_FILE_DIR:cu_true>"
                    ${_ci_priv_flag}
        )
    endif()
    if(Python3_FOUND AND COREUTILS_BUILD_STANDALONE AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/gnu_diff_runner.py")
        option(COREUTILS_GNU_DIFF_FAIL_ON_DIFF "Fail coreutils_gnu_diff_tests on any GNU behavioral diff" OFF)
        set(_gnu_diff_extra "")
        if(COREUTILS_GNU_DIFF_FAIL_ON_DIFF)
            list(APPEND _gnu_diff_extra "--fail-on-diff")
        endif()
        add_test(
            NAME coreutils_gnu_diff_tests
            COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/gnu_diff_runner.py"
                    --bin-dir "$<TARGET_FILE_DIR:cu_true>"
                    --report "${CMAKE_BINARY_DIR}/gnu-diff-report.md"
                    ${_ci_priv_flag}
                    ${_gnu_diff_extra}
        )
    endif()
endif()

# ---------------------------------------------------------------------------
# Documentation install & CPack packaging (DEB / RPM / TGZ / ZIP)
# ---------------------------------------------------------------------------
install(FILES README.md LICENSE docs/CPP26_GUIDE.md docs/BENCHMARKS.md DESTINATION share/doc/coreutils-cpp)

set(CPACK_PACKAGE_NAME "coreutils-cpp")
set(CPACK_PACKAGE_VENDOR "maidis")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Anil Ozbek <ozbekanil@gmail.com>")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_RPM_PACKAGE_LICENSE "BSL-1.0")
include(CPack)
