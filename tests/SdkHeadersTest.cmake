# SPDX-License-Identifier: MS-PL
#
#   cmake -DSCRIPT=<SdkHeaders.cmake> -DWORK=<dir> -P SdkHeadersTest.cmake
#
# The sum of an SDK's headers is another one when a header is, and its file is left alone when none is: a file written
# anew would have every game configured again after each installation.
cmake_minimum_required(VERSION 3.30)

set(_file "${WORK}/lib/cmake/CnaGameplay/CnaGameplayHeaders.cmake")
macro(_sum out)
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DSDK=${WORK}" -P "${SCRIPT}" COMMAND_ERROR_IS_FATAL ANY)
    unset(CNA_GAMEPLAY_HEADERS)
    include("${_file}")
    if(NOT CNA_GAMEPLAY_HEADERS MATCHES "^0x[0-9a-f]+$")
        message(FATAL_ERROR "no sum in ${_file}: '${CNA_GAMEPLAY_HEADERS}'")
    endif()
    set(${out} "${CNA_GAMEPLAY_HEADERS}")
endmacro()

file(REMOVE_RECURSE "${WORK}")
file(WRITE "${WORK}/include/CNA/One.hpp" "struct One { int a; };\n")
file(WRITE "${WORK}/include/Two.hpp" "struct Two { int a; };\n")
_sum(_first)
file(TIMESTAMP "${_file}" _written "%s")
execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 1.1)
_sum(_again)
file(TIMESTAMP "${_file}" _still "%s")
if(NOT _first STREQUAL _again OR NOT _written STREQUAL _still)
    message(FATAL_ERROR "the same headers, and the file was written again: ${_first} ${_again}, ${_written} ${_still}")
endif()
file(WRITE "${WORK}/include/CNA/One.hpp" "struct One { int a, b; };\n")
_sum(_changed)
file(RENAME "${WORK}/include/Two.hpp" "${WORK}/include/Three.hpp")
_sum(_renamed)
if(_changed STREQUAL _first OR _renamed STREQUAL _changed)
    message(FATAL_ERROR "other headers with the same sum: ${_first} ${_changed} ${_renamed}")
endif()
file(REMOVE_RECURSE "${WORK}")
