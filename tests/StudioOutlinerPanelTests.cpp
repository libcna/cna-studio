// SPDX-License-Identifier: MS-PL
/**
 * @file StudioOutlinerPanelTests.cpp
 * @brief The World Outliner, and the tree widget underneath it (plan.md STUDIO-07006).
 *
 * The second panel ported off Dear ImGui, and the first that reads the document model rather than
 * a log. The cases split along the seam that matters: what the tree *is* -- which rows, in which
 * order, at which depth -- is decided by `studioOutlinerRows` and asserted without a frame; what
 * the user can *do* to it is driven through the real widget with synthesised input.
 *
 * Splitting them is not tidiness. A wrong hierarchy and a dead click look identical from a
 * screenshot, and telling them apart is the difference between a five-minute fix and an afternoon.
 */

#include "TestHarness.hpp"

#include <filesystem>
#include <fstream>
#include <system_error>

#include <tuple>

#include "CNA/Studio/Scene/AssetDrop.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Assets/AssetDependencies.hpp"
#include "CNA/Studio/Assets/AssetDocumentCache.hpp"
#include "CNA/Studio/Assets/AssetShortcuts.hpp"
#include "CNA/Studio/Assets/AssetWatcher.hpp"
#include "CNA/Studio/Assets/EnvironmentMapImport.hpp"
#include "CNA/Studio/Assets/ImportJobs.hpp"
#include "CNA/Studio/Assets/TextureImport.hpp"
#include "CNA/Studio/Assets/ThumbnailCache.hpp"
#include "CNA/Studio/Core/ImageDiff.hpp"
#include "CNA/Studio/Core/PropertyValue.hpp"
#include "CNA/Studio/Core/StudioJobs.hpp"
#include "CNA/Studio/Core/StudioMath.hpp"
#include "CNA/Studio/Core/Uuid.hpp"
#include "CNA/Studio/Project/BuildRunner.hpp"
#include "CNA/Studio/Project/LanguageAdapter.hpp"
#include "CNA/Studio/Project/ProjectCreation.hpp"
#include "CNA/Studio/Project/ProjectTemplate.hpp"
#include "CNA/Studio/Project/RecentProjects.hpp"
#include "CNA/Studio/Core/ComponentDescriptor.hpp"
#include "CNA/Studio/Scene/SceneTransform.hpp"
#include <array>
#include "CNA/Studio/Project/TargetProfile.hpp"
#include "CNA/Studio/RuntimeBridge/PlayerProcess.hpp"
#include "CNA/Studio/Scene/SceneDebugView.hpp"
#include "CNA/Studio/Scene/SceneModels.hpp"
#include "CNA/Studio/Scene/SceneSky.hpp"
#include "CNA/Studio/Scene/SceneValidation.hpp"
#include "CNA/Studio/Scene/SceneWireframe.hpp"
#include "CNA/Studio/Scene/SpriteAnimation.hpp"
#include "CNA/Studio/Scene/StudioCamera2D.hpp"
#include "CNA/Studio/Scene/StudioCamera3D.hpp"
#include "CNA/Studio/Scene/Tilemap.hpp"
#include "CNA/Studio/Scene/TransformGizmos.hpp"
#include "CNA/Studio/Scene/TransformGizmos3D.hpp"
#include "CNA/Studio/StudioRecovery.hpp"
#include "CNA/Studio/Ui/StudioLog.hpp"
#include "CNA/Studio/Ui/UiDrawData.hpp"
#include "CNA/Studio/Ui/UiInputState.hpp"
#include "CNA/Studio/UiCore/StudioActionRegistry.hpp"
#include "CNA/Studio/UiCore/StudioDockTree.hpp"
#include "CNA/Studio/UiCore/StudioPreferences.hpp"
#include "CNA/Studio/UiCore/StudioWorkspaceStore.hpp"
#include "CNA/Studio/UiCore/UiRect.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include "CNA/Studio/Scene/PrefabDocument.hpp"
#include "CNA/Studio/Scene/SceneLock.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/StudioContext.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace CNA::Studio;

namespace
{
    constexpr float kWidth = 1280.0f;
    constexpr float kHeight = 720.0f;

    /** @brief Adds an entity to @p scene and returns its id. */
    Uuid addEntity(SceneDocument& scene, const std::string& name, const Uuid& parent = {})
    {
        StudioEntity entity{Uuid::generate(), name};
        entity.setParentId(parent);
        const Uuid id = entity.getId();
        scene.addEntity(std::move(entity));
        return id;
    }

    /** @brief A context holding a small hierarchy: two roots, one of them with two children. */
    struct Fixture
    {
        StudioContext context;
        Uuid camera;
        Uuid player;
        Uuid weapon;
        Uuid shield;

        Fixture()
        {
            camera = addEntity(context.getScene(), "Main Camera");
            player = addEntity(context.getScene(), "Player");
            weapon = addEntity(context.getScene(), "Weapon", player);
            shield = addEntity(context.getScene(), "Shield", player);
        }
    };

}

// ------------------------------------------------------------------------------------------------
// Showing and hiding from the row (STUDIO-35060)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Dropping an asset into the scene (STUDIO-09008)
// ------------------------------------------------------------------------------------------------

CNA_STUDIO_TEST(AnAssetBecomesTheEntityThatUsesIt)
{
    // One decision, shared by the viewport and the hierarchy: a `.gltf` is a ModelRenderer wherever
    // it lands. Two call sites each with their own switch would be two answers that drift, and the
    // drift shows up as "it works if I drop it on the tree".
    ComponentRegistry registry;
    registerBuiltinComponents(registry);

    AssetDatabase assets;

    const auto track = [&assets](const std::string& path, AssetType type) {
        AssetRecord record;
        record.id = Uuid::generate();
        record.sourcePath = path;
        record.type = type;
        const Uuid id = record.id;
        CNA_STUDIO_EXPECT(assets.add(std::move(record)));
        return id;
    };

    for (const auto& [path, type, component, property] :
         {std::tuple{"Assets/hero.png", AssetType::Texture2D,
                     BuiltinComponentIds::kSpriteRenderer, "texture"},
          std::tuple{"Assets/crate.gltf", AssetType::Model,
                     BuiltinComponentIds::kModelRenderer, "model"},
          std::tuple{"Assets/jump.wav", AssetType::SoundEffect,
                     BuiltinComponentIds::kAudioSource, "clip"}})
    {
        const Uuid id = track(path, type);
        CNA_STUDIO_EXPECT(studioAssetDropKind(type) == StudioAssetDropKind::Entity);

        StudioEntity entity;
        const StudioVector3 where{3.0f, 4.0f, 5.0f};
        CNA_STUDIO_EXPECT(studioEntityForAsset(assets, id, registry, where, entity));

        // Named after the file, without its extension: an entity called "Entity" in a scene of
        // forty is one nobody finds twice.
        CNA_STUDIO_EXPECT(entity.getName().find('.') == std::string::npos);
        CNA_STUDIO_EXPECT(!entity.getName().empty());

        // A transform first and always, or every viewport operation would have to special-case it.
        const StudioComponent* transform = entity.findComponent(BuiltinComponentIds::kTransform);
        CNA_STUDIO_EXPECT(transform != nullptr);
        if (transform != nullptr)
        {
            const StudioVector3 position = transform->getProperty("position").get<StudioVector3>();
            CNA_STUDIO_EXPECT_EQ(position.x, 3.0f);
            CNA_STUDIO_EXPECT_EQ(position.y, 4.0f);
        }

        const StudioComponent* renderer = entity.findComponent(component);
        CNA_STUDIO_EXPECT(renderer != nullptr);
        if (renderer == nullptr) { continue; }

        const PropertyValue reference = renderer->getProperty(property);
        CNA_STUDIO_EXPECT(reference.getType() == PropertyType::AssetReference);
        CNA_STUDIO_EXPECT_EQ(reference.get<PropertyValue::AssetReference>().id.toString(),
                             id.toString());

        // Defaults applied, so a dropped asset behaves like one added through the inspector rather
        // than like an entity carrying one property and no others.
        CNA_STUDIO_EXPECT(renderer->getProperties().size() > 1);
    }
}

CNA_STUDIO_TEST(AnAssetWithNoPlaceInASceneIsRefusedWithAReasonThatNamesIt)
{
    ComponentRegistry registry;
    registerBuiltinComponents(registry);

    AssetDatabase assets;

    AssetRecord scene;
    scene.id = Uuid::generate();
    scene.sourcePath = "Assets/Level.cnascene";
    scene.type = AssetType::Scene;
    const Uuid sceneId = scene.id;
    CNA_STUDIO_EXPECT(assets.add(std::move(scene)));

    CNA_STUDIO_EXPECT(studioAssetDropKind(AssetType::Scene) == StudioAssetDropKind::Unsupported);

    StudioEntity entity;
    CNA_STUDIO_EXPECT(
        !studioEntityForAsset(assets, sceneId, registry, StudioVector3{}, entity));

    // The one refusal that is a *different action* rather than a missing one, so it points at the
    // action instead of apologising.
    const std::string reason = describeStudioAssetDropRefusal(*assets.find(sceneId));
    CNA_STUDIO_EXPECT(!reason.empty());
    CNA_STUDIO_EXPECT(reason.find("opened") != std::string::npos);

    // A kind with no answer names the kind, because that is what tells a user whether they grabbed
    // the wrong file.
    AssetRecord effect;
    effect.id = Uuid::generate();
    effect.sourcePath = "Assets/blur.fx";
    effect.type = AssetType::Effect;
    const Uuid effectId = effect.id;
    CNA_STUDIO_EXPECT(assets.add(std::move(effect)));

    const std::string other = describeStudioAssetDropRefusal(*assets.find(effectId));
    CNA_STUDIO_EXPECT(other.find(toString(AssetType::Effect)) != std::string::npos);

    // And an asset that *can* be dropped is refused nothing.
    AssetRecord texture;
    texture.id = Uuid::generate();
    texture.sourcePath = "Assets/hero.png";
    texture.type = AssetType::Texture2D;
    const Uuid textureId = texture.id;
    CNA_STUDIO_EXPECT(assets.add(std::move(texture)));
    CNA_STUDIO_EXPECT(describeStudioAssetDropRefusal(*assets.find(textureId)).empty());

    // A prefab is neither: it is instantiated, which is a different command over a whole subtree.
    CNA_STUDIO_EXPECT(studioAssetDropKind(AssetType::Prefab) == StudioAssetDropKind::Prefab);
}

