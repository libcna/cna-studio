cmake_minimum_required(VERSION 3.20)

# The version, in one place. CMake knows numbers only, so what comes before the release is named beside
# them. docs/STATUS.md says what is missing for the beta.
project(CnaStudio
    VERSION 2.0.0
    DESCRIPTION "A visual development environment for CNA games"
    LANGUAGES CXX)
set(CNA_STUDIO_VERSION_STAGE "alpha")
set(CNA_STUDIO_FULL_VERSION "${PROJECT_VERSION}")
if(CNA_STUDIO_VERSION_STAGE)
    string(APPEND CNA_STUDIO_FULL_VERSION "-${CNA_STUDIO_VERSION_STAGE}")
endif()

# C++23 and the "no compiler extensions" stance both match CNA's own root CMakeLists.txt, so that
# the editor and CNA can be compiled into one build tree without fighting over the standard.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------------------------

# Default OFF, deliberately. cna-studio-core, -scene, -assets, -project, -ui and -runtime-bridge
# have no CNA dependency at all, and keeping the default build CNA-free is what makes the editor
# clonable and testable on its own -- with no ../cna checkout, no ../sharp-runtime checkout, no
# GPU and no window. See ANALYSIS.md decision D-03.
option(CNA_STUDIO_WITH_CNA "Build what draws: the editor, the gameplay runtime and the players (needs CNA)" OFF)

option(CNA_STUDIO_BUILD_EDITOR "Build the CNAUI editor, cna-studio-editor (needs CNA_STUDIO_WITH_CNA)" ON)
set(CNA_STUDIO_CNAUI_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.deps/cna-ui" CACHE PATH "CNAUI source checkout")
option(CNA_STUDIO_BUILD_TESTS "Build the cna-studio test suite" ON)
set(CNA_STUDIO_JOLT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.deps/jolt" CACHE PATH "Jolt Physics source checkout")

# Games run where Studio does not.
set(_sdk_only OFF)
if(CMAKE_CROSSCOMPILING)
    set(_sdk_only ON)
endif()
option(CNA_STUDIO_GAME_SDK_ONLY "Nothing but what games are linked with: no Studio, no tests" ${_sdk_only})

option(CNA_STUDIO_REQUIRE_PINNED "Refuse dependencies that are not exactly the tested ones; for a release" OFF)
option(CNA_STUDIO_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

set(CNA_STUDIO_CNA_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.deps/cna"
    CACHE PATH "Path to the CNA checkout, used when CNA_STUDIO_WITH_CNA is ON")
set(CNA_STUDIO_ENGINE_ROOT "${CNA_STUDIO_CNA_ROOT}/../cna-engine"
    CACHE PATH "Path to the CNA Engine checkout, used when CNA_STUDIO_WITH_CNA is ON")

# ---------------------------------------------------------------------------------------------
# Shared compile settings
# ---------------------------------------------------------------------------------------------

include(cmake/StudioDependencyCheck.cmake)

add_library(cna-studio-settings INTERFACE)
target_compile_features(cna-studio-settings INTERFACE cxx_std_23)
target_include_directories(cna-studio-settings INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
# Only where it is said, so that another version does not compile everything anew.
set_source_files_properties(src/app/Main.cpp src/editor/EditorWindow.cpp PROPERTIES
    COMPILE_DEFINITIONS CNA_STUDIO_VERSION="${CNA_STUDIO_FULL_VERSION}")

if(MSVC)
    target_compile_options(cna-studio-settings INTERFACE /W4 /permissive-)
    if(CNA_STUDIO_WARNINGS_AS_ERRORS)
        target_compile_options(cna-studio-settings INTERFACE /WX)
    endif()
else()
    target_compile_options(cna-studio-settings INTERFACE -Wall -Wextra -Wpedantic)
    if(CNA_STUDIO_WARNINGS_AS_ERRORS)
        target_compile_options(cna-studio-settings INTERFACE -Werror)
    endif()
endif()

# ---------------------------------------------------------------------------------------------
# Modules
#
# The split mirrors plan.md's module table. It is enforced by what each target links, not by
# convention: cna-studio-core cannot accidentally acquire a UI dependency, because nothing it
# links has one.
# ---------------------------------------------------------------------------------------------

if(CNA_STUDIO_WITH_CNA)
    foreach(_root CNA_STUDIO_CNA_ROOT CNA_STUDIO_ENGINE_ROOT)
        if(NOT EXISTS "${${_root}}/CMakeLists.txt")
            message(FATAL_ERROR
                "CNA_STUDIO_WITH_CNA is ON and ${_root} (${${_root}}) is not a checkout. "
                "tools/fetch-dependencies.sh puts the pinned revisions into .deps/; or configure with "
                "-DCNA_STUDIO_WITH_CNA=OFF for the CNA-free core and its tests.")
        endif()
    endforeach()
    message(STATUS "cna-studio: CNA from ${CNA_STUDIO_CNA_ROOT}, CNA Engine from ${CNA_STUDIO_ENGINE_ROOT}")
    # An executable that uses a shared CNA is linked with -z nocopyreloc, so all of its code must be
    # position independent, whether or not it calls CNA.
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    include(cmake/CnaChoices.cmake)
    add_subdirectory("${CNA_STUDIO_CNA_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/cna")

    set(CNA_ENGINE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(CNA_ENGINE_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(CNA_ENGINE_WITH_EXTENDED OFF CACHE BOOL "" FORCE)
    set(CNA_ENGINE_WITH_ENHANCED_GRAPHICS ON CACHE BOOL "" FORCE)
    set(CNA_ENGINE_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
    set(CNA_ENGINE_INSTALL ON CACHE BOOL "" FORCE)
    add_subdirectory("${CNA_STUDIO_ENGINE_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/cna-engine")

    # CNAUI, which draws the editor. Only its library: its tests and examples are its own business.
    if(CNA_STUDIO_BUILD_EDITOR AND NOT CNA_STUDIO_GAME_SDK_ONLY)
        if(NOT EXISTS "${CNA_STUDIO_CNAUI_ROOT}/CMakeLists.txt")
            message(FATAL_ERROR "CNAUI was not found at '${CNA_STUDIO_CNAUI_ROOT}'. Run tools/fetch-dependencies.sh, or configure with -DCNA_STUDIO_BUILD_EDITOR=OFF.")
        endif()
        set(CNAUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
        set(CNAUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        add_subdirectory("${CNA_STUDIO_CNAUI_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/cna-ui" EXCLUDE_FROM_ALL SYSTEM)
    endif()
endif()

# cna-scene-format -- the document formats, without the editor -- and the gameplay runtime that reads
# them. A shipped game links both, so neither may link anything below; see gameplay/CMakeLists.txt.
# Before the first directory with tests: CTest does not see those added earlier.
enable_testing()
include(cmake/Jolt.cmake)
add_subdirectory(gameplay)
if(CNA_STUDIO_GAME_SDK_ONLY)
    message(STATUS "cna-studio ${CNA_STUDIO_FULL_VERSION}: the game SDK alone, for ${CMAKE_SYSTEM_NAME}")
    return()
endif()

# cna-studio-core -- identity, JSON, reflection metadata, commands, undo.
# Links nothing but the C++ standard library. Every other module depends on this one; it depends
# on none of them, which is what keeps the document model testable in isolation.
add_library(cna-studio-core STATIC
    src/core/CommandHistory.cpp
    src/core/Sha256.cpp
    src/core/StudioJobs.cpp
    src/core/ImageDiff.cpp
    src/core/UserPaths.cpp)
# Threads, for the background job system (STUDIO-30001). PUBLIC because the job system's header is
# part of cna-studio-core's interface, and every target that uses it needs the same flags: on Linux
# a missing -pthread is not a link error, it is a std::system_error at the first thread creation.
find_package(Threads REQUIRED)
target_link_libraries(cna-studio-core PUBLIC cna-studio-settings cna-scene-format Threads::Threads)

# The runtime an exported game carries, embedded the same way the typefaces are and for the same
# reason: a shipped Studio has no source tree beside it, and export must work from the binary alone.
# Embedding from the sources Studio itself compiles is also what stops the exported runtime drifting
# from the writer that produced the scene -- a committed second copy would be free to.
set(CNA_STUDIO_EMBEDDED_RUNTIME_SOURCES "")
foreach(_runtimeFile
        "include/CNA/Studio/Core/Json.hpp|kRuntimeJsonHeader"
        "src/core/Json.cpp|kRuntimeJsonSource"
        "include/CNA/Studio/Core/Uuid.hpp|kRuntimeUuidHeader"
        "src/core/Uuid.cpp|kRuntimeUuidSource"
        "include/CNA/Studio/Runtime/SceneLoader.hpp|kRuntimeSceneLoaderHeader")
    string(REPLACE "|" ";" _parts "${_runtimeFile}")
    list(GET _parts 0 _runtimePath)
    list(GET _parts 1 _runtimeSymbol)

    set(_runtimeInput "${CMAKE_CURRENT_SOURCE_DIR}/${_runtimePath}")
    set(_runtimeOutput "${CMAKE_CURRENT_BINARY_DIR}/generated/${_runtimeSymbol}.cpp")

    add_custom_command(
        OUTPUT "${_runtimeOutput}"
        COMMAND "${CMAKE_COMMAND}"
                -DINPUT=${_runtimeInput}
                -DOUTPUT=${_runtimeOutput}
                -DSYMBOL=${_runtimeSymbol}
                -DNAMESPACE=CNA::Studio::Generated
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedBinary.cmake"
        DEPENDS "${_runtimeInput}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedBinary.cmake"
        COMMENT "Embedding exported runtime source ${_runtimePath}"
        VERBATIM)
    list(APPEND CNA_STUDIO_EMBEDDED_RUNTIME_SOURCES "${_runtimeOutput}")
endforeach()

# cna-studio-scene -- the scene document, its entities, and every undoable scene operation.
add_library(cna-studio-scene STATIC
    src/scene/PrefabCommands.cpp
    src/scene/Tilemap.cpp
    src/scene/SpriteAnimation.cpp
    src/scene/SceneCoordinates.cpp
    src/scene/SceneCommands.cpp
    src/scene/EntityArchetypes.cpp
    src/scene/AssetDrop.cpp
    src/scene/SceneLock.cpp
    src/scene/StudioCamera2D.cpp
    src/scene/StudioCamera3D.cpp
    src/scene/SceneModels.cpp
    src/scene/SceneLighting.cpp
    src/scene/SceneShadows.cpp
    src/scene/SceneDebugView.cpp
    src/scene/SceneSelectionOverlay.cpp
    src/scene/SceneWireframe.cpp
    src/scene/StudioIcons.cpp
    src/scene/MissingReferences.cpp
    src/scene/SceneValidation.cpp
    src/scene/TransformGizmos.cpp
    src/scene/TransformGizmos3D.cpp)
target_link_libraries(cna-studio-scene PUBLIC cna-studio-core)

# cna-studio-assets -- stable asset identity, sidecars, dependency and reimport tracking.
add_library(cna-studio-assets STATIC
    src/assets/AssetCommands.cpp
    src/assets/AssetDependencies.cpp
    src/assets/AssetDocumentCache.cpp
    src/assets/AssetReimport.cpp
    src/assets/AssetShortcuts.cpp
    src/assets/AssetRelink.cpp
    src/assets/AssetWatcher.cpp
    src/assets/AssetImporter.cpp
    src/assets/AssetImporters.cpp
    src/assets/ThumbnailCache.cpp
    src/assets/AudioImport.cpp
    src/assets/FontImport.cpp
    src/assets/ImportJobs.cpp
    src/assets/MaterialPreview.cpp)
target_link_libraries(cna-studio-assets PUBLIC cna-studio-core)

# cna-studio-project -- the .cnaproject format and the backend capability table.
# The C++ language adapter lives under src/project/cpp/, and STUDIO-02085's guard test refuses a
# reference to CMake -- the executable, its cache variables, its CMakeLists.txt -- anywhere else in
# Studio. Everything above that line is language-neutral: the Project Hub, the Build panel, the
# export command and the packaging workflow reach a project's toolchain through
# StudioLanguageAdapter and cannot learn from it what a compiler is.
add_library(cna-studio-project STATIC
    src/project/RendererCatalog.cpp
    src/project/TargetProfile.cpp
    src/project/Project.cpp
    src/project/RecoveryStore.cpp
    src/project/ProjectLock.cpp
    src/project/StudioReveal.cpp
    src/project/BuildDiagnostics.cpp
    src/project/StudioExternalEditor.cpp
    src/project/BuildRunner.cpp
    src/project/LanguageAdapter.cpp
    src/project/ProjectTemplate.cpp
    src/project/ProjectCreation.cpp
    src/project/ProjectValidation.cpp
    src/project/RecentProjects.cpp
    src/project/StudioBuiltInLanguages.cpp
    src/project/ProjectPackaging.cpp
    src/project/cpp/CppLanguage.cpp
    src/project/cpp/CppToolchain.cpp
    src/project/cpp/CppRuntimeSources.cpp
    src/project/cpp/CppProjectExport.cpp
    src/project/cpp/CppGameplayProject.cpp
    ${CNA_STUDIO_EMBEDDED_RUNTIME_SOURCES})
target_link_libraries(cna-studio-project PUBLIC cna-studio-core)

# Where a development build finds the templates that ship with Studio. An installed Studio keeps
# them beside the executable (see studioTemplateSearchPaths); baking the source tree in as well is
# what lets `cna-studio` run out of a build directory offer the same templates a user gets -- and
# what lets CI create and build every one of them with no install step, which is STUDIO-08011.
target_compile_definitions(cna-studio-project PRIVATE
    CNA_STUDIO_TEMPLATE_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/templates")

# cna-studio-ui -- the toolkit-independent UI surface plus its null implementation, and the two
# types that carry data across the toolkit boundary: UiDrawData (geometry out) and UiInputState
# (input in). No panel or plugin may call a toolkit directly; they call this. See ANALYSIS.md
# decisions D-02 and D-14.
add_library(cna-studio-ui STATIC
    src/ui/NullStudioUi.cpp
    src/ui/StudioLog.cpp
    src/ui/UiDrawData.cpp
    src/ui/UiInputState.cpp)
target_link_libraries(cna-studio-ui PUBLIC cna-studio-core)

# cna-studio-workspace -- how the user has arranged and set up Studio: the dock tree, the shortcuts,
# and the files that keep them. No drawing.
add_library(cna-studio-workspace STATIC
    src/ui-core/StudioActionRegistry.cpp
    src/ui-core/StudioDockTree.cpp
    src/ui-core/StudioPreferences.cpp
    src/ui-core/StudioWorkspaceStore.cpp
    src/ui-core/UiRect.cpp)
target_link_libraries(cna-studio-workspace PUBLIC cna-studio-core cna-studio-ui)


# cna-studio-runtime-bridge -- the editor/player wire protocol, its loopback TCP transport, and
# the editor-side process supervisor. Sockets and process spawning are the only platform-specific
# code in this repository; both are contained here.
add_library(cna-studio-runtime-bridge STATIC
    src/runtime-bridge/PlayerProcess.cpp)
target_link_libraries(cna-studio-runtime-bridge PUBLIC cna-studio-core)
if(WIN32)
    target_link_libraries(cna-studio-runtime-bridge PUBLIC ws2_32)
endif()

# cna-studio-player -- the player-side protocol and state machine. Deliberately CNA-free, so the
# whole message-handling surface is unit-testable headless; the CNA-linked half is cna-player's
# own main loop. See ANALYSIS.md decision D-15.
add_library(cna-studio-player STATIC
    src/player/PlayerHost.cpp)
target_link_libraries(cna-studio-player PUBLIC
    cna-studio-scene
    cna-studio-assets
    cna-studio-project
    cna-studio-runtime-bridge)

# cna-studio-plugins -- manifest discovery and validation.
add_library(cna-studio-plugins STATIC
    src/plugins/PluginHost.cpp
    src/plugins/PluginStartup.cpp
    src/plugins/PluginExtensions.cpp)
target_link_libraries(cna-studio-plugins PUBLIC cna-studio-core)

# cna-studio-code -- editing C++: the text of a file, its colours, and the language server. No user
# interface and nothing of a scene, so a hundred thousand lines can be measured without a window.
add_library(cna-studio-code STATIC
    src/code/TextDocument.cpp
    src/code/CodeCursor.cpp
    src/code/CppHighlighter.cpp
    src/code/Breakpoints.cpp
    src/code/DebugAdapter.cpp
    src/code/LanguageServer.cpp
    src/code/ToolProcess.cpp)
target_link_libraries(cna-studio-code PUBLIC cna-studio-core)

# cna-studio-context -- the composition layer: one object holding the open project, the open
# scene, the component registry, the asset database, the undo stack and the selection.
#
# It lives above the other modules rather than inside cna-studio-core precisely because it depends
# on all of them. Putting StudioContext in core would make core depend on scene, and scene already
# depends on core -- a cycle. Keeping the hub in its own module is what lets the dependency graph
# stay acyclic and the layering stay checkable by the build system rather than by review.
add_library(cna-studio-context STATIC
    src/context/StudioContext.cpp
    src/context/GameProfile.cpp
    src/context/GameWorkflow.cpp
    src/context/RendererComparison.cpp
    src/context/StudioAssetReload.cpp
    src/context/ProjectCommands.cpp
    src/context/PrefabWorkflow.cpp
    src/context/StudioRecovery.cpp)
target_link_libraries(cna-studio-context PUBLIC
    cna-studio-code
    cna-studio-scene
    cna-studio-assets
    cna-studio-project
    cna-studio-runtime-bridge
    cna-gameplay-core
    cna-studio-ui)

# cna-studio-editor-core -- what the CNAUI editor does, without its window: the open project and
# scene, the game's workflow, the cameras, picking and gizmos of the scene view.
# The font a first text is given, put into the project with its licence.
set(_defaultFontSources "")
foreach(_file IN ITEMS "IBMPlexSans-Regular.ttf|kDefaultFont" "OFL-IBMPlex.txt|kDefaultFontLicence")
    string(REPLACE "|" ";" _parts "${_file}")
    list(GET _parts 0 _name)
    list(GET _parts 1 _symbol)
    set(_input "${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/${_name}")
    set(_output "${CMAKE_CURRENT_BINARY_DIR}/generated/${_symbol}.cpp")
    add_custom_command(OUTPUT "${_output}"
        COMMAND "${CMAKE_COMMAND}" -DINPUT=${_input} -DOUTPUT=${_output} -DSYMBOL=${_symbol}
                -DNAMESPACE=CNA::Studio::Generated -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedBinary.cmake"
        DEPENDS "${_input}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedBinary.cmake" VERBATIM)
    list(APPEND _defaultFontSources "${_output}")
endforeach()

add_library(cna-studio-editor-core STATIC
    ${_defaultFontSources}
    src/editor/CodeWorkspace.cpp
    src/editor/EditorSession.cpp
    src/editor/SceneViewport.cpp
    src/editor/SessionAssets.cpp)
target_link_libraries(cna-studio-editor-core PUBLIC cna-studio-context cna-studio-code cna-studio-workspace)

# cna-studio-editor -- the editor itself: CNAUI's nodes round a picture that the gameplay runtime
# draws. The window is a library of its own so that tests can hold it.
if(CNA_STUDIO_WITH_CNA AND CNA_STUDIO_BUILD_EDITOR)
    find_package(SDL3 CONFIG REQUIRED)  # The one CNA found: SDL3_DIR is in the cache.
    add_library(cna-studio-editor-window STATIC
        src/editor/WindowEvents.cpp
        src/editor/CodePane.cpp
        src/editor/CodeView.cpp
        src/editor/DebugPane.cpp
        src/editor/EditorGame.cpp
        src/editor/AssetPane.cpp
        src/editor/DockArea.cpp
        src/editor/EditorWindow.cpp
        src/editor/InspectorAssets.cpp
        src/editor/Inspector.cpp
        src/editor/PluginPane.cpp
        src/editor/ProfilerPane.cpp
        src/editor/Style.cpp
        src/editor/ViewPainter.cpp)
    target_include_directories(cna-studio-editor-window PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/editor")
    target_link_libraries(cna-studio-editor-window PUBLIC cna-studio-editor-core cna-studio-workspace cna-gameplay cnaui::cna cnaui::controls
        PRIVATE SDL3::SDL3)
    add_executable(cna-studio-editor src/editor/Main.cpp)
    target_link_libraries(cna-studio-editor PRIVATE cna-studio-editor-window cna-studio-plugins)
    # A plugin finds Studio's functions in the program that loads it, as with cna-studio below.
    set_target_properties(cna-studio-editor PROPERTIES ENABLE_EXPORTS ON)

    # Plays the projects that have no code of their own, those of Studio 1.0.
    add_executable(cna-scene-player src/scene-player/Main.cpp)
    target_link_libraries(cna-scene-player PRIVATE cna-gameplay)
    add_dependencies(cna-studio-editor cna-scene-player)

    # Studio to take away: build/package/cna-studio. The editor uses the libraries of the SDK that lies
    # beside it. A component of its own, so that `cmake --install` alone still makes only the SDK.
    set_target_properties(cna-studio-editor cna-scene-player PROPERTIES INSTALL_RPATH "$ORIGIN/../sdk/lib")
    install(TARGETS cna-studio-editor cna-scene-player RUNTIME DESTINATION bin COMPONENT cna-studio EXCLUDE_FROM_ALL)
    install(DIRECTORY templates DESTINATION share/cna-studio COMPONENT cna-studio EXCLUDE_FROM_ALL)
    install(FILES LICENSE THIRD_PARTY_NOTICES.md docs/WRITING-GAMES.md "${CMAKE_BINARY_DIR}/dependencies.txt" DESTINATION share/doc/cna-studio
        COMPONENT cna-studio EXCLUDE_FROM_ALL)
    add_custom_target(cna-studio-package
        COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tools/package-studio.sh" "${CMAKE_BINARY_DIR}"
        DEPENDS cna-studio-editor cna-scene-player
        COMMENT "Making ${CMAKE_BINARY_DIR}/package/cna-studio"
        VERBATIM)
endif()

# ---------------------------------------------------------------------------------------------
# cna-studio -- makes, checks and exports projects, without a window
# ---------------------------------------------------------------------------------------------

add_executable(cna-studio src/app/Main.cpp)
target_link_libraries(cna-studio PRIVATE cna-studio-context)

# ---------------------------------------------------------------------------------------------
# scene-loader-demo
#
# What a shipped game does with a scene the editor produced (plan.md ED-250). It is also the
# loader's integration test: it opens a real device, loads examples/HelloSprites, checks the world
# transforms against what the editor's own code produces, and draws a frame.
#
# Only built with CNA, because that is the only configuration in which a game exists at all.
# ---------------------------------------------------------------------------------------------

if(CNA_STUDIO_WITH_CNA)
    add_executable(scene-loader-demo examples/SceneLoaderDemo/Main.cpp)

    # The loader is header-only and needs exactly what its documentation claims: CNA's public API
    # and cna-studio-core. If this ever needs more, the claim has stopped being true.
    target_link_libraries(scene-loader-demo PRIVATE cna-studio-core CNA)
endif()

# ---------------------------------------------------------------------------------------------
# cna-player -- the other end of the bridge, for tests: speaks the whole protocol and draws nothing, so
# it needs no CNA. Games, and cna-scene-player, bring the gameplay runtime's own.
# ---------------------------------------------------------------------------------------------

add_executable(cna-player src/player/Main.cpp)
target_link_libraries(cna-player PRIVATE cna-studio-player)

# ---------------------------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------------------------

if(CNA_STUDIO_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

message(STATUS "cna-studio ${CNA_STUDIO_FULL_VERSION}")
message(STATUS "  with CNA     : ${CNA_STUDIO_WITH_CNA}")
message(STATUS "  tests        : ${CNA_STUDIO_BUILD_TESTS}")

# CNA hands -fPIC to whatever links it directly. These reach it through a private dependency, and
# CMake compiles an executable's own objects with -fPIE, which still copies symbols out of a library.
if(CNA_STUDIO_WITH_CNA AND NOT MSVC)
    foreach(_executable cna-studio cna-player cna-studio-tests cna-studio-core-e2e)
        if(TARGET ${_executable})
            target_compile_options(${_executable} PRIVATE -fPIC)
        endif()
    endforeach()
endif()
