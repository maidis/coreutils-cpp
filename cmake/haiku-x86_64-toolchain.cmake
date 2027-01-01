# CMake cross-compilation toolchain for Haiku OS (x86_64) using GCC 15+
# Usage:
#   cmake -S . -B build-haiku \
#     -DCMAKE_TOOLCHAIN_FILE=cmake/haiku-x86_64-toolchain.cmake \
#     -DHAIKU_TOOLCHAIN_DIR=/opt/haiku-gcc15 \
#     -DCMAKE_BUILD_TYPE=Release \
#     -DCOREUTILS_BUILD_TESTS=OFF

set(CMAKE_SYSTEM_NAME Haiku)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

if(NOT DEFINED HAIKU_TOOLCHAIN_DIR)
    if(DEFINED ENV{HAIKU_TOOLCHAIN_DIR})
        set(HAIKU_TOOLCHAIN_DIR "$ENV{HAIKU_TOOLCHAIN_DIR}")
    else()
        set(HAIKU_TOOLCHAIN_DIR "/opt/haiku-gcc15")
    endif()
endif()

set(CMAKE_SYSROOT "${HAIKU_TOOLCHAIN_DIR}/sysroot")
set(CMAKE_C_COMPILER "${HAIKU_TOOLCHAIN_DIR}/bin/x86_64-unknown-haiku-gcc")
set(CMAKE_CXX_COMPILER "${HAIKU_TOOLCHAIN_DIR}/bin/x86_64-unknown-haiku-g++")
set(CMAKE_AR "${HAIKU_TOOLCHAIN_DIR}/bin/x86_64-unknown-haiku-ar" CACHE FILEPATH "Archiver")
set(CMAKE_RANLIB "${HAIKU_TOOLCHAIN_DIR}/bin/x86_64-unknown-haiku-ranlib" CACHE FILEPATH "Ranlib")
set(CMAKE_STRIP "${HAIKU_TOOLCHAIN_DIR}/bin/x86_64-unknown-haiku-strip" CACHE FILEPATH "Strip")

# Embed GCC 15 libstdc++ and libgcc statically so binaries run directly on both
# Haiku R1/beta5 and nightlies while dynamically linking Haiku's stable libroot.so.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static-libstdc++ -static-libgcc")

set(CMAKE_FIND_ROOT_PATH "${CMAKE_SYSROOT}/boot/system")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
