// SPDX-License-Identifier: MS-PL
/**
 * @file StudioShellActionTests.cpp
 * @brief One action object, reached three ways: menu, toolbar and keyboard.
 *
 * `plan.md` STUDIO-06001, STUDIO-06008.
 *
 * The registry exists so those three cannot drift apart, and that promise is only worth anything if
 * something checks it. A menu item that saves while Ctrl+S does nothing, or a toolbar button that
 * stays bright while the menu row greys out, are the two ways an editor loses a user's trust
 * quietly — neither crashes, and both are obvious the moment somebody tries the other route.
 */

#include "TestHarness.hpp"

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
#include "CNA/Studio/Project/StudioHostRequirements.hpp"
#include "CNA/Studio/Project/TargetProfile.hpp"
#include "CNA/Studio/RuntimeBridge/PlayerProcess.hpp"
#include "CNA/Studio/Scene/SceneDebugView.hpp"
#include "CNA/Studio/Scene/SceneModels.hpp"
#include "CNA/Studio/Scene/SceneSky.hpp"
#include "CNA/Studio/Scene/SceneSprites3D.hpp"
#include "CNA/Studio/Scene/SceneValidation.hpp"
#include "CNA/Studio/Scene/SceneWireframe.hpp"
#include "CNA/Studio/Scene/SpriteAnimation.hpp"
#include "CNA/Studio/Scene/StudioCamera2D.hpp"
#include "CNA/Studio/Scene/Tilemap.hpp"
#include "CNA/Studio/Scene/TransformGizmos.hpp"
#include "CNA/Studio/Scene/TransformGizmos3D.hpp"
#include "CNA/Studio/StudioRecovery.hpp"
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
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/EntityArchetypes.hpp"
#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/StudioContext.hpp"
#include "CNA/Studio/Ui/StudioLog.hpp"
#include "CNA/Studio/Scene/StudioCamera3D.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include "CNA/Studio/Scene/SceneTransform.hpp"
#include <cmath>
#include <string>
#include <utility>
#include <vector>

using namespace CNA::Studio;


// ------------------------------------------------------------------------------------------------
// Creating an entity (STUDIO-13013)
// ------------------------------------------------------------------------------------------------

/** @brief An empty is empty, and every other archetype is its own component plus a transform. */
CNA_STUDIO_TEST(EveryArchetypeBuildsWhatItNamesAndNothingElse)
{
    StudioContext context;

    for (const StudioEntityArchetype& archetype : studioEntityArchetypes())
    {
        const StudioEntity entity =
            studioMakeArchetypeEntity(archetype, context.getComponentRegistry());

        CNA_STUDIO_EXPECT(entity.getId().isValid());
        CNA_STUDIO_EXPECT_EQ(entity.getName(), archetype.name);
        CNA_STUDIO_EXPECT(entity.findComponent(BuiltinComponentIds::kTransform) != nullptr);

        // Its own components and no others: the count is the transform plus what it names, so an
        // archetype that quietly gained a component would fail here rather than in a scene.
        CNA_STUDIO_EXPECT_EQ(entity.getComponents().size(), archetype.components.size() + 1);

        for (const std::string& typeId : archetype.components)
        {
            // Registered, not merely spelled. A component the registry does not carry has no
            // properties, draws as an empty section and means nothing to the runtime -- and a
            // typo in this table would produce exactly that, silently.
            CNA_STUDIO_EXPECT(context.getComponentRegistry().find(typeId) != nullptr);
            CNA_STUDIO_EXPECT(entity.findComponent(typeId) != nullptr);
        }
    }

    // The empty one is the row that is always the right answer, and it is genuinely empty.
    const StudioEntityArchetype* empty = studioFindEntityArchetype("empty");
    CNA_STUDIO_EXPECT(empty != nullptr);
    if (empty != nullptr) { CNA_STUDIO_EXPECT(empty->components.empty()); }

    CNA_STUDIO_EXPECT(studioFindEntityArchetype("no-such-archetype") == nullptr);
}

/**
 * @brief The archetype table and the Entity menu are one list held in two modules.
 *
 * The labels live in the action registry, where every other command's label lives; the components
 * live in the archetype table, where the document facts live. Neither can name a kind the other
 * does not: an archetype with no menu row is a kind nobody can make, and a menu row with no
 * archetype is a row that creates nothing.
 */
CNA_STUDIO_TEST(EveryEntityArchetypeHasAMenuRowAndEveryRowAnArchetype)
{
    StudioActionRegistry registry;
    registerCoreStudioActions(registry);

    static constexpr std::string_view kPrefix = "studio.entity.create.";

    for (const StudioEntityArchetype& archetype : studioEntityArchetypes())
    {
        const std::string id = std::string{kPrefix} + archetype.id;
        const StudioAction* action = registry.find(id);
        if (action == nullptr)
        {
            CnaStudioTest::reportFailure(__FILE__, __LINE__,
                "archetype '" + archetype.id + "' has no '" + id + "' command.");
            continue;
        }

        // A label and a description, because the menu shows one and the shortcut editor the other.
        CNA_STUDIO_EXPECT(!action->label.empty());
        CNA_STUDIO_EXPECT(!action->description.empty());
    }

    for (const StudioAction& action : registry.commands())
    {
        if (action.id.rfind(kPrefix, 0) != 0) { continue; }
        const std::string archetypeId = action.id.substr(kPrefix.size());
        if (studioFindEntityArchetype(archetypeId) == nullptr)
        {
            CnaStudioTest::reportFailure(__FILE__, __LINE__,
                "'" + action.id + "' names no archetype, so it would create nothing.");
        }
    }

    // A scan that matched nothing would agree with everything.
    CNA_STUDIO_EXPECT(studioEntityArchetypes().size() >= 5);
}

/**
 * @brief Every preset names a property that exists on a component the archetype includes.
 *
 * `plan.md` STUDIO-20002. A preset is three strings and a value, and every way of getting one
 * wrong is silent: naming a component the archetype does not carry, a property the descriptor
 * does not declare, or a value of the wrong type all produce an entity that looks right in the
 * Outliner and is not the kind the menu row promised. The Point Light is the case — get its
 * preset wrong and the user is handed a directional light called "Point Light".
 */
CNA_STUDIO_TEST(EveryArchetypePresetNamesAPropertyThatExistsAndFits)
{
    StudioContext context;
    const ComponentRegistry& registry = context.getComponentRegistry();

    std::size_t presetsChecked = 0;

    for (const StudioEntityArchetype& archetype : studioEntityArchetypes())
    {
        const StudioEntity built = studioMakeArchetypeEntity(archetype, registry);

        for (const StudioEntityArchetype::Preset& preset : archetype.presets)
        {
            ++presetsChecked;

            // On the entity this archetype actually builds, not merely in its component list:
            // a preset for a component the registry could not supply would be dropped in silence.
            if (built.findComponent(preset.component) == nullptr)
            {
                CnaStudioTest::reportFailure(__FILE__, __LINE__,
                    "archetype '" + archetype.id + "' presets '" + preset.component + "."
                    + preset.property + "' and builds no such component.");
                continue;
            }

            const ComponentDescriptor* owner = registry.find(preset.component);
            CNA_STUDIO_EXPECT(owner != nullptr);
            if (owner == nullptr) { continue; }

            const PropertyDescriptor* declared = owner->findProperty(preset.property);
            if (declared == nullptr)
            {
                CnaStudioTest::reportFailure(__FILE__, __LINE__,
                    "archetype '" + archetype.id + "' presets '" + preset.component + "."
                    + preset.property + "', which that component does not declare.");
                continue;
            }

            // The right *kind* of value: a float written into an enumeration reads back as
            // nothing, and the entity carries a property the runtime cannot use.
            if (preset.value.getType() != declared->type)
            {
                CnaStudioTest::reportFailure(__FILE__, __LINE__,
                    "archetype '" + archetype.id + "' presets '" + preset.property
                    + "' with the wrong kind of value.");
                continue;
            }

            // An enumeration preset has to name one of the options, or the user gets a kind
            // nothing in the editor or the runtime has heard of.
            if (declared->type == PropertyType::Enum)
            {
                const std::string wanted = preset.value.get<PropertyValue::EnumValue>().name;
                const bool offered = std::find(declared->enumOptions.begin(),
                                               declared->enumOptions.end(), wanted)
                                     != declared->enumOptions.end();
                if (!offered)
                {
                    CnaStudioTest::reportFailure(__FILE__, __LINE__,
                        "archetype '" + archetype.id + "' presets '" + preset.property + "' to '"
                        + wanted + "', which is not one of its values.");
                    continue;
                }
            }

            // And it landed. The whole mechanism is worth nothing if the entity comes back with
            // the descriptor's default on it.
            CNA_STUDIO_EXPECT(built.findComponent(preset.component)->getProperty(preset.property)
                              == preset.value);
        }
    }

    // A scan that found no preset would agree with everything. The Point Light is the one that
    // exists today; this number goes up as the mechanism is used.
    CNA_STUDIO_EXPECT(presetsChecked >= 1);
}
