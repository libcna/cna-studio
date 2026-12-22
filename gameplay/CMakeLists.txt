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
    ../src/assets/ImageDecode.cpp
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
    src/ComponentMetadata.cpp
    src/PlaySession.cpp)
target_include_directories(cna-gameplay-core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_link_libraries(cna-gameplay-core
    PUBLIC cna-scene-format
    PRIVATE $<BUILD_INTERFACE:cna-studio-settings>)
set_target_properties(cna-gameplay-core PROPERTIES POSITION_INDEPENDENT_CODE ON EXPORT_NAME GameplayCore)

if(CNA_STUDIO_BUILD_TESTS)
    add_subdirectory(tests)
endif()
