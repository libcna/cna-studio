# SPDX-License-Identifier: MS-PL
#
#   cmake -DSDK=<prefix> -P SdkHeaders.cmake
#
# Writes into the SDK what tells its headers from those of another: a sum of them all. CnaGameplayConfig.cmake gives it
# to the compiler of every game.
#
# An installed header keeps the date of the source it was copied from, and that is often older than what a game
# compiled yesterday, against the header before it. A build that goes by dates then compiles nothing, links the
# game's old objects with the new libraries, and the game crashes, since the two do not agree on what a component is.
# With another sum on the command line everything is compiled again, whatever the dates say.
cmake_minimum_required(VERSION 3.30)

if(NOT IS_DIRECTORY "${SDK}/include")
    message(FATAL_ERROR "SdkHeaders.cmake: there are no headers in '${SDK}'")
endif()
file(GLOB_RECURSE _headers LIST_DIRECTORIES false RELATIVE "${SDK}/include" "${SDK}/include/*")
list(SORT _headers)
set(_all)
foreach(_header IN LISTS _headers)
    file(SHA256 "${SDK}/include/${_header}" _sum)
    string(APPEND _all "${_sum} ${_header}\n")
endforeach()
string(SHA256 _sum "${_all}")
string(SUBSTRING "${_sum}" 0 16 _sum)

# Written only when it is another one: the date of this file makes the builds of games look at it again.
set(_file "${SDK}/lib/cmake/CnaGameplay/CnaGameplayHeaders.cmake")
set(_text "# Written by the installation of the SDK: see SdkHeaders.cmake in CNA Studio.\nset(CNA_GAMEPLAY_HEADERS \"0x${_sum}\")\n")
set(_before)
if(EXISTS "${_file}")
    file(READ "${_file}" _before)
endif()
if(NOT _before STREQUAL _text)
    file(WRITE "${_file}" "${_text}")
endif()
