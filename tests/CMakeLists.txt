# SPDX-License-Identifier: MS-PL
#
# One binary rather than one per module: the suite is fast, and a single binary keeps
# `ctest --output-on-failure` output readable. Individual suites are registered separately so a
# failure names the area rather than just "CnaStudioTests".

add_executable(cna-studio-tests
    TestMain.cpp
    CoreTests.cpp
    GameplayProjectTests.cpp
    CodeEditingTests.cpp
    CodeCursorTests.cpp
    DebugAdapterTests.cpp
    GameProfileTests.cpp
    EditorAssetTests.cpp
    CodeWorkspaceTests.cpp
    EditorSessionTests.cpp
    NumberTextTests.cpp
    SceneTests.cpp
    CommandTests.cpp
    ProjectAndAssetTests.cpp
    ModelImportTests.cpp
    PluginHostTests.cpp
    UiDrawDataTests.cpp
    StudioShellTests.cpp
    StudioDockTests.cpp
    StudioFileWriteTests.cpp
    PartialFileTests.cpp
    DeterministicOutputTests.cpp
    UndoStabilityTests.cpp
    StudioTargetProfileTests.cpp
    ProjectExportTests.cpp
    StudioLanguageAdapterTests.cpp
    StudioProjectHubTests.cpp
    BuildDiagnosticTests.cpp
    StudioSelectionOverlayTests.cpp
    StudioExternalEditorTests.cpp
    StudioWorkspaceStoreTests.cpp
    StudioRecoveryTests.cpp
    StudioLogPanelTests.cpp
    StudioOutlinerPanelTests.cpp
    StudioDetailsPanelTests.cpp
    StudioMaterialEditorTests.cpp
    StudioShellActionTests.cpp
    StudioContentBrowserTests.cpp
    AssetDependencyTests.cpp
    StudioJobTests.cpp
    AssetImporterTests.cpp
    AudioImportTests.cpp
    FontImportTests.cpp
    ImportJobTests.cpp
    EnvironmentMapTests.cpp
    TextureImportTests.cpp
    ImageDecodeTests.cpp
    Sha256Tests.cpp
    ThumbnailCacheTests.cpp
    ThirdPartyProvenanceTests.cpp
    StudioLargeProjectTests.cpp
    StudioPlayerInputTests.cpp
    StudioPreferencesTests.cpp
    StudioAssetReloadTests.cpp
    StudioStatusBarTests.cpp
    StudioSavedLayoutTests.cpp
    StudioFloatingPanelTests.cpp
    StudioVisualQualityTests.cpp
    StudioNativeParityTests.cpp
    ArchitectureGuardTests.cpp
    ServiceBoundaryGuardTests.cpp
    StudioInteractionTests.cpp
    PlayerTests.cpp
    ViewportTests.cpp)

# A *real* shared library for ED-411's loading tests. Nothing about dlopen, symbol resolution,
# cross-runtime allocation or unload order can be checked against a test double -- a double would
# exercise the host's bookkeeping and none of the things that actually break.
#
# It links **none** of the editor's libraries, and that is the important part rather than a way
# around a linker error. A plugin that statically linked cna-studio-core would get its own copy of
# every registry and every global in it, so the component it registered would go into a
# ComponentRegistry the editor has never heard of -- and the failure would look like "initialize()
# ran and nothing happened". Instead it includes the headers and leaves the symbols undefined, and
# the host resolves them at load time from its own exported symbols. That is what ENABLE_EXPORTS on
# the test executable is for, and it is the same arrangement a real plugin has to use.
add_library(cna-studio-test-plugin MODULE plugin/TestPlugin.cpp)
target_link_libraries(cna-studio-test-plugin PRIVATE cna-studio-settings)
target_link_options(cna-studio-test-plugin PRIVATE "LINKER:--allow-shlib-undefined")
set_target_properties(cna-studio-tests PROPERTIES ENABLE_EXPORTS ON)
set_target_properties(cna-studio-test-plugin PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins/testplugin"
    PREFIX "")

# The manifest beside it, written at configure time so the test has a directory to discover.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/plugins/testplugin/plugin.json"
"{\n"
"  \"id\": \"org.openeggbert.testplugin\",\n"
"  \"name\": \"Test Plugin\",\n"
"  \"version\": \"1.0.0\",\n"
"  \"editorApiVersion\": 1,\n"
"  \"library\": \"cna-studio-test-plugin${CMAKE_SHARED_MODULE_SUFFIX}\"\n"
"}\n")

add_dependencies(cna-studio-tests cna-studio-test-plugin)
target_compile_definitions(cna-studio-tests PRIVATE
    CNA_STUDIO_TEST_PLUGIN_DIR="${CMAKE_CURRENT_BINARY_DIR}/plugins")

# What DebugAdapterTests debugs. Always as a debugger likes it, and without the sanitizers, whose leak
# check refuses to work under one.
add_executable(cna-studio-test-debugged debugged/Debugged.cpp)
target_compile_options(cna-studio-test-debugged PRIVATE -g -O0 -fno-sanitize=all)
target_link_options(cna-studio-test-debugged PRIVATE -fno-sanitize=all)
add_dependencies(cna-studio-tests cna-studio-test-debugged)
target_compile_definitions(cna-studio-tests PRIVATE
    CNA_STUDIO_TEST_DEBUGGED="$<TARGET_FILE:cna-studio-test-debugged>"
    CNA_STUDIO_TEST_DEBUGGED_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/debugged/Debugged.cpp")

# The architecture guard tests scan the source tree, so they must be told where it is rather than
# guessing from the test binary's location -- a guess that silently finds nothing would make every
# guard pass vacuously.
target_compile_definitions(cna-studio-tests PRIVATE
    CNA_STUDIO_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/..")

target_include_directories(cna-studio-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../gameplay/tests")
target_link_libraries(cna-studio-tests PRIVATE
    cna-studio-code
    cna-studio-editor-core
    cna-studio-context
    cna-studio-plugins
    cna-studio-runtime-bridge
    cna-studio-player)

# PlayerTests spawns the real cna-player binary, so it must exist before the suite runs -- and
# the suite must know where it landed. A generator expression over the real target is exact;
# guessing from the test binary's own directory would silently turn the end-to-end bridge test
# into a no-op that always passes.
add_dependencies(cna-studio-tests cna-player)
target_compile_definitions(cna-studio-tests PRIVATE
    CNA_STUDIO_TEST_PLAYER_DIR="$<TARGET_FILE_DIR:cna-player>")

if(CNA_STUDIO_WITH_CNA AND EXISTS "${CNA_STUDIO_CNA_ROOT}/cmake/RendererSelection.cmake")
    target_compile_definitions(cna-studio-tests PRIVATE
        CNA_STUDIO_TEST_CNA_ROOT="${CNA_STUDIO_CNA_ROOT}")
endif()

# One process per shard, so `ctest -j` runs them side by side. Every case is in exactly one shard.
# Each shard has a temporary directory of its own: cases that use a fixed name below
# temp_directory_path() would otherwise meet a neighbour's files.
set(CNA_STUDIO_TEST_SHARDS 8)
set(_cna_studio_test_shard_names "")
foreach(_shard RANGE 1 ${CNA_STUDIO_TEST_SHARDS})
    set(_shardTmp "${CMAKE_CURRENT_BINARY_DIR}/tmp/shard-${_shard}")
    file(MAKE_DIRECTORY "${_shardTmp}")
    add_test(NAME CnaStudioTests-${_shard}
        COMMAND cna-studio-tests --shard=${_shard}/${CNA_STUDIO_TEST_SHARDS})
    set_tests_properties(CnaStudioTests-${_shard} PROPERTIES ENVIRONMENT "TMPDIR=${_shardTmp}")
    list(APPEND _cna_studio_test_shard_names CnaStudioTests-${_shard})
endforeach()
# 120s stopped being enough the moment the suite's own growth met ASan's overhead -- 1424 cases
# ran clean at 130s under it, over the old ceiling for no reason a hang would produce. Loosened
# rather than left to flake on the next few tasks that add their own tests.
#
# And loosened again for the same reason, at 1800 cases: the sanitizer leg measured 313s on the
# development host -- clean, every case passing -- against a 300s ceiling. A timeout that trips on
# a suite that passed is a red leg that says nothing, and it trips first on the slowest machine
# rather than on the one with the defect. The point of this number is to catch a *hang*, which is
# unbounded and which 900s separates from slowness just as well as 300s did when the suite was a
# quarter of the size.
set_tests_properties(${_cna_studio_test_shard_names} PROPERTIES TIMEOUT 900)

# The command line, without a window.
set(_hello "${CMAKE_CURRENT_SOURCE_DIR}/../examples/HelloSprites/HelloSprites.cnaproject")
add_test(NAME CnaStudioHelp COMMAND cna-studio --help)
add_test(NAME CnaStudioVersion COMMAND cna-studio --version)
add_test(NAME CnaStudioListsTemplates COMMAND cna-studio --list-templates)
set_tests_properties(CnaStudioListsTemplates PROPERTIES PASS_REGULAR_EXPRESSION "game-3d\t")
add_test(NAME CnaStudioChecksAProject COMMAND cna-studio "--project=${_hello}" --check)
set_tests_properties(CnaStudioChecksAProject PROPERTIES PASS_REGULAR_EXPRESSION "scene 'Level01' with 5 entities")
add_test(NAME CnaStudioRejectsAnUnknownOption COMMAND cna-studio --view=isometric)
add_test(NAME CnaStudioRejectsAProjectItCannotOpen COMMAND cna-studio --project=/definitely/not/here/Missing.cnaproject --check)
add_test(NAME CnaStudioSaysWhereTheEditorIs COMMAND cna-studio)
set_tests_properties(CnaStudioRejectsAnUnknownOption CnaStudioRejectsAProjectItCannotOpen CnaStudioSaysWhereTheEditorIs PROPERTIES WILL_FAIL TRUE)
add_test(NAME CnaPlayerHelp COMMAND cna-player --help)

if(CNA_STUDIO_WITH_CNA)
    # How many compile jobs the standalone export test gives the exported project's own build. It
    # builds CNA from source, so the default is generous; lower it on a machine where a second
    # full-throttle build alongside this one would thrash.
    set(CNA_STUDIO_EXPORT_TEST_JOBS "3" CACHE STRING
        "Parallel jobs for the standalone export test's build of the exported project")

    # Where the ctests that need a real graphics context find one. Declared here rather than
    # inside one of the blocks below because more than one of them needs it.
    #
    # By default on a virtual screen that CTest starts and stops itself. The default used to be `:0`,
    # which is the desktop of whoever runs the suite. CI names the one it has started.
    set(CNA_STUDIO_TEST_DISPLAY "" CACHE STRING
        "DISPLAY used by cna-studio ctests that need a real graphics context; empty for a private Xvfb")
    if(CNA_STUDIO_TEST_DISPLAY STREQUAL "")
        find_program(CNA_STUDIO_XVFB Xvfb)
        if(NOT CNA_STUDIO_XVFB)
            message(WARNING "Xvfb was not found, so the ctests that open windows will fail. Install it, or name a display with CNA_STUDIO_TEST_DISPLAY.")
        endif()
        # A number of its own for every build directory, far from those that sessions take.
        string(MD5 _displayNumber "${CMAKE_BINARY_DIR}")
        string(SUBSTRING "${_displayNumber}" 0 4 _displayNumber)
        math(EXPR _displayNumber "2000 + 0x${_displayNumber} % 50000")
        set(CNA_STUDIO_TEST_DISPLAY ":${_displayNumber}")
        foreach(_action start stop)
            add_test(NAME CnaStudioTestDisplay_${_action}
                COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/../tools/test-display.sh"
                    ${_action} ${_displayNumber} "${CMAKE_CURRENT_BINARY_DIR}")
        endforeach()
        set_tests_properties(CnaStudioTestDisplay_start PROPERTIES FIXTURES_SETUP cna-studio-display TIMEOUT 30)
        set_tests_properties(CnaStudioTestDisplay_stop PROPERTIES FIXTURES_CLEANUP cna-studio-display TIMEOUT 30)
    endif()

    # How a windowed case gets a surface, decided once.
    #
    # SOFTWARE and HEADLESS rasterise on the CPU and are happy with SDL's dummy video driver, which
    # needs no display at all. Every other renderer needs a real one: SDL's dummy driver has no GL,
    # no Vulkan and no surface, and a case that asks for `dummy` on OPENGL4 does not fall back --
    # it throws "OpenGL support is either not configured in SDL or not available in current SDL
    # video driver (dummy)" and the run aborts.
    #
    # Spelled out in one variable because it was spelled out in eleven places, and the eleventh was
    # the one that had not been updated: CnaStudioNativeShellDoesNotModifyTheProject asked for the
    # dummy driver unconditionally and failed the moment a renderer that needs a display existed.
    if(CNA_GRAPHICS_RENDERER STREQUAL "SOFTWARE" OR CNA_GRAPHICS_RENDERER STREQUAL "HEADLESS"
       OR CNA_GRAPHICS_RENDERER STREQUAL "STUB")
        set(CNA_STUDIO_TEST_SURFACE "SDL_VIDEODRIVER=dummy")
    else()
        set(CNA_STUDIO_TEST_SURFACE "DISPLAY=${CNA_STUDIO_TEST_DISPLAY};LIBGL_ALWAYS_SOFTWARE=1")
    endif()

    # The invariant the whole product rests on, checked by doing it: export the example project
    # into an empty directory, configure it with nothing but CMake and a CNA checkout, compile it,
    # and run it. Studio is not consulted after the export, so this needs no host session and runs
    # on every renderer, modern-capable or not.
    #
    # An expensive test -- it builds CNA -- and it earns its cost. Every failure of this invariant
    # found so far has been one that reading the exported tree could not have caught: CNA's video
    # option is tri-state, so the boolean ON Studio passed made an exported game require FFmpeg;
    # and CNA builds its own tests and examples by default from a subdirectory, so the configure
    # failed before a line of the game compiled. Both looked correct on paper.
    #
    # Labelled, so a developer iterating on the UI can exclude it with -LE slow and CI cannot.
    add_test(NAME CnaStudioStandaloneExport
        COMMAND "${CMAKE_COMMAND}"
            "-DSTUDIO=$<TARGET_FILE:cna-studio>"
            "-DPROJECT_FILE=${CMAKE_CURRENT_SOURCE_DIR}/../examples/HelloSprites/HelloSprites.cnaproject"
            "-DCNA_ROOT=${CNA_STUDIO_CNA_ROOT}"
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/standalone-export"
            "-DRENDERER=${CNA_GRAPHICS_RENDERER}"
            "-DJOBS=${CNA_STUDIO_EXPORT_TEST_JOBS}"
            "-DGENERATOR=${CMAKE_GENERATOR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/StandaloneExportTest.cmake")
    set_tests_properties(CnaStudioStandaloneExport PROPERTIES
        LABELS "slow"
        TIMEOUT 5400)
    set_property(TEST CnaStudioStandaloneExport
                 APPEND PROPERTY RESOURCE_LOCK cna-studio-heavy-build)

    if(CNA_GRAPHICS_RENDERER STREQUAL "SOFTWARE" OR CNA_GRAPHICS_RENDERER STREQUAL "HEADLESS")
        set_tests_properties(CnaStudioStandaloneExport PROPERTIES
            ENVIRONMENT "SDL_VIDEODRIVER=dummy")
    else()
        set_property(TEST CnaStudioStandaloneExport APPEND PROPERTY LABELS "needs-display")
        set_tests_properties(CnaStudioStandaloneExport PROPERTIES
            ENVIRONMENT "DISPLAY=${CNA_STUDIO_TEST_DISPLAY};LIBGL_ALWAYS_SOFTWARE=1")
    endif()

    # `plan.md` CORE-10 -- the whole Core workflow, once, in order.
    #
    # Its own executable because it compiles CNA. The unit suite runs in a minute and a half and a
    # case that took five would make it something people stop running; this one holds the same
    # resource lock as the template builds, for the same reason they hold it.
    #
    # What it adds that nothing else has is the *sequence*. Every one of the eleven steps has
    # thorough cases of its own and the walk had none, which is how a product passes its whole
    # suite and cannot be used.
    add_executable(cna-studio-core-e2e CoreWorkflowE2E.cpp)
    target_link_libraries(cna-studio-core-e2e PRIVATE
        cna-studio-context
        cna-studio-project
        cna-studio-scene
        cna-studio-assets
        cna-studio-player
        cna-studio-core
        cna-studio-settings)
    add_dependencies(cna-studio-core-e2e cna-player)

    # Fewer jobs than the export tests use, and deliberately conservative. This one compiles CNA
    # *and* is the case a maintainer runs on whatever machine they have; a build killed for memory
    # reports as a failure with no diagnostic in it, which would send them looking at Studio.
    set(CNA_STUDIO_CORE_WORKFLOW_JOBS "2" CACHE STRING
        "Parallel compile jobs for the Core workflow end-to-end test")

    add_test(NAME CnaStudioCoreWorkflow
        COMMAND cna-studio-core-e2e
            "--cna-root=${CNA_STUDIO_CNA_ROOT}"
            "--work-dir=${CMAKE_CURRENT_BINARY_DIR}/core-workflow"
            "--player-dir=$<TARGET_FILE_DIR:cna-player>"
            "--renderer=$<LOWER_CASE:${CNA_GRAPHICS_RENDERER}>"
            "--jobs=${CNA_STUDIO_CORE_WORKFLOW_JOBS}")
    set_tests_properties(CnaStudioCoreWorkflow PROPERTIES
        LABELS "slow"
        TIMEOUT 5400
        ENVIRONMENT "SDL_VIDEODRIVER=dummy")
    set_property(TEST CnaStudioCoreWorkflow
                 APPEND PROPERTY RESOURCE_LOCK cna-studio-heavy-build)

    # Every template, created and built (plan.md STUDIO-08011). One CTest case per template
    # directory, discovered by globbing `templates/` rather than by a list here -- STUDIO-08005's
    # acceptance is that adding a template does not require changing Studio, and a list of test
    # names in this file would be exactly the change it forbids.
    #
    # `CONFIGURE_DEPENDS` so a template added without re-running CMake by hand still gets a case.
    # The glob is over manifests rather than directories: a directory without one is not a template,
    # and the catalogue skips it for the same reason.
    find_program(CNA_STUDIO_XVFB_RUN xvfb-run)
    file(GLOB _templateManifests CONFIGURE_DEPENDS
         "${CMAKE_CURRENT_SOURCE_DIR}/../templates/*/template.json")
    foreach(_manifest IN LISTS _templateManifests)
        get_filename_component(_templateDirectory "${_manifest}" DIRECTORY)
        get_filename_component(_templateId "${_templateDirectory}" NAME)

        # A game on the runtime is run as well: on a screen of its own and drawn by the processor, as the pictures of
        # gameplay/tests are. The others get the display of this suite below.
        file(READ "${_manifest}" _manifestText)
        set(_screen)
        set(_environment "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy")
        if(_manifestText MATCHES "CnaGameplay" AND CNA_STUDIO_XVFB_RUN)
            set(_screen "${CNA_STUDIO_XVFB_RUN}" -a -s "-screen 0 1280x800x24")
            set(_environment "SDL_VIDEODRIVER=x11;SDL_AUDIODRIVER=dummy;LIBGL_ALWAYS_SOFTWARE=1")
        endif()
        add_test(NAME CnaStudioTemplateBuilds_${_templateId}
            COMMAND ${_screen} "${CMAKE_COMMAND}"
                "-DSTUDIO=$<TARGET_FILE:cna-studio>"
                "-DTEMPLATE=${_templateId}"
                "-DCNA_ROOT=${CNA_STUDIO_CNA_ROOT}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/template-build/${_templateId}"
                "-DRENDERER=${CNA_GRAPHICS_RENDERER}"
                "-DJOBS=${CNA_STUDIO_EXPORT_TEST_JOBS}"
                "-DGENERATOR=${CMAKE_GENERATOR}"
                "-DGAME_SDK=${CNA_STUDIO_SDK_DIR}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/TemplateBuildTest.cmake")

        # A game on the runtime compiles in seconds, because its SDK is already built.
        if(_manifestText MATCHES "CnaGameplay")
            set_tests_properties(CnaStudioTemplateBuilds_${_templateId} PROPERTIES
                FIXTURES_REQUIRED cna-game-sdk RESOURCE_LOCK cna-studio-heavy-build TIMEOUT 600
                ENVIRONMENT "${_environment}")
            continue()
        endif()

        set_tests_properties(CnaStudioTemplateBuilds_${_templateId} PROPERTIES
            LABELS "slow"
            TIMEOUT 5400)

        if(CNA_GRAPHICS_RENDERER STREQUAL "SOFTWARE" OR CNA_GRAPHICS_RENDERER STREQUAL "HEADLESS")
            set_tests_properties(CnaStudioTemplateBuilds_${_templateId} PROPERTIES
                ENVIRONMENT "SDL_VIDEODRIVER=dummy")
        else()
            set_property(TEST CnaStudioTemplateBuilds_${_templateId}
                         APPEND PROPERTY LABELS "needs-display")
            set_tests_properties(CnaStudioTemplateBuilds_${_templateId} PROPERTIES
                ENVIRONMENT "DISPLAY=${CNA_STUDIO_TEST_DISPLAY};LIBGL_ALWAYS_SOFTWARE=1")
        endif()

        # They all build CNA into their own tree, so running four at once on a small machine is how
        # a CI job runs out of memory. Serialised against each other and against the export test,
        # which is the same kind of work.
        set_property(TEST CnaStudioTemplateBuilds_${_templateId}
                     APPEND PROPERTY RESOURCE_LOCK cna-studio-heavy-build)
    endforeach()

endif()

if(CNA_STUDIO_WITH_CNA)
    # The scene loader, exercised the way a shipped game would use it: a real device, the real
    # example project, and a check that the world transforms match what the editor's own code
    # produces. A loader that parsed correctly but composed a child's transform differently would
    # put a game's sprites somewhere other than where the editor drew them, and nothing short of
    # comparing two screenshots would show it.
    add_test(NAME CnaSceneLoaderDemo
        COMMAND scene-loader-demo
            --scene=${CMAKE_CURRENT_SOURCE_DIR}/../examples/HelloSprites/Scenes/Level01.cnascene
            --assets=${CMAKE_CURRENT_SOURCE_DIR}/../examples/HelloSprites
            --verbose)

    if(CNA_GRAPHICS_RENDERER STREQUAL "SOFTWARE" OR CNA_GRAPHICS_RENDERER STREQUAL "HEADLESS")
        set_tests_properties(CnaSceneLoaderDemo PROPERTIES
            ENVIRONMENT "SDL_VIDEODRIVER=dummy"
            TIMEOUT 180)
    else()
        set_tests_properties(CnaSceneLoaderDemo PROPERTIES
            ENVIRONMENT "DISPLAY=${CNA_STUDIO_TEST_DISPLAY};LIBGL_ALWAYS_SOFTWARE=1"
            LABELS "needs-display"
            TIMEOUT 180)
    endif()

    # The player of projects without code draws an example.
    if(TARGET cna-scene-player)
        add_test(NAME CnaScenePlayerDraws
            COMMAND cna-scene-player "--project=${_hello}" --frames=20 "--screenshot=${CMAKE_CURRENT_BINARY_DIR}/scene-player.png")
        set_tests_properties(CnaScenePlayerDraws PROPERTIES ENVIRONMENT "${CNA_STUDIO_TEST_SURFACE}" TIMEOUT 60)
    endif()
endif()

# The runtime's side of the product, from outside Studio. The SDK is installed first, from what is
# already built, and both tests compile a small game with it.
if(CNA_STUDIO_WITH_CNA AND UNIX)
    add_test(NAME CnaGameSdkInstalls
        COMMAND "${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}" --target cna-game-sdk --parallel 4)
    set_tests_properties(CnaGameSdkInstalls PROPERTIES
        FIXTURES_SETUP cna-game-sdk RESOURCE_LOCK cna-studio-heavy-build TIMEOUT 1800)

    add_test(NAME CnaGameSdkHeaders COMMAND "${CMAKE_COMMAND}" "-DSCRIPT=${CMAKE_SOURCE_DIR}/gameplay/cmake/SdkHeaders.cmake"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/sdk-headers" -P "${CMAKE_CURRENT_SOURCE_DIR}/SdkHeadersTest.cmake")

    add_executable(cna-studio-game-e2e GameWorkflowE2E.cpp)
    target_link_libraries(cna-studio-game-e2e PRIVATE cna-studio-context cna-studio-settings)
    add_test(NAME CnaStudioGameWorkflow
        COMMAND cna-studio-game-e2e "--work-dir=${CMAKE_SOURCE_DIR}/build-consumer/studio-game-workflow")
    set_tests_properties(CnaStudioGameWorkflow PROPERTIES
        FIXTURES_REQUIRED cna-game-sdk RESOURCE_LOCK cna-studio-heavy-build TIMEOUT 900
        ENVIRONMENT "CNA_GAMEPLAY_SDK=${CNA_STUDIO_SDK_DIR}")

    # Whole games, from their menu to their end.
    foreach(_game IN ITEMS Ember Beacon)
        add_test(NAME CnaExample${_game} COMMAND "${CMAKE_SOURCE_DIR}/tools/verify-example.sh" ${_game} "${CNA_STUDIO_SDK_DIR}")
        set_tests_properties(CnaExample${_game} PROPERTIES FIXTURES_REQUIRED cna-game-sdk RESOURCE_LOCK cna-studio-heavy-build TIMEOUT 600)
    endforeach()

    # Where the SDK for the web was made. Making it takes as long as CNA does, which no test should.
    if(CNA_STUDIO_EMSCRIPTEN_TOOLCHAIN AND EXISTS "${CMAKE_BINARY_DIR}/sdk-web/lib/cmake/CnaGameplay/CnaGameplayConfig.cmake")
        add_test(NAME CnaGameRunsInABrowser COMMAND "${CMAKE_SOURCE_DIR}/tools/verify-web-game.sh" "${CMAKE_BINARY_DIR}/sdk-web")
        foreach(_game IN ITEMS Ember Beacon)
            add_test(NAME CnaExample${_game}InABrowser COMMAND "${CMAKE_SOURCE_DIR}/tools/verify-example.sh" ${_game} "${CMAKE_BINARY_DIR}/sdk-web" web)
        endforeach()
        set_tests_properties(CnaGameRunsInABrowser CnaExampleEmberInABrowser CnaExampleBeaconInABrowser PROPERTIES RESOURCE_LOCK cna-studio-heavy-build TIMEOUT 600)
    endif()

    # The same for Windows, where Wine can play it.
    find_program(CNA_STUDIO_WINE wine)
    if(CNA_STUDIO_MINGW AND CNA_STUDIO_WINE AND EXISTS "${CMAKE_BINARY_DIR}/sdk-windows/lib/cmake/CnaGameplay/CnaGameplayConfig.cmake")
        set(CNA_STUDIO_WINEPREFIX "" CACHE PATH "A Wine prefix for the test of a game for Windows; without one it makes its own")
        add_test(NAME CnaGameRunsInWine COMMAND "${CMAKE_SOURCE_DIR}/tools/verify-windows-game.sh" "${CMAKE_BINARY_DIR}/sdk-windows")
        foreach(_game IN ITEMS Ember Beacon)
            add_test(NAME CnaExample${_game}InWine COMMAND "${CMAKE_SOURCE_DIR}/tools/verify-example.sh" ${_game} "${CMAKE_BINARY_DIR}/sdk-windows" windows)
        endforeach()
        set_tests_properties(CnaGameRunsInWine CnaExampleEmberInWine CnaExampleBeaconInWine PROPERTIES RESOURCE_LOCK cna-studio-heavy-build TIMEOUT 600
            ENVIRONMENT "CNA_STUDIO_WINEPREFIX=${CNA_STUDIO_WINEPREFIX}")
    endif()

    find_program(CNA_STUDIO_BWRAP bwrap)
    find_program(CNA_STUDIO_XVFB_RUN xvfb-run)
    if(CNA_STUDIO_BWRAP AND CNA_STUDIO_XVFB_RUN)
        add_test(NAME CnaGameRunsWithoutStudio
            COMMAND "${CMAKE_SOURCE_DIR}/tools/verify-standalone-game.sh" "${CNA_STUDIO_SDK_DIR}")
        set_tests_properties(CnaGameRunsWithoutStudio PROPERTIES
            FIXTURES_REQUIRED cna-game-sdk RESOURCE_LOCK cna-studio-heavy-build TIMEOUT 600)
    endif()
endif()

# The new editor's window, driven by a pointer and a keyboard. Each run has a screen of its own.
find_program(CNA_STUDIO_XVFB_RUN xvfb-run)
find_package(X11 QUIET)
if(TARGET cna-studio-editor-window AND CNA_STUDIO_XVFB_RUN AND X11_XTest_FOUND)
    add_executable(cna-studio-editor-e2e EditorWindowE2E.cpp)
    target_link_libraries(cna-studio-editor-e2e PRIVATE cna-studio-editor-window X11::X11 X11::Xtst)
    target_compile_definitions(cna-studio-editor-e2e PRIVATE CNA_STUDIO_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/.."
        CNA_STUDIO_TEST_PLUGIN_DIR="${CMAKE_CURRENT_BINARY_DIR}/plugins"
        CNA_STUDIO_TEST_EDITOR="$<TARGET_FILE:cna-studio-editor>")
    target_link_libraries(cna-studio-editor-e2e PRIVATE cna-studio-plugins)
    set_target_properties(cna-studio-editor-e2e PROPERTIES ENABLE_EXPORTS ON)
    add_dependencies(cna-studio-editor-e2e cna-studio-test-plugin)
    add_dependencies(cna-studio-editor-e2e cna-scene-player cna-studio-editor)
    # OPENGLES3 only: CNA's SOFTWARE renderer opens no window.
    foreach(_scenario editing assets upkeep layout recovery code tiles plugins leaving old)
        add_test(NAME CnaStudioEditor_${_scenario}
            COMMAND "${CNA_STUDIO_XVFB_RUN}" -a -s "-screen 0 1440x900x24"
                "$<TARGET_FILE:cna-studio-editor-e2e>" ${_scenario} --graphics=OPENGLES3
                "--work-dir=${CMAKE_CURRENT_BINARY_DIR}/editor-e2e-${_scenario}" "--examples=${CMAKE_SOURCE_DIR}/examples")
        set_tests_properties(CnaStudioEditor_${_scenario} PROPERTIES TIMEOUT 240 ENVIRONMENT "SDL_VIDEODRIVER=x11;SDL_AUDIODRIVER=dummy;LIBGL_ALWAYS_SOFTWARE=1")
    endforeach()
    # The same hands on a screen whose desktop is set to 200 %.
    foreach(_scenario editing assets layout)
        add_test(NAME CnaStudioEditor_${_scenario}_at_200
            COMMAND "${CNA_STUDIO_XVFB_RUN}" -a -s "-screen 0 2880x1800x24"
                "$<TARGET_FILE:cna-studio-editor-e2e>" ${_scenario} --graphics=OPENGLES3
                "--work-dir=${CMAKE_CURRENT_BINARY_DIR}/editor-e2e-${_scenario}-200" "--examples=${CMAKE_SOURCE_DIR}/examples")
        set_tests_properties(CnaStudioEditor_${_scenario}_at_200 PROPERTIES TIMEOUT 300
            ENVIRONMENT "SDL_VIDEODRIVER=x11;SDL_AUDIODRIVER=dummy;LIBGL_ALWAYS_SOFTWARE=1;SDL_VIDEO_X11_SCALING_FACTOR=2")
    endforeach()
    if(TARGET cna-studio-game-e2e)
        if(CNA_STUDIO_BWRAP)
            add_test(NAME CnaStudioPackageMakes
                COMMAND "${CMAKE_SOURCE_DIR}/tools/package-studio.sh" "${CMAKE_BINARY_DIR}")
            set_tests_properties(CnaStudioPackageMakes PROPERTIES
                FIXTURES_REQUIRED cna-game-sdk FIXTURES_SETUP cna-studio-package RESOURCE_LOCK cna-studio-heavy-build TIMEOUT 300)
            add_test(NAME CnaStudioPackageRunsAlone
                COMMAND "${CMAKE_SOURCE_DIR}/tools/verify-studio-package.sh" "${CMAKE_BINARY_DIR}")
            set_tests_properties(CnaStudioPackageRunsAlone PROPERTIES
                FIXTURES_REQUIRED cna-studio-package RESOURCE_LOCK cna-studio-heavy-build TIMEOUT 600)
        endif()
        # These build a game, so they share the SDK and take turns with the other heavy builds.
        foreach(_scenario behaviour sprites interface debugging)
            add_test(NAME CnaStudioEditor_${_scenario}
                COMMAND "${CNA_STUDIO_XVFB_RUN}" -a -s "-screen 0 1440x900x24"
                    "$<TARGET_FILE:cna-studio-editor-e2e>" ${_scenario} --graphics=OPENGLES3
                    "--work-dir=${CMAKE_SOURCE_DIR}/build-consumer/studio-editor-${_scenario}")
            set_tests_properties(CnaStudioEditor_${_scenario} PROPERTIES
                FIXTURES_REQUIRED cna-game-sdk RESOURCE_LOCK cna-studio-heavy-build TIMEOUT 900
                ENVIRONMENT "SDL_VIDEODRIVER=x11;SDL_AUDIODRIVER=dummy;LIBGL_ALWAYS_SOFTWARE=1;CNA_GAMEPLAY_SDK=${CNA_STUDIO_SDK_DIR}")
        endforeach()
    endif()
endif()

# No test reads or writes the settings of whoever runs it.
get_property(_all_tests DIRECTORY PROPERTY TESTS)
foreach(_test IN LISTS _all_tests)
    set_property(TEST ${_test} APPEND PROPERTY ENVIRONMENT
        "XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/user/config" "XDG_STATE_HOME=${CMAKE_CURRENT_BINARY_DIR}/user/state")
endforeach()

# cna-player requires a project: launching one without is a mistake worth failing on, not
# something to paper over with a default.
add_test(NAME CnaPlayerRequiresAProject COMMAND cna-player)
set_tests_properties(CnaPlayerRequiresAProject PROPERTIES WILL_FAIL TRUE)

# Every test that opens a window: on the display chosen above, and only there. SDL would otherwise
# take a desktop's Wayland socket, which it finds without being told of it.
get_property(_tests DIRECTORY PROPERTY TESTS)
foreach(_test IN LISTS _tests)
    get_property(_environment TEST ${_test} PROPERTY ENVIRONMENT)
    if(NOT _environment MATCHES "(^|;)DISPLAY=")
        continue()
    endif()
    if(NOT _environment MATCHES "SDL_VIDEODRIVER=")
        set_property(TEST ${_test} APPEND PROPERTY ENVIRONMENT "SDL_VIDEODRIVER=x11")
    endif()
    if(TEST CnaStudioTestDisplay_start)
        set_property(TEST ${_test} APPEND PROPERTY FIXTURES_REQUIRED cna-studio-display)
    endif()
endforeach()
