cmake_minimum_required(VERSION 3.25)

project(coreutils-cpp
    VERSION 1.0.0
    DESCRIPTION "GNU Core Utilities reimplemented in Modern C++26 for Windows, Linux, and macOS"
    LANGUAGES CXX
)

# ---------------------------------------------------------------------------
# C++26 standard configuration (portable across Clang, GCC, and MSVC)
# ---------------------------------------------------------------------------
if(MSVC)
    # MSVC enables C++23/C++26 features via /std:c++latest rather than CXX26
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
else()
    set(CMAKE_CXX_STANDARD 26)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()
set(CMAKE_CXX_EXTENSIONS OFF)

option(COREUTILS_BUILD_TESTS "Build unit and integration test suite" ON)
option(COREUTILS_USE_BOOST "Use Boost.Multiprecision if found" ON)
option(COREUTILS_INSTALL_PREFIX_G "Prefix installed binaries with 'g' (e.g., gls)" OFF)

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
# Shared coreutils_common static library
# ---------------------------------------------------------------------------
add_library(coreutils_common STATIC
    src/coreutils/args.cpp
    src/coreutils/io.cpp
    src/coreutils/parse.cpp
    src/coreutils/platform.cpp
    src/coreutils/human.cpp
    src/coreutils/hash.cpp
)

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
endif()

if(WIN32)
    target_link_libraries(coreutils_common PUBLIC advapi32)
endif()

# ---------------------------------------------------------------------------
# All 90 GNU Core Utilities targets
# ---------------------------------------------------------------------------
set(COREUTILS_ALL_UTILITIES
    base64 basename cat chcon chgrp chmod chown chroot cksum comm
    cp csplit cut date dd df dirname du echo env
    expand expr factor false fmt fold groups head hostid hostname
    id install join kill link ln logname ls md5sum mkdir
    mkfifo mknod mktemp mv nice nl nohup nproc numfmt od
    paste pathchk pinky pr printenv printf ptx pwd readlink realpath
    rm rmdir runcon seq shred shuf sleep sort split stat
    sum tac tail tee timeout touch tr true truncate tsort
    tty uname unexpand uniq unlink uptime wc who whoami yes
)

set(COREUTILS_BIN_DIR "${CMAKE_BINARY_DIR}/bin")
set(COREUTILS_BUILT_UTILITIES "")

foreach(util IN LISTS COREUTILS_ALL_UTILITIES)
    set(src_file "${CMAKE_CURRENT_SOURCE_DIR}/${util}/${util}.cpp")
    if(EXISTS "${src_file}")
        set(target_name "cu_${util}")
        add_executable(${target_name} "${src_file}")
        target_link_libraries(${target_name} PRIVATE coreutils_common)
        set_target_properties(${target_name} PROPERTIES
            OUTPUT_NAME "${util}"
            RUNTIME_OUTPUT_DIRECTORY "${COREUTILS_BIN_DIR}"
        )
        list(APPEND COREUTILS_BUILT_UTILITIES ${util})
        install(TARGETS ${target_name} RUNTIME DESTINATION bin)
    endif()
endforeach()

list(LENGTH COREUTILS_BUILT_UTILITIES BUILT_COUNT)
message(STATUS "Configured ${BUILT_COUNT} / 90 coreutils-cpp utilities")

# ---------------------------------------------------------------------------
# Testing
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
    if(Python3_FOUND AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_runner.py")
        add_test(
            NAME coreutils_integration_tests
            COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_runner.py"
                    --bin-dir "$<TARGET_FILE_DIR:cu_true>"
                    ${_ci_priv_flag}
        )
    endif()
    if(Python3_FOUND AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/gnu_diff_runner.py")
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
