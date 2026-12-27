# SPDX-License-Identifier: MS-PL
#
# How Studio wants CNA to be built. Defaults of the cache, not orders: `-D` on the command line and
# what a build directory already has go before them. CNA's own defaults are for those who work on CNA: its
# tests, its examples, its servers, and one renderer.

set(_cna_choices
    "CNA_BUILD_TESTS|BOOL|OFF"
    "CNA_BUILD_EXAMPLES|BOOL|OFF"
    "CNA_ENABLE_NET|BOOL|OFF"
    "CNA_ENABLE_GAMER_SERVICES|BOOL|OFF"
    "CNA_ENABLE_VIDEO|STRING|OFF"
    "CNA_ENABLE_FONT_PIPELINE|STRING|OFF"
    "CNA_ENABLE_WAVEBANK_CODECS|STRING|OFF"
    "CNA_CNAEXT|BOOL|ON"       # Render targets the editor reads back, PBR effects.
    "CNA_DEVICES|BOOL|ON"
    "CNA_INSTALL_CXX|BOOL|ON"  # The SDK.
)
if(EMSCRIPTEN)
    list(APPEND _cna_choices
        "CNA_GRAPHICS_RENDERER|STRING|WEBGL2"
        # SDL for the browser is not the one for this machine.
        "CNA_SDL_PREBUILT_ROOT|PATH|${CMAKE_CURRENT_SOURCE_DIR}/.deps/sdl-prebuilt-web")
elseif(CMAKE_CROSSCOMPILING AND WIN32)
    # Direct3D 9 first. OpenGL for where its driver refuses, as the one of VirtualBox does the textures of CNA 0.3.0:
    # see GameHost.cpp, which starts the game anew with it. The third has no window and is for tests.
    list(APPEND _cna_choices
        "CNA_GRAPHICS_RENDERER|STRING|DIRECTX9"
        "CNA_SDL_PREBUILT_ROOT|PATH|${CMAKE_CURRENT_SOURCE_DIR}/.deps/sdl-prebuilt-windows")
    set(CNA_GRAPHICS_RENDERERS "DIRECTX9;OPENGL33;SOFTWARE" CACHE STRING "Chosen by cna-studio, see cmake/CnaChoices.cmake")
elseif(CMAKE_CROSSCOMPILING)
    list(APPEND _cna_choices "CNA_SDL_PREBUILT_ROOT|PATH|${CMAKE_BINARY_DIR}/sdl-prebuilt")
else()
    list(APPEND _cna_choices
        "CNA_GRAPHICS_RENDERER|STRING|OPENGLES3"
        "CNA_SDL_PREBUILT_ROOT|PATH|${CMAKE_CURRENT_SOURCE_DIR}/.deps/sdl-prebuilt")
    set(CNA_GRAPHICS_RENDERERS "OPENGLES3;SOFTWARE" CACHE STRING "Chosen by cna-studio, see cmake/CnaChoices.cmake")
endif()
foreach(_choice IN LISTS _cna_choices)
    string(REPLACE "|" ";" _parts "${_choice}")
    list(GET _parts 0 _name)
    list(GET _parts 1 _type)
    list(GET _parts 2 _value)
    set(${_name} "${_value}" CACHE ${_type} "Chosen by cna-studio, see cmake/CnaChoices.cmake")
endforeach()
