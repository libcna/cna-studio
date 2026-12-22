// SPDX-License-Identifier: MS-PL
/**
 * @file StudioPlayerInputTests.cpp
 * @brief Handing a running game the pointer and the keys (plan.md STUDIO-07009).
 *
 * The last thing the prototype's viewport did that the native one did not. The protocol, the
 * snapshot and the player's end of it have been shared and tested since play mode existed; what
 * was missing was a native viewport that filled one in.
 *
 * The rules are all about *not* sending things: not the editor's own keys, not a pointer that is
 * somewhere else, and not the same snapshot sixty times a second. Each of those is a real failure
 * that looks like a bug in the game rather than in the editor.
 */

#include "TestHarness.hpp"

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
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include "CNA/Studio/StudioContext.hpp"

#include <string>
#include <vector>

using namespace CNA::Studio;

namespace
{
    const UiRect kBody{100.0f, 80.0f, 640.0f, 480.0f};

}

CNA_STUDIO_TEST(AnIdenticalSnapshotIsNotSentTwiceButAWheelNotchAlwaysIs)
{
    // The player answers every snapshot, so sixty identical ones a second would be sixty round
    // trips that told it nothing -- and the waste is doubled by the reply. A wheel notch is the
    // exception because it is an event rather than a state: two notches in a row are two notches,
    // and a snapshot that compared equal to the last would swallow the second.
    PlayerInputSnapshot first;
    first.keys.emplace_back("W");

    PlayerInputSnapshot same = first;
    CNA_STUDIO_EXPECT(same == first);

    PlayerInputSnapshot wheeled = first;
    wheeled.wheel = 1.0f;
    CNA_STUDIO_EXPECT(!(wheeled == first));

    // Two notches running are equal to each other, which is exactly why the rule is "equal *and*
    // no wheel" rather than "equal".
    PlayerInputSnapshot again = wheeled;
    CNA_STUDIO_EXPECT(again == wheeled);
    CNA_STUDIO_EXPECT(again.wheel != 0.0f);
}
