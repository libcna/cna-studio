# SPDX-License-Identifier: MS-PL
#
# A toolchain file: 64-bit Windows, by MinGW-w64 on another system. A part of the SDK, for the games too.
# What games are built against is looked for in CMAKE_PREFIX_PATH and nowhere on this machine.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

# The one with threads of the C++ library, where a system has both.
find_program(CNA_WINDOWS_C_COMPILER NAMES x86_64-w64-mingw32-gcc-posix x86_64-w64-mingw32-gcc REQUIRED)
find_program(CNA_WINDOWS_CXX_COMPILER NAMES x86_64-w64-mingw32-g++-posix x86_64-w64-mingw32-g++ REQUIRED)
set(CMAKE_C_COMPILER "${CNA_WINDOWS_C_COMPILER}")
set(CMAKE_CXX_COMPILER "${CNA_WINDOWS_CXX_COMPILER}")
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)

set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32 ${CMAKE_PREFIX_PATH})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
