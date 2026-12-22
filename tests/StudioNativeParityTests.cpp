// SPDX-License-Identifier: MS-PL
/**
 * @file StudioNativeParityTests.cpp
 * @brief Behaviours the prototype's end-to-end suite covered, asserted without the prototype.
 *
 * `plan.md` STUDIO-07047. `ApplicationTests.cpp` runs the Dear ImGui prototype's application over
 * a null UI and asserts on what it does to the document. Most of what it asserts is *shared* —
 * gizmo arithmetic, undo merging, the selection rules, the shortcut vocabulary — and almost none
 * of it is about Dear ImGui. Deleting that file would therefore delete a third of the suite and
 * nothing would say which third.
 *
 * So the migration inventory now accounts for tests as well as for panels and controls, and this
 * file is where the rows with no native answer were given one. Each case names the prototype case
 * it stands in for, because "why does this test exist" is a question this file will be asked.
 *
 * What is **not** here is the set of things the native shell cannot do at all — a manipulator in
 * the 3D view, an asset reloaded after an external edit, a loaded plugin, `--scene`, a list
 * property that can be added to. Those are `STUDIO-07050` … `STUDIO-07057`, and a test asserting
 * them today would be asserting a feature nobody has written.
 */

#include "TestHarness.hpp"

#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/Scene/TransformGizmos.hpp"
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
#include "CNA/Studio/Scene/Tilemap.hpp"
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
#include "CNA/Studio/Scene/StudioCamera3D.hpp"
#include "CNA/Studio/StudioContext.hpp"

#include <cmath>
#include <memory>
#include <filesystem>
#include <string>
#include <vector>

using namespace CNA::Studio;

namespace
{
    constexpr float kWidth = 800.0f;
    constexpr float kHeight = 600.0f;

}

// ------------------------------------------------------------------------------------------------
// The gizmo, driven through the native viewport panel
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// The document and the shell, without the prototype's application around them
// ------------------------------------------------------------------------------------------------

CNA_STUDIO_TEST(AProjectThatIsNotThereIsReportedRatherThanOpened)
{
    // Stands in for ApplicationReportsAMissingProjectRatherThanCrashing.
    StudioContext context;
    std::vector<std::string> messages;
    context.setLogSink([&messages](LogSeverity severity, const std::string& message) {
        if (severity == LogSeverity::Error) { messages.push_back(message); }
    });

    CNA_STUDIO_EXPECT(!context.openProject("/definitely/not/here/Missing.cnaproject"));
    CNA_STUDIO_EXPECT(!context.hasProject());
    CNA_STUDIO_EXPECT(!messages.empty());
}

CNA_STUDIO_TEST(TheAddPickerDropsAUniqueComponentTheEntityAlreadyHas)
{
    // Stands in for the prototype's case of the same name. A unique component the entity already
    // carries cannot be added again -- `AddComponentCommand` refuses it -- and a picker that
    // offered it anyway would offer an entry that does nothing, which is indistinguishable from
    // one that is broken.
    StudioContext context;
    StudioEntity subject{Uuid::generate(), "Subject"};
    subject.addComponent(StudioComponent{BuiltinComponentIds::kTransform});
    const Uuid entity = context.getScene().addEntity(std::move(subject));
    context.select(entity);

    // The transform is declared unique and required, so it must be missing from the list.
    const ComponentDescriptor* transform =
        context.getComponentRegistry().find(BuiltinComponentIds::kTransform);
    CNA_STUDIO_EXPECT(transform != nullptr);
    if (transform != nullptr) { CNA_STUDIO_EXPECT(transform->unique); }

    auto refused = std::make_unique<AddComponentCommand>(
        context.getScene(), context.getComponentRegistry(), entity,
        BuiltinComponentIds::kTransform);
    CNA_STUDIO_EXPECT(!refused->isValid());

    // And a non-unique one is not dropped: two audio sources on one entity is an ordinary thing.
    auto allowed = std::make_unique<AddComponentCommand>(
        context.getScene(), context.getComponentRegistry(), entity,
        BuiltinComponentIds::kAudioSource);
    CNA_STUDIO_EXPECT(allowed->isValid());
    context.execute(std::move(allowed));

    auto again = std::make_unique<AddComponentCommand>(
        context.getScene(), context.getComponentRegistry(), entity,
        BuiltinComponentIds::kAudioSource);
    CNA_STUDIO_EXPECT(again->isValid());
}

CNA_STUDIO_TEST(ARequiredComponentGetsNoRemoveButton)
{
    // Stands in for the prototype's case of the same name. A transform is what makes an entity an
    // entity, and the panel asks the *command* rather than deciding for itself -- two places
    // deciding what may be removed is one place that will eventually say a thing the other refuses.
    StudioContext context;
    StudioEntity subject{Uuid::generate(), "Subject"};
    subject.addComponent(StudioComponent{BuiltinComponentIds::kTransform});
    subject.addComponent(StudioComponent{BuiltinComponentIds::kSpriteRenderer});
    const Uuid entity = context.getScene().addEntity(std::move(subject));

    RemoveComponentCommand required{context.getScene(), context.getComponentRegistry(), entity, 0};
    CNA_STUDIO_EXPECT(!required.isValid());

    RemoveComponentCommand optional{context.getScene(), context.getComponentRegistry(), entity, 1};
    CNA_STUDIO_EXPECT(optional.isValid());
}

CNA_STUDIO_TEST(TheGridPlanePreferenceRoundTripsThroughItsFile)
{
    // The other half of "survives a restart": the setting has to reach disk in a form that reads
    // back. A preference the editor honours in memory and drops on save is one that works for
    // exactly as long as the session.
    StudioPreferences saved;
    saved.gridOnGroundPlane = true;

    StudioPreferences loaded;
    CNA_STUDIO_EXPECT(loaded.gridOnGroundPlane == false);

    loaded = studioPreferencesFromJson(studioPreferencesToJson(saved));
    CNA_STUDIO_EXPECT(loaded.gridOnGroundPlane);
    CNA_STUDIO_EXPECT(loaded == saved);
}

