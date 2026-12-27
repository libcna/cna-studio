# What a shipped game links. Nothing here may depend on the editor.
#
#   cna-scene-format     documents: JSON, scenes, prefabs, materials, assets, the player protocol.
#                        C++ standard library only (plus vendored cgltf and stb_image).
#   cna-gameplay-core    entities, components, behaviours, input, scene instantiation. No CNA, so its
#                        rules are tested without a graphics device.
#   cna-gameplay         rendering, audio and the game host, on CNA and CNA Engine.
#
# The format sources stay in ../src with their history; the split is which target compiles them.

set(CNA_STUDIO_SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

add_library(cna-scene-format STATIC
    ../src/core/Uuid.cpp
    ../src/core/Json.cpp
    ../src/core/PropertyValue.cpp
    ../src/core/ComponentDescriptor.cpp
    ../src/core/StudioFileWrite.cpp
    ../src/core/FormatMigration.cpp
    ../src/core/MeshData.cpp
    ../src/core/ModelPose.cpp
    ../src/core/NumberText.cpp
    ../src/core/StudioMatrix.cpp
    ../src/scene/StudioEntity.cpp
    ../src/scene/EntityJson.cpp
    ../src/scene/SceneDocument.cpp
    ../src/scene/PrefabDocument.cpp
    ../src/scene/BuiltinComponents.cpp
    ../src/scene/SceneTransform.cpp
    ../src/assets/AssetDatabase.cpp
    ../src/assets/ModelImport.cpp
    ../src/assets/MeshCache.cpp
    ../src/assets/ImageDecode.cpp
    ../src/assets/TextureImport.cpp
    ../src/assets/EnvironmentMapImport.cpp
    ../src/assets/EnvironmentMapDocument.cpp
    ../src/scene/SceneSky.cpp
    ../src/assets/MaterialDocument.cpp
    ../src/runtime-bridge/StudioProtocol.cpp
    ../src/runtime-bridge/MessageChannel.cpp
    ../third_party/cgltf/cgltf_impl.cpp)
target_compile_features(cna-scene-format PUBLIC cxx_std_23)
target_include_directories(cna-scene-format
    PUBLIC
        $<BUILD_INTERFACE:${CNA_STUDIO_SOURCE_ROOT}/include>
        $<INSTALL_INTERFACE:include>)
target_include_directories(cna-scene-format SYSTEM PRIVATE
    "${CNA_STUDIO_SOURCE_ROOT}/third_party/cgltf"
    "${CNA_STUDIO_SOURCE_ROOT}/third_party/stb")
target_link_libraries(cna-scene-format PRIVATE $<BUILD_INTERFACE:cna-studio-settings>)
set_target_properties(cna-scene-format PROPERTIES POSITION_INDEPENDENT_CODE ON EXPORT_NAME SceneFormat)
if(NOT MSVC)
    set_source_files_properties(../third_party/cgltf/cgltf_impl.cpp PROPERTIES COMPILE_OPTIONS "-w")
endif()
if(WIN32)
    target_link_libraries(cna-scene-format PUBLIC ws2_32)
endif()

add_library(cna-gameplay-core STATIC
    src/World.cpp
    src/Entity.cpp
    src/ComponentType.cpp
    src/Components.cpp
    src/Input.cpp
    src/SceneInstance.cpp
    src/PrimitiveMesh.cpp
    src/Collision.cpp
    src/Physics.cpp
    src/Navigation.cpp
    src/Particles.cpp
    src/ModelAnimation.cpp
    src/Sequence.cpp
    src/ComponentMetadata.cpp
    src/PlaySession.cpp
    src/SceneView.cpp
    src/Fonts.cpp
    src/Ui.cpp
    src/UiPicture.cpp
    src/Progress.cpp
    src/EnvironmentLight.cpp
    src/Waves.cpp
    src/Occlusion.cpp)
target_include_directories(cna-gameplay-core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_include_directories(cna-gameplay-core SYSTEM PRIVATE "${CNA_STUDIO_SOURCE_ROOT}/third_party/stb")
target_link_libraries(cna-gameplay-core
    PUBLIC cna-scene-format
    PRIVATE Jolt $<BUILD_INTERFACE:cna-studio-settings>)
set_target_properties(cna-gameplay-core PROPERTIES POSITION_INDEPENDENT_CODE ON EXPORT_NAME GameplayCore)

if(CNA_STUDIO_WITH_CNA)
    add_library(cna-gameplay STATIC
        src/SceneRenderer.cpp
        src/AudioPlayer.cpp
        src/GameHost.cpp)
    target_link_libraries(cna-gameplay
        PUBLIC cna-gameplay-core
               CnaEngine::App CnaEngine::Audio CnaEngine::EnhancedGraphics CNA
        PRIVATE $<BUILD_INTERFACE:cna-studio-settings>)
    set_target_properties(cna-gameplay PROPERTIES EXPORT_NAME Gameplay)
endif()

# --- The SDK that games build against ------------------------------------------------------------
#
#   cmake --build build --target cna-game-sdk
#
# puts Sharp Runtime, CNA, CNA Engine and CnaGameplay, built together once, into one prefix,
# build/sdk.
# find_package(CnaGameplay) then needs neither this repository nor Studio.
if(CNA_STUDIO_WITH_CNA)
    include(GNUInstallDirs)
    include(CMakePackageConfigHelpers)
    set(CNA_GAMEPLAY_CNA_COMPONENTS CNA)
    set(_cna_gameplay_package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/CnaGameplay")

    # The closure of what the public headers include; the editor's headers are not part of it.
    set(_cna_gameplay_studio_headers
        CNA/Studio/Assets/AssetDatabase.hpp
        CNA/Studio/Core/ComponentDescriptor.hpp
        CNA/Studio/Core/FormatMigration.hpp
        CNA/Studio/Core/Json.hpp
        CNA/Studio/Assets/MeshCache.hpp
        CNA/Studio/Core/MeshData.hpp
        CNA/Studio/Core/ModelPose.hpp
        CNA/Studio/Core/PropertyValue.hpp
        CNA/Studio/Core/StudioMath.hpp
        CNA/Studio/Core/StudioMatrix.hpp
        CNA/Studio/Core/Uuid.hpp
        CNA/Studio/RuntimeBridge/StudioProtocol.hpp
        CNA/Studio/Scene/SceneDocument.hpp
        CNA/Studio/Scene/SceneEnvironment.hpp
        CNA/Studio/Scene/SceneTransform.hpp
        CNA/Studio/Scene/StudioEntity.hpp
    )
    foreach(_header IN LISTS _cna_gameplay_studio_headers)
        get_filename_component(_directory "${_header}" DIRECTORY)
        install(FILES "${CNA_STUDIO_SOURCE_ROOT}/include/${_header}"
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/${_directory}")
    endforeach()
    install(DIRECTORY include/CNA/Gameplay DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/CNA")
    install(TARGETS Jolt cna-scene-format cna-gameplay-core cna-gameplay EXPORT CnaGameplayTargets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    install(EXPORT CnaGameplayTargets NAMESPACE CnaGameplay:: DESTINATION "${_cna_gameplay_package_dir}")
    configure_package_config_file(cmake/CnaGameplayConfig.cmake.in
        "${CMAKE_CURRENT_BINARY_DIR}/CnaGameplayConfig.cmake"
        INSTALL_DESTINATION "${_cna_gameplay_package_dir}")
    write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/CnaGameplayConfigVersion.cmake"
        VERSION 0.1.0 COMPATIBILITY SameMinorVersion)
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/CnaGameplayConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/CnaGameplayConfigVersion.cmake"
        cmake/CnaGameplayGame.cmake
        cmake/windows.cmake
        DESTINATION "${_cna_gameplay_package_dir}")
    # Which revisions it was built from, for whoever has to find out why a game behaves otherwise elsewhere.
    install(FILES "${CMAKE_BINARY_DIR}/dependencies.txt" DESTINATION "${CMAKE_INSTALL_DATADIR}/CnaGameplay")
    install(FILES "${CNA_STUDIO_SOURCE_ROOT}/LICENSE" DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/CnaGameplay")
    if(MINGW AND EXISTS /usr/share/doc/mingw-w64-common/copyright)
        install(FILES /usr/share/doc/mingw-w64-common/copyright DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/MinGW-w64")
    endif()
    install(FILES "${CNA_STUDIO_JOLT_ROOT}/LICENSE" DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/Jolt")
    install(FILES "${CNA_STUDIO_ENGINE_ROOT}/LICENSE" DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/CnaEngine")
    install(FILES "${CNA_STUDIO_ENGINE_ROOT}/../sharp-runtime/LICENSE" DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/SharpRuntime")

    set(CNA_STUDIO_SDK_DIR "${CMAKE_BINARY_DIR}/sdk" CACHE PATH "Where cna-game-sdk installs the SDK")
    add_custom_target(cna-game-sdk
        COMMAND "${CMAKE_COMMAND}" --install "${CMAKE_BINARY_DIR}" --prefix "${CNA_STUDIO_SDK_DIR}" > "${CMAKE_BINARY_DIR}/sdk-install.log"
        COMMAND "${CMAKE_COMMAND}" "-DSDK=${CNA_STUDIO_SDK_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/SdkHeaders.cmake"
        DEPENDS cna_cpp_sdk cna-gameplay cna_engine_core cna_engine_graphics cna_engine_app cna_engine_audio cna_engine_ui cna_engine_enhanced
        COMMENT "Installing the game SDK into ${CNA_STUDIO_SDK_DIR}"
        VERBATIM)

    # The same for other systems, each by a build of its own inside this one:
    #
    #   cmake --build build --target cna-game-sdk-web        # writes build/sdk-web
    #   cmake --build build --target cna-game-sdk-windows    # writes build/sdk-windows
    #
    # A target exists where its compiler was found.
    if(NOT CMAKE_CROSSCOMPILING)
        function(_cna_gameplay_sdk_for system toolchain)
            set(_launchers)
            foreach(_language C CXX)
                if(CMAKE_${_language}_COMPILER_LAUNCHER)
                    # The program alone: CNA puts `cmake -E env ...` before it, and will again.
                    list(GET CMAKE_${_language}_COMPILER_LAUNCHER -1 _launcher)
                    list(APPEND _launchers "-DCMAKE_${_language}_COMPILER_LAUNCHER=${_launcher}")
                endif()
            endforeach()
            add_custom_target(cna-game-sdk-${system}
                COMMAND "${CMAKE_COMMAND}" -S "${CMAKE_SOURCE_DIR}" -B "${CMAKE_BINARY_DIR}/${system}" -G Ninja
                    "-DCMAKE_TOOLCHAIN_FILE=${toolchain}" -DCMAKE_BUILD_TYPE=Release ${_launchers}
                    -DCNA_STUDIO_WITH_CNA=ON "-DCNA_STUDIO_CNA_ROOT=${CNA_STUDIO_CNA_ROOT}" "-DCNA_STUDIO_ENGINE_ROOT=${CNA_STUDIO_ENGINE_ROOT}"
                    "-DCNA_STUDIO_JOLT_ROOT=${CNA_STUDIO_JOLT_ROOT}" "-DCNA_STUDIO_REQUIRE_PINNED=${CNA_STUDIO_REQUIRE_PINNED}"
                    "-DCNA_STUDIO_SDK_DIR=${CMAKE_BINARY_DIR}/sdk-${system}"
                COMMAND "${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}/${system}" --parallel 3 --target cna-game-sdk
                USES_TERMINAL
                VERBATIM)
        endfunction()

        find_file(CNA_STUDIO_EMSCRIPTEN_TOOLCHAIN Emscripten.cmake
            HINTS "$ENV{EMSDK}/upstream/emscripten/cmake/Modules/Platform" "$ENV{HOME}/emsdk/upstream/emscripten/cmake/Modules/Platform"
            NO_DEFAULT_PATH DOC "Emscripten's toolchain file, for cna-game-sdk-web")
        if(CNA_STUDIO_EMSCRIPTEN_TOOLCHAIN)
            _cna_gameplay_sdk_for(web "${CNA_STUDIO_EMSCRIPTEN_TOOLCHAIN}")
        endif()
        find_program(CNA_STUDIO_MINGW x86_64-w64-mingw32-g++)
        if(CNA_STUDIO_MINGW)
            _cna_gameplay_sdk_for(windows "${CMAKE_CURRENT_SOURCE_DIR}/cmake/windows.cmake")
        endif()
    endif()
endif()

if(CNA_STUDIO_BUILD_TESTS AND NOT CNA_STUDIO_GAME_SDK_ONLY)
    add_subdirectory(tests)
endif()
