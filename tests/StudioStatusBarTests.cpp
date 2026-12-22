// SPDX-License-Identifier: MS-PL
/**
 * @file StudioStatusBarTests.cpp
 * @brief What the status bar reports (plan.md STUDIO-06007).
 *
 * The bar answers four different questions in one strip — what is open, whether it is saved, what
 * is running, and what this project ships on — and the way it goes wrong is by conflating two of
 * them. The renderer Studio draws with is *not* the renderer the game ships on, and a bar that said
 * one where it meant the other is exactly how somebody tests on the wrong backend for a week.
 */

#include "TestHarness.hpp"

#include "CNA/Studio/Core/Uuid.hpp"
#include "CNA/Studio/Project/Project.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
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
#include "CNA/Studio/StudioContext.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace CNA::Studio;

namespace
{
    constexpr float kWidth = 1280.0f;
    constexpr float kHeight = 720.0f;

    /** @brief A project on disk with a scene beside it, removed on the way out. */
    class ScopedProject
    {
    public:
        explicit ScopedProject(const std::string& name)
        {
            path_ = std::filesystem::temp_directory_path()
                  / ("cna-studio-status-" + name + "-" + std::to_string(counter()++));
            std::error_code code;
            std::filesystem::remove_all(path_, code);
            std::filesystem::create_directories(path_ / "Scenes", code);

            std::ofstream project{path_ / "Game.cnaproject", std::ios::binary};
            project << R"({"formatVersion":1,"name":"Statused","kind":"CnaNative",)"
                       R"("startupScene":"Scenes/Level.cnascene","sceneDirectory":"Scenes"})";
        }

        ~ScopedProject()
        {
            std::error_code code;
            std::filesystem::remove_all(path_, code);
        }

        ScopedProject(const ScopedProject&) = delete;
        ScopedProject& operator=(const ScopedProject&) = delete;

        [[nodiscard]] std::string file() const
        {
            return (path_ / "Game.cnaproject").generic_string();
        }

    private:
        static int& counter() { static int value = 0; return value; }
        std::filesystem::path path_;
    };

    bool contains(const std::string& text, std::string_view needle)
    {
        return text.find(needle) != std::string::npos;
    }
}

CNA_STUDIO_TEST(AProfileReadsTheSameWhereverItIsShown)
{
    // One place decides the wording, because it is shown in the status bar, in the Build panel's
    // target list and in a build log, and three spellings read as three different targets.
    StudioTargetProfile profile;
    profile.os = StudioTargetOs::Linux;
    profile.architecture = StudioArchitecture::X86_64;
    profile.renderer = "opengles3";
    profile.configuration = StudioBuildConfiguration::Release;

    const std::string summary = studioTargetProfileSummary(profile);
    CNA_STUDIO_EXPECT(contains(summary, "x86_64"));
    CNA_STUDIO_EXPECT(contains(summary, "opengles3"));
    CNA_STUDIO_EXPECT(contains(summary, "Release"));
}

