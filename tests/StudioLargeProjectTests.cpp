// SPDX-License-Identifier: MS-PL
/**
 * @file StudioLargeProjectTests.cpp
 * @brief A large project, browsed (`plan.md` STUDIO-09016, STUDIO-13011, STUDIO-30022).
 *
 * The property under test is the one that does not show up in a screenshot and that every editor
 * loses gradually: **what a project costs to browse must depend on what is on screen, not on what
 * is in the project.** Every pass that was O(project) here was invisible at two hundred assets and
 * fatal at a hundred thousand, and each of them looked perfectly reasonable when it was written.
 *
 * Both surfaces that flatten something large into rows are here: the Content Browser over a
 * hundred thousand assets, and the World Outliner over a deeply nested scene. They fail the same
 * way and they have to be held to the same rule.
 *
 * These are counted rather than timed. A wall-clock assertion on a shared CI machine is a test that
 * fails for reasons that have nothing to do with the code; counting *how much work is done* says
 * the same thing and says it the same way on every machine.
 */

#include "TestHarness.hpp"

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Assets/AssetShortcuts.hpp"
#include "CNA/Studio/Core/StudioMath.hpp"
#include "CNA/Studio/Core/Uuid.hpp"
#include "CNA/Studio/Scene/SceneValidation.hpp"
#include "CNA/Studio/Ui/StudioLog.hpp"
#include "CNA/Studio/Ui/UiDrawData.hpp"
#include "CNA/Studio/Ui/UiInputState.hpp"
#include "CNA/Studio/UiCore/StudioActionRegistry.hpp"
#include "CNA/Studio/UiCore/StudioDockTree.hpp"
#include "CNA/Studio/UiCore/StudioWorkspaceStore.hpp"
#include "CNA/Studio/UiCore/UiRect.hpp"
#include <functional>
#include <optional>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "CNA/Studio/Scene/SceneDocument.hpp"
#include "CNA/Studio/StudioContext.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

using namespace CNA::Studio;

namespace
{
    /** @brief How many assets the stress cases use. */
    constexpr std::size_t kAssets = 100000;

    /** @brief How many top-level folders they are spread over. */
    constexpr std::size_t kFolders = 50;

    /**
     * @brief Fills @p assets with @p kAssets records over @p kFolders folders, two levels deep.
     *
     * No files on disk and no project root: this is about the *index*, and the filesystem has its
     * own tests. A hundred thousand real files would make the suite take minutes to say something
     * about arithmetic.
     */
    void fill(AssetDatabase& assets)
    {
        for (std::size_t i = 0; i < kAssets; ++i)
        {
            AssetRecord record;
            record.id = Uuid::generate();

            // Two levels, because a flat directory exercises neither the subtree skipping nor the
            // ancestor walk the counts do.
            record.sourcePath = "Assets/Folder" + std::to_string(i % kFolders) + "/Sub"
                              + std::to_string((i / kFolders) % 4) + "/asset"
                              + std::to_string(i) + ".png";
            record.type = AssetType::Texture2D;
            assets.add(std::move(record));
        }
    }
}

CNA_STUDIO_TEST(TheFolderCountsAreMaintainedRatherThanDerived)
{
    AssetDatabase assets;
    fill(assets);

    // Direct and cumulative, both O(1), and both answering the question their own surface asks.
    CNA_STUDIO_EXPECT_EQ(assets.getDirectAssetCount("Assets"), std::size_t{0});
    CNA_STUDIO_EXPECT_EQ(assets.getTotalAssetCount("Assets"), kAssets);
    CNA_STUDIO_EXPECT_EQ(assets.getDirectAssetCount("Assets/Folder0/Sub0"),
                         kAssets / kFolders / 4);
    CNA_STUDIO_EXPECT_EQ(assets.getTotalAssetCount("Assets/Folder0"), kAssets / kFolders);

    // They stay right through the operations that move a path, which is the only way an
    // incrementally maintained count goes wrong.
    const Uuid moved = assets.findByPath("Assets/Folder0/Sub0/asset0.png")->id;
    const std::size_t before = assets.getDirectAssetCount("Assets/Folder0/Sub0");

    AssetRecord replacement = *assets.find(moved);
    replacement.sourcePath = "Assets/Folder1/Sub0/asset0.png";
    CNA_STUDIO_EXPECT(assets.add(std::move(replacement)));

    CNA_STUDIO_EXPECT_EQ(assets.getDirectAssetCount("Assets/Folder0/Sub0"), before - 1);
    CNA_STUDIO_EXPECT_EQ(assets.getDirectAssetCount("Assets/Folder1/Sub0"), before + 1);
    CNA_STUDIO_EXPECT_EQ(assets.getTotalAssetCount("Assets"), kAssets);

    CNA_STUDIO_EXPECT(assets.removeRecord(moved));
    CNA_STUDIO_EXPECT_EQ(assets.getTotalAssetCount("Assets"), kAssets - 1);
    CNA_STUDIO_EXPECT_EQ(assets.getDirectAssetCount("Assets/Folder1/Sub0"), before);

    // A folder that has lost everything stops being a folder, rather than lingering as a zero.
    AssetDatabase small;
    AssetRecord only;
    only.id = Uuid::generate();
    only.sourcePath = "Assets/Lonely/one.png";
    const Uuid id = only.id;
    CNA_STUDIO_EXPECT(small.add(std::move(only)));
    CNA_STUDIO_EXPECT_EQ(small.getFolderPaths().size(), std::size_t{2});

    CNA_STUDIO_EXPECT(small.removeRecord(id));
    CNA_STUDIO_EXPECT(small.getFolderPaths().empty());
    CNA_STUDIO_EXPECT_EQ(small.getTotalAssetCount("Assets"), std::size_t{0});
}

// ---------------------------------------------------------------------------------------------
// A deeply nested scene, outlined (`plan.md` STUDIO-13011)
// ---------------------------------------------------------------------------------------------

namespace
{
    /** @brief How many entities the outliner stress cases use. */
    constexpr std::size_t kEntities = 20000;

    /** @brief How deep each chain of them runs. Under the walk's depth limit, deliberately. */
    constexpr std::size_t kChainDepth = 50;

}

// ------------------------------------------------------------------------------------------------
// `plan.md` CORE-05 — finding one asset, and one entity, in a project that has a lot of both
// ------------------------------------------------------------------------------------------------

