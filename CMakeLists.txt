cmake_minimum_required(VERSION 3.25)

project(coreutils-cpp
    VERSION 3.4.0
    DESCRIPTION "Textbook Modern C++26 & Standard Library implementations of classic Core Utilities"
    LANGUAGES CXX
)

# Portable C++26 configuration (zero external dependencies, zero OS headers)
if(MSVC)
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
else()
    set(CMAKE_CXX_STANDARD 26)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()
set(CMAKE_CXX_EXTENSIONS OFF)

option(COREUTILS_BUILD_TESTS "Enable CTest integration suite" ON)

set(COREUTILS_UTILITIES
    b2sum base32 base64 basename cat chmod cksum comm cp csplit cut date
    df dirname du echo expand expr factor false fmt fold
    head join link ln ls md5sum mkdir mktemp mv nl
    nproc numfmt od paste pathchk pr printf pwd readlink realpath rm
    rmdir seq sha256sum shuf sleep sort split stat sum tac
    tail tee test touch tr true truncate tsort unexpand uniq
    unlink wc yes
)

foreach(util IN LISTS COREUTILS_UTILITIES)
    add_executable(cu_${util} "${util}/${util}.cpp")
    set_target_properties(cu_${util} PROPERTIES
        OUTPUT_NAME "${util}"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    )
    if(MSVC)
        target_compile_options(cu_${util} PRIVATE /std:c++latest /Zc:__cplusplus /W4 /utf-8 /permissive-)
    else()
        target_compile_options(cu_${util} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    install(TARGETS cu_${util} RUNTIME DESTINATION bin)
endforeach()

list(LENGTH COREUTILS_UTILITIES UTIL_COUNT)
message(STATUS "Configured ${UTIL_COUNT} standalone pure-C++26 coreutils examples")

if(COREUTILS_BUILD_TESTS)
    enable_testing()
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_FOUND AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_runner.py")
        add_test(
            NAME coreutils_tests
            COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_runner.py"
                    --bin-dir "$<TARGET_FILE_DIR:cu_true>"
        )
    endif()
endif()
