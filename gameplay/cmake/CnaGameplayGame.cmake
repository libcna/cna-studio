# SPDX-License-Identifier: MS-PL
#
# cna_gameplay_add_game(<target>
#     [PROJECT <file>]        the .cnaproject; by default the only one beside the CMakeLists.txt
#     [SOURCE_DIR <dir>]      its .cpp files are the game's code, at any depth (default: Source)
#     [TITLE <text>]          what its window, or its page, is called (default: the name in the project file)
#     [EXCLUDE <dir>...]      directories of the project that are not shipped, such as Scenes/Dev
#     [LIBRARIES <target>...] further libraries to link)
#
# A picture `Icon.png` beside the project file, 256 by 256 pixels, is the icon of the window, of the program for
# Windows and of the page.
#
# Makes an executable that runs the project: from the build tree it reads the project where it is,
# installed it finds it beside itself. Everything generated goes to the build tree:
#
#     cna-generated/<target>/Main.cpp         the entry point
#     cna-generated/<target>/components.json  the game's component types, which Studio reads
#     cna-game.json                           where the executable and that file are
#
# `cmake --install <build> --prefix <dir> --strip` writes a directory that runs without Studio and without
# the SDK: the executable, the CNA runtime, the project file, its scenes, assets and settings, and
# the licences of the libraries in it.
# A program with a main() of its own does not need this function: link
# CnaGameplay::Gameplay and call CNA::Gameplay::runGame.

# Configured with the SDK for the web and Emscripten's toolchain the same call makes a page: `index.html` and
# what it loads, for any web server. Installing copies those files.
# With the SDK for Windows and the `windows.cmake` beside this file, it makes a game for Windows on Linux.

include_guard(GLOBAL)
include(GNUInstallDirs)

# The directory of the project that <key> names, or <default>.
function(_cna_gameplay_directory out project key default)
    file(READ "${project}" _json)
    string(JSON _directory ERROR_VARIABLE _none GET "${_json}" ${key})
    if(_none)
        set(_directory "${default}")
    endif()
    set(${out} "${_directory}" PARENT_SCOPE)
endfunction()

function(_cna_gameplay_web target project root title exclude)
    file(READ "${project}" _json)
    string(JSON CNA_ENGINE_GAME_TITLE ERROR_VARIABLE _none GET "${_json}" name)
    if(title)
        set(CNA_ENGINE_GAME_TITLE "${title}")
    elseif(_none)
        set(CNA_ENGINE_GAME_TITLE "${target}")
    endif()
    set(CNA_ENGINE_GAME_HINT "")
    get_property(_engine GLOBAL PROPERTY CNA_ENGINE_GAME_CMAKE_DIR)
    set(_shell "${CMAKE_CURRENT_BINARY_DIR}/cna-generated/${target}/shell.html")
    configure_file("${_engine}/web/shell.html" "${_shell}" @ONLY)
    if(EXISTS "${root}/Icon.png")
        file(READ "${_shell}" _page)
        string(REPLACE "</title>" "</title>\n<link rel=\"icon\" href=\"Icon.png\">" _page "${_page}")
        file(WRITE "${_shell}" "${_page}")
        install(FILES "${root}/Icon.png" DESTINATION .)
    endif()

    # In the browser the program is at the root of a file system of its own, and so is the project.
    get_filename_component(_name "${project}" NAME)
    set(_carried "${project}@/${_name}")
    set(_depends "${project}")
    _cna_gameplay_directory(_scenes "${project}" sceneDirectory "Scenes")
    _cna_gameplay_directory(_assets "${project}" assetDirectory "Assets")
    foreach(_directory IN ITEMS "${_scenes}" "${_assets}")
        if(IS_DIRECTORY "${root}/${_directory}")
            list(APPEND _carried "${root}/${_directory}@/${_directory}")
            file(GLOB_RECURSE _files CONFIGURE_DEPENDS "${root}/${_directory}/*")
            list(APPEND _depends ${_files})
        endif()
    endforeach()
    if(EXISTS "${root}/Settings/Input.json")
        list(APPEND _carried "${root}/Settings/Input.json@/Settings/Input.json")
        list(APPEND _depends "${root}/Settings/Input.json")
    endif()
    foreach(_one IN LISTS _carried)
        target_link_options(${target} PRIVATE "SHELL:--preload-file \"${_one}\"")
    endforeach()
    foreach(_one IN LISTS exclude)
        target_link_options(${target} PRIVATE "SHELL:--exclude-file \"*/${_one}/*\"")
    endforeach()

    target_link_libraries(${target} PRIVATE CNA::EmscriptenExceptionAbi CNA::EmscriptenAsyncify)
    target_link_options(${target} PRIVATE
        -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576 -sINITIAL_MEMORY=134217728 -sFORCE_FILESYSTEM=1 -sEXIT_RUNTIME=1
        -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
        "SHELL:--shell-file \"${_shell}\"")
    set_target_properties(${target} PROPERTIES OUTPUT_NAME index SUFFIX .html LINK_DEPENDS "${_depends};${_shell}")

    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/cna-game.json" CONTENT "{\"target\": \"${target}\", \"executable\": \"$<TARGET_FILE:${target}>\"}\n")
    foreach(_part IN ITEMS html js wasm data)
        install(FILES "$<TARGET_FILE_DIR:${target}>/index.${_part}" DESTINATION .)
    endforeach()
    install(DIRECTORY "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../../share/licenses/" DESTINATION Licenses
        PATTERN "stb" EXCLUDE)  # In the public domain.
endfunction()

function(cna_gameplay_add_game target)
    cmake_parse_arguments(PARSE_ARGV 1 GAME "" "PROJECT;SOURCE_DIR;TITLE" "LIBRARIES;EXCLUDE")
    if(GAME_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "cna_gameplay_add_game(${target}): unknown arguments '${GAME_UNPARSED_ARGUMENTS}'")
    endif()

    if(NOT GAME_PROJECT)
        file(GLOB GAME_PROJECT "${CMAKE_CURRENT_SOURCE_DIR}/*.cnaproject")
        list(LENGTH GAME_PROJECT _count)
        if(NOT _count EQUAL 1)
            message(FATAL_ERROR "cna_gameplay_add_game(${target}): ${_count} .cnaproject files here; name one with PROJECT")
        endif()
    endif()
    get_filename_component(_project "${GAME_PROJECT}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    get_filename_component(_root "${_project}" DIRECTORY)
    if(NOT GAME_SOURCE_DIR)
        set(GAME_SOURCE_DIR "Source")
    endif()
    get_filename_component(_source "${GAME_SOURCE_DIR}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

    # A new file needs no edit of the CMakeLists.txt: the next build finds it.
    file(GLOB_RECURSE _files CONFIGURE_DEPENDS "${_source}/*.cpp" "${_source}/*.hpp" "${_source}/*.h")

    set(_generated "${CMAKE_CURRENT_BINARY_DIR}/cna-generated/${target}")
    file(CONFIGURE OUTPUT "${_generated}/Main.cpp" @ONLY CONTENT [=[
// Generated by cna_gameplay_add_game. Changes here are lost.
#include "CNA/Gameplay/Game.hpp"

#include <memory>

int main(int argc, char** argv)
{
    const CNA::Gameplay::GameInfo info{.title = R"cna(@GAME_TITLE@)cna"};
    return CNA::Gameplay::runGame(std::make_shared<CNA::Gameplay::ComponentTypes>(CNA::Gameplay::ComponentTypes::withRegistered()), argc, argv, info);
}
]=])

    add_executable(${target} ${_files} "${_generated}/Main.cpp")
    target_compile_features(${target} PRIVATE cxx_std_23)
    target_include_directories(${target} PRIVATE "${_source}")
    # Looking for C++ modules in every file takes time, and gives GCC options clangd calls errors. A game
    # that has modules sets CMAKE_CXX_SCAN_FOR_MODULES to ON first.
    if(NOT DEFINED CMAKE_CXX_SCAN_FOR_MODULES)
        set_target_properties(${target} PROPERTIES CXX_SCAN_FOR_MODULES OFF)
    endif()
    target_link_libraries(${target} PRIVATE CnaGameplay::Gameplay ${GAME_LIBRARIES})
    set_target_properties(${target} PROPERTIES
        EXPORT_COMPILE_COMMANDS ON
        POSITION_INDEPENDENT_CODE ON
        INSTALL_RPATH "$ORIGIN")
    if(COMMAND cna_deploy_runtime)
        cna_deploy_runtime(${target})
    endif()

    if(EMSCRIPTEN)
        _cna_gameplay_web(${target} "${_project}" "${_root}" "${GAME_TITLE}" "${GAME_EXCLUDE}")
        return()
    endif()

    if(CMAKE_CROSSCOMPILING)
        # A directory for it and the libraries that cna_deploy_runtime puts beside it. No console behind the
        # game; what it says can still be sent to a file.
        set(_beside "${CMAKE_CURRENT_BINARY_DIR}/${target}")
        set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${_beside}" WIN32_EXECUTABLE ON)
        # The compiler's own are in the program; the copies of them beside it are for programs that want them.
        target_link_options(${target} PRIVATE -static)
        install(DIRECTORY "${_beside}/" DESTINATION . FILES_MATCHING PATTERN "*.dll" PATTERN "lib*.dll" EXCLUDE)
        # Names of files are UTF-8 in it, whatever the language of the system: Windows 10 from 1903 on.
        file(CONFIGURE OUTPUT "${_generated}/game.manifest" @ONLY CONTENT [=[
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <application xmlns="urn:schemas-microsoft-com:asm.v3">
    <windowsSettings>
      <activeCodePage xmlns="http://schemas.microsoft.com/SMI/2019/WindowsSettings">UTF-8</activeCodePage>
    </windowsSettings>
  </application>
</assembly>
]=])
        set(_resources "1 24 \"${_generated}/game.manifest\"\n")
        if(EXISTS "${_root}/Icon.png")
            # An icon file is a directory of pictures. The two are resources of their own in a program, of the types 3 and
            # 14, and the picture may be a PNG when it is 256 pixels wide and high: a size that is written as nought.
            file(READ "${_root}/Icon.png" _wide_high OFFSET 16 LIMIT 8 HEX)
            if(NOT _wide_high STREQUAL "0000010000000100")
                message(FATAL_ERROR "cna_gameplay_add_game(${target}): ${_root}/Icon.png has to be a PNG of 256 by 256 pixels")
            endif()
            file(SIZE "${_root}/Icon.png" _bytes)
            string(APPEND _resources "1 3 \"${_root}/Icon.png\"\n1 14 { 0, 1, 1, 0, 0, 1, 32, ${_bytes}L, 1 }\n")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_root}/Icon.png")
        endif()
        file(CONFIGURE OUTPUT "${_generated}/game.rc" CONTENT "${_resources}")
        target_sources(${target} PRIVATE "${_generated}/game.rc")
    else()
        # Written to a second name first: a program that fails must not leave half a file for Studio.
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "$<TARGET_FILE:${target}>" "--describe-components=${_generated}/components.json.new"
            COMMAND "${CMAKE_COMMAND}" -E rename "${_generated}/components.json.new" "${_generated}/components.json"
            COMMENT "Describing the components of ${target}"
            VERBATIM)

        file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/cna-game.json" CONTENT
"{\"target\": \"${target}\", \"executable\": \"$<TARGET_FILE:${target}>\", \"components\": \"${_generated}/components.json\"}\n")
    endif()

    # --- What is shipped --------------------------------------------------------------------------
    install(TARGETS ${target} RUNTIME DESTINATION .)
    install(FILES "${_project}" DESTINATION .)
    if(EXISTS "${_root}/Icon.png" AND NOT CMAKE_CROSSCOMPILING)
        install(FILES "${_root}/Icon.png" DESTINATION .)
    endif()
    set(_kept_back)
    foreach(_one IN LISTS GAME_EXCLUDE)
        string(REGEX REPLACE "([][+.*()^$?|\\])" "\\\\\\1" _one "${_one}")
        list(APPEND _kept_back REGEX "/${_one}$" EXCLUDE)
    endforeach()
    _cna_gameplay_directory(_scenes "${_project}" sceneDirectory "Scenes")
    _cna_gameplay_directory(_assets "${_project}" assetDirectory "Assets")
    foreach(_directory IN ITEMS "${_scenes}" "${_assets}")
        if(IS_DIRECTORY "${_root}/${_directory}")
            install(DIRECTORY "${_root}/${_directory}/" DESTINATION "${_directory}" ${_kept_back})
        endif()
    endforeach()
    if(EXISTS "${_root}/Settings/Input.json")
        install(FILES "${_root}/Settings/Input.json" DESTINATION Settings)
    endif()
    # What the game is made of asks for no more than this.
    install(DIRECTORY "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../../share/licenses/" DESTINATION Licenses
        PATTERN "stb" EXCLUDE)  # In the public domain.
    foreach(_runtime IN ITEMS CNA::Shared SDL3::SDL3-shared SDL3_mixer::SDL3_mixer-shared)
        if(TARGET ${_runtime} AND NOT CMAKE_CROSSCOMPILING)
            get_target_property(_imported ${_runtime} IMPORTED)
            if(_imported)
                install(IMPORTED_RUNTIME_ARTIFACTS ${_runtime} LIBRARY DESTINATION . RUNTIME DESTINATION .)
                # `cmake --install --strip` leaves imported files as they are.
                if(CMAKE_STRIP AND NOT WIN32)
                    install(CODE "if(CMAKE_INSTALL_DO_STRIP)
    execute_process(COMMAND \"${CMAKE_STRIP}\" --strip-unneeded \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/$<TARGET_FILE_NAME:${_runtime}>\")
endif()")
                endif()
            else()
                install(FILES "$<TARGET_FILE:${_runtime}>" DESTINATION .)
            endif()
        endif()
    endforeach()

    # What the last installation of this build wrote to the same place and this one did not: an asset
    # that was renamed or deleted since. Files that came from elsewhere are in no such list and stay.
    install(CODE "set(_cna_written \"${CMAKE_BINARY_DIR}/install_manifest.txt\")")
    install(CODE [=[
# The list has whole paths, whatever `--prefix` was given.
get_filename_component(_cna_prefix "${CMAKE_INSTALL_PREFIX}" ABSOLUTE)
if(EXISTS "${_cna_written}")
    file(STRINGS "${_cna_written}" _cna_before ENCODING UTF-8)
    foreach(_cna_file IN LISTS _cna_before)
        string(FIND "${_cna_file}" "${_cna_prefix}/" _cna_at)
        list(FIND CMAKE_INSTALL_MANIFEST_FILES "${_cna_file}" _cna_kept)
        if(_cna_at EQUAL 0 AND _cna_kept EQUAL -1 AND EXISTS "$ENV{DESTDIR}${_cna_file}")
            message(STATUS "Removing: $ENV{DESTDIR}${_cna_file}")
            file(REMOVE "$ENV{DESTDIR}${_cna_file}")
        endif()
    endforeach()
endif()
]=])
endfunction()
