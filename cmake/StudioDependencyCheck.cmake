# SPDX-License-Identifier: MS-PL
#
# What this build is made of. Compares each dependency with its pin, writes the answer to
# <build>/dependencies.txt, which goes with the SDK and the package, and warns about a difference: a
# game or an editor that behaves otherwise than the tested one should not be a riddle.
#
# CNA_STUDIO_REQUIRE_PINNED makes a difference an error. A release is configured with it.

include("${CMAKE_CURRENT_LIST_DIR}/StudioDependencyPins.cmake")

function(_studio_dependency name directory wanted)
    set(_state "missing")
    if(EXISTS "${directory}/CMakeLists.txt" OR EXISTS "${directory}/Build/CMakeLists.txt")
        find_package(Git QUIET)
        set(_found "")
        if(Git_FOUND)
            execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${directory}" rev-parse HEAD
                            OUTPUT_VARIABLE _found OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
            execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${directory}" status --porcelain --untracked-files=no --ignore-submodules=all
                            OUTPUT_VARIABLE _changes ERROR_QUIET)
            # Submodules that tools/fetch-dependencies.sh linked look like changes here.
            string(REGEX REPLACE "[^\n]* third_party/[^\n]*\n?" "" _changes "${_changes}")
        endif()
        if(_found STREQUAL "")
            set(_state "of an unknown revision")
        elseif(NOT _found STREQUAL wanted)
            set(_state "${_found}, tested with ${wanted}")
        elseif(NOT _changes STREQUAL "")
            set(_state "${_found} with local changes")
        else()
            set(_state "${_found}")
        endif()
    endif()
    set_property(GLOBAL APPEND_STRING PROPERTY CNA_STUDIO_DEPENDENCIES "${name} ${_state}\n")
    if(NOT _state STREQUAL wanted)
        set_property(GLOBAL APPEND_STRING PROPERTY CNA_STUDIO_UNPINNED "\n  ${name}: ${_state}")
    endif()
endfunction()

# Called again by every configuration, in which global properties begin empty.
if(CNA_STUDIO_WITH_CNA)
    get_filename_component(_beside "${CNA_STUDIO_CNA_ROOT}" DIRECTORY)
    _studio_dependency(cna "${CNA_STUDIO_CNA_ROOT}" "${CNA_STUDIO_PIN_CNA}")
    _studio_dependency(cna-engine "${CNA_STUDIO_ENGINE_ROOT}" "${CNA_STUDIO_TESTED_CNA_ENGINE}")
    _studio_dependency(sharp-runtime "${_beside}/sharp-runtime" "${CNA_STUDIO_TESTED_SHARP_RUNTIME}")
    _studio_dependency(easy-gl "${_beside}/easy-gl" "${CNA_STUDIO_TESTED_EASY_GL}")
    _studio_dependency(meta-gl "${_beside}/meta-gl" "${CNA_STUDIO_TESTED_META_GL}")
    if(CNA_STUDIO_BUILD_EDITOR AND NOT CNA_STUDIO_GAME_SDK_ONLY)
        _studio_dependency(cna-ui "${CNA_STUDIO_CNAUI_ROOT}" "${CNA_STUDIO_PIN_CNA_UI}")
    endif()
endif()
_studio_dependency(jolt "${CNA_STUDIO_JOLT_ROOT}" "${CNA_STUDIO_PIN_JOLT}")

get_property(_studio_dependencies GLOBAL PROPERTY CNA_STUDIO_DEPENDENCIES)
get_property(_studio_unpinned GLOBAL PROPERTY CNA_STUDIO_UNPINNED)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/dependencies.txt"
     CONTENT "CNA Studio ${CNA_STUDIO_FULL_VERSION}, ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}\n${_studio_dependencies}" @ONLY)
if(_studio_unpinned)
    set(_hint "cna-studio is not built from the revisions it was tested with:${_studio_unpinned}\n`tools/fetch-dependencies.sh --pinned` gets them.")
    if(CNA_STUDIO_REQUIRE_PINNED)
        message(FATAL_ERROR "${_hint}")
    endif()
    message(WARNING "${_hint}")
endif()
