// SPDX-License-Identifier: MS-PL
/**
 * @file StudioContentBrowserTests.cpp
 * @brief The Content Browser: folders derived from paths, and missing sources shown as missing.
 *
 * `plan.md` STUDIO-07008.
 *
 * The two things worth checking are the two this panel could get wrong without looking wrong. The
 * folder tree is *derived* from project-relative paths rather than read from disk, so an ordering
 * or nesting mistake produces a tree that renders perfectly and describes a project nobody has. And
 * an asset whose source file has gone is still a tracked asset — dropping it from the list would
 * turn "you moved a folder" into "your scene is broken and nothing said why".
 */

#include "TestHarness.hpp"

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Assets/AssetReimport.hpp"
#include "CNA/Studio/Assets/AssetShortcuts.hpp"
#include "CNA/Studio/Project/StudioReveal.hpp"
#include "CNA/Studio/Assets/AssetWatcher.hpp"
#include "CNA/Studio/Assets/AssetDependencies.hpp"
#include "CNA/Studio/Assets/AssetDocumentCache.hpp"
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
#include "CNA/Studio/Ui/UiDrawData.hpp"
#include "CNA/Studio/Ui/UiInputState.hpp"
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
#include <vector>
#include "CNA/Studio/Ui/StudioLog.hpp"
#include "CNA/Studio/StudioContext.hpp"
#include "CNA/Studio/UiCore/StudioActionRegistry.hpp"

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

using namespace CNA::Studio;

namespace
{

    /** @brief A temporary project root with real files in it, removed on the way out. */
    class ScopedProject
    {
    public:
        explicit ScopedProject(const std::string& name)
        {
            path_ = std::filesystem::temp_directory_path()
                  / ("cna-studio-content-" + name + "-" + std::to_string(counter()++));
            std::error_code code;
            std::filesystem::remove_all(path_, code);
            std::filesystem::create_directories(path_, code);
        }

        ~ScopedProject()
        {
            std::error_code code;
            std::filesystem::remove_all(path_, code);
        }

        ScopedProject(const ScopedProject&) = delete;
        ScopedProject& operator=(const ScopedProject&) = delete;

        [[nodiscard]] std::string root() const { return path_.generic_string(); }

        /** @brief Creates an empty file at @p relative, parent directories included. */
        void write(const std::string& relative) const
        {
            const std::filesystem::path file = path_ / relative;
            std::error_code code;
            std::filesystem::create_directories(file.parent_path(), code);
            std::ofstream stream{file, std::ios::binary};
            stream << "x";
        }

    private:
        static int& counter() { static int value = 0; return value; }
        std::filesystem::path path_;
    };

}

// ------------------------------------------------------------------------------------------------
// The grid (STUDIO-35040)
//
// Two things fail separately here and a screenshot cannot tell them apart: deciding *what a folder
// holds*, which is arithmetic over a database, and deciding *where a card goes*, which is layout.
// studioContentCards is the first, and is tested with no frame at all.
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// The folder pane (STUDIO-09001)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Search, filter and order (STUDIO-09005, STUDIO-09006)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Rename, move, duplicate and delete (STUDIO-09009)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Drawing asks the filesystem nothing (STUDIO-30012, STUDIO-30015)
// ------------------------------------------------------------------------------------------------

CNA_STUDIO_TEST(AnExplicitRefreshIsWhereTheFilesystemCostGoesInstead)
{
    // The other half of the strategy: the cost has not vanished, it has moved somewhere a user
    // asked for it. One probe per record, and the answer changes.
    ScopedProject project{"refreshcost"};
    project.write("Assets/a.png");
    project.write("Assets/b.png");

    StudioContext context;
    AssetDatabase& assets = context.getAssets();
    assets.setProjectRoot(project.root());
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);
    CNA_STUDIO_EXPECT_EQ(assets.getMissingCount(), std::size_t{0});

    const Uuid gone = assets.findByPath("Assets/a.png")->id;
    std::filesystem::remove(std::filesystem::path{project.root()} / "Assets" / "a.png");

    // Still nothing, because nobody has looked. That is the cache being a cache rather than a
    // guess, and it is why "never notice" was not an option and "notice per frame" was the cost.
    CNA_STUDIO_EXPECT(!assets.isMissing(gone));

    const std::uint64_t before = assets.getPresenceProbeCount();
    CNA_STUDIO_EXPECT_EQ(assets.refreshPresence(), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(assets.getPresenceProbeCount() - before, std::uint64_t{2});

    CNA_STUDIO_EXPECT(assets.isMissing(gone));
    CNA_STUDIO_EXPECT_EQ(assets.getMissingCount(), std::size_t{1});

    // A single asset can be refreshed on its own, which is one probe rather than the project.
    const std::uint64_t beforeOne = assets.getPresenceProbeCount();
    (void)assets.refreshPresence(gone);
    CNA_STUDIO_EXPECT_EQ(assets.getPresenceProbeCount() - beforeOne, std::uint64_t{1});
}

CNA_STUDIO_TEST(TheWatcherIsWhatMakesAnOutsideDeletionVisible)
{
    // The strategy's default path: half a second, paid by a loop that was already stat-ing every
    // tracked file. Nothing else in Studio has to remember to refresh anything.
    ScopedProject project{"watcherpresence"};
    project.write("Assets/a.png");

    AssetDatabase assets;
    assets.setProjectRoot(project.root());
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);

    const Uuid id = assets.findByPath("Assets/a.png")->id;
    std::filesystem::remove(std::filesystem::path{project.root()} / "Assets" / "a.png");
    CNA_STUDIO_EXPECT(!assets.isMissing(id));

    AssetWatcher watcher;
    const AssetWatchResult result = watcher.poll(assets, watcher.getInterval());
    CNA_STUDIO_EXPECT(result.polled);
    CNA_STUDIO_EXPECT_EQ(result.removed.size(), std::size_t{1});

    CNA_STUDIO_EXPECT(assets.isMissing(id));
    CNA_STUDIO_EXPECT_EQ(assets.getMissingCount(), std::size_t{1});

    // And back again when the file returns, so a `git checkout` fixes the browser without a
    // restart.
    project.write("Assets/a.png");
    const AssetWatchResult back = watcher.poll(assets, watcher.getInterval());
    CNA_STUDIO_EXPECT(back.polled);
    CNA_STUDIO_EXPECT(!assets.isMissing(id));
    CNA_STUDIO_EXPECT_EQ(assets.getMissingCount(), std::size_t{0});
}

// ------------------------------------------------------------------------------------------------
// Reimport (STUDIO-09010)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Show in the system file manager (STUDIO-09011)
// ------------------------------------------------------------------------------------------------

CNA_STUDIO_TEST(TheRevealCommandIsBuiltCorrectlyForThisPlatform)
{
    // What gets run is asserted on a machine with no desktop, which is every machine these tests
    // run on. A reveal that quoted its path wrongly would otherwise be found by a user rather than
    // by CI -- and the Windows form in particular is a detail nobody remembers twice.
    ScopedProject project{"revealcommand"};
    project.write("Assets/Textures/hero.png");

    const std::string file =
        (std::filesystem::path{project.root()} / "Assets" / "Textures" / "hero.png")
            .generic_string();

    const StudioRevealCommand command = studioRevealCommand(file);
    CNA_STUDIO_EXPECT(command.isValid());
    CNA_STUDIO_EXPECT(command.argv.size() >= 2);

#if defined(_WIN32)
    CNA_STUDIO_EXPECT_EQ(command.argv[0], std::string{"explorer.exe"});

    // The comma is part of the switch and there is no space after it: `explorer /select, C:\x`
    // opens the user's documents folder instead of the file.
    CNA_STUDIO_EXPECT_EQ(command.argv[1], "/select," + file);
    CNA_STUDIO_EXPECT(command.selectsTheFile);
#elif defined(__APPLE__)
    CNA_STUDIO_EXPECT_EQ(command.argv[1], std::string{"-R"});
    CNA_STUDIO_EXPECT_EQ(command.argv[2], file);
    CNA_STUDIO_EXPECT(command.selectsTheFile);
#else
    CNA_STUDIO_EXPECT_EQ(command.argv[0], std::string{"xdg-open"});

    // The containing *folder*, because `xdg-open` on a file opens it in whatever application claims
    // the type -- an image viewer for a texture, which is a different action from the one asked
    // for. And reported as not selecting the file, so a caller does not promise what the desktop
    // will not do.
    CNA_STUDIO_EXPECT(command.argv[1].find("hero.png") == std::string::npos);
    CNA_STUDIO_EXPECT(command.argv[1].find("Textures") != std::string::npos);
    CNA_STUDIO_EXPECT(!command.selectsTheFile);

    // A directory is passed through as itself rather than having its parent taken.
    const std::string folder =
        (std::filesystem::path{project.root()} / "Assets" / "Textures").generic_string();
    const StudioRevealCommand onFolder = studioRevealCommand(folder);
    CNA_STUDIO_EXPECT(onFolder.isValid());
    CNA_STUDIO_EXPECT(onFolder.argv[1].find("Textures") != std::string::npos);
#endif

    // Nothing to show is not a command.
    CNA_STUDIO_EXPECT(!studioRevealCommand({}).isValid());
}

CNA_STUDIO_TEST(RevealingSomethingThatIsNotThereIsRefusedWithAReason)
{
    // Rather than launching a file manager onto a path that does not exist, which opens somewhere
    // arbitrary and looks like the editor lost the file.
    std::string problem;
    CNA_STUDIO_EXPECT(!studioRevealInFileManager("/no/such/path/at/all.png", &problem));
    CNA_STUDIO_EXPECT(!problem.empty());

    CNA_STUDIO_EXPECT(!studioRevealInFileManager({}, &problem));
    CNA_STUDIO_EXPECT(!problem.empty());
}

// ------------------------------------------------------------------------------------------------
// Favourites and recent assets (STUDIO-09007)
// ------------------------------------------------------------------------------------------------

CNA_STUDIO_TEST(AFavouriteIsADecisionAndRecentIsASideEffect)
{
    // Kept apart rather than merged into one "quick access" list, because they answer different
    // questions: a favourite stays until it is unmade, and a recent entry is pushed out by the next
    // thing. A list that mixed them would lose a deliberate choice to a morning's browsing.
    StudioAssetShortcuts shortcuts;

    const Uuid a = Uuid::generate();
    const Uuid b = Uuid::generate();
    const Uuid c = Uuid::generate();

    CNA_STUDIO_EXPECT(shortcuts.toggleFavourite(a));
    CNA_STUDIO_EXPECT(shortcuts.toggleFavourite(b));
    CNA_STUDIO_EXPECT(shortcuts.isFavourite(a));

    // Appended rather than prepended: a list that reordered itself every time one was added would
    // make the user hunt for the one they starred last week.
    CNA_STUDIO_EXPECT_EQ(shortcuts.favourites.front().toString(), a.toString());

    CNA_STUDIO_EXPECT(!shortcuts.toggleFavourite(a));
    CNA_STUDIO_EXPECT(!shortcuts.isFavourite(a));
    CNA_STUDIO_EXPECT_EQ(shortcuts.favourites.size(), std::size_t{1});

    // Recent *is* the list that moves, and it moves to the front.
    CNA_STUDIO_EXPECT(shortcuts.remember(a, 8));
    CNA_STUDIO_EXPECT(shortcuts.remember(b, 8));
    CNA_STUDIO_EXPECT(shortcuts.remember(c, 8));
    CNA_STUDIO_EXPECT_EQ(shortcuts.recent.front().toString(), c.toString());

    CNA_STUDIO_EXPECT(shortcuts.remember(a, 8));
    CNA_STUDIO_EXPECT_EQ(shortcuts.recent.front().toString(), a.toString());
    CNA_STUDIO_EXPECT_EQ(shortcuts.recent.size(), std::size_t{3});

    // Already first, so nothing changed -- which is what stops clicking one asset rewriting the
    // file once a frame.
    CNA_STUDIO_EXPECT(!shortcuts.remember(a, 8));

    // Bounded, oldest out first.
    for (int i = 0; i < 10; ++i) { (void)shortcuts.remember(Uuid::generate(), 4); }
    CNA_STUDIO_EXPECT_EQ(shortcuts.recent.size(), std::size_t{4});

    // A nil id is what clearing the selection looks like, and it is not an entry.
    CNA_STUDIO_EXPECT(!shortcuts.remember(Uuid{}, 8));
    CNA_STUDIO_EXPECT(!shortcuts.toggleFavourite(Uuid{}));
}

CNA_STUDIO_TEST(ShortcutsSurviveARestartAndDropAssetsThatWentAway)
{
    ScopedProject project{"shortcutstore"};
    project.write("Assets/a.png");
    project.write("Assets/b.png");

    AssetDatabase assets;
    assets.setProjectRoot(project.root());
    CNA_STUDIO_EXPECT(assets.scan("Assets").succeeded);

    const Uuid a = assets.findByPath("Assets/a.png")->id;
    const Uuid b = assets.findByPath("Assets/b.png")->id;
    const Uuid gone = Uuid::generate();

    const std::string path =
        (std::filesystem::path{project.root()} / "shortcuts.json").generic_string();
    const StudioAssetShortcutStore store{path};

    StudioAssetShortcuts written;
    (void)written.toggleFavourite(a);
    (void)written.toggleFavourite(gone);
    (void)written.remember(b, StudioAssetShortcutStore::kMaximumRecent);

    std::string problem;
    CNA_STUDIO_EXPECT(store.save(written, &problem));
    CNA_STUDIO_EXPECT(problem.empty());

    StudioAssetShortcuts read = store.load();
    CNA_STUDIO_EXPECT_EQ(read.favourites.size(), std::size_t{2});
    CNA_STUDIO_EXPECT_EQ(read.recent.size(), std::size_t{1});
    CNA_STUDIO_EXPECT(read.isFavourite(a));

    // Ids rather than paths, so a favourite survives the file being moved -- and pruning is what
    // takes out the one whose asset is gone for good.
    CNA_STUDIO_EXPECT_EQ(read.prune(assets), std::size_t{1});
    CNA_STUDIO_EXPECT(read.isFavourite(a));
    CNA_STUDIO_EXPECT(!read.isFavourite(gone));

    // A file that is not there, and one that is not JSON, both read as empty rather than as a
    // failure: a corrupt convenience file must not cost a project its opening.
    CNA_STUDIO_EXPECT(StudioAssetShortcutStore{path + ".missing"}.load().isEmpty());
    {
        std::ofstream stream{path, std::ios::binary | std::ios::trunc};
        stream << "{ not json";
    }
    CNA_STUDIO_EXPECT(store.load().isEmpty());

    // Two projects with the same name in different places do not share a file.
    const std::string one = StudioAssetShortcutStore::defaultPathFor("/a/Game/Game.cnaproject");
    const std::string two = StudioAssetShortcutStore::defaultPathFor("/b/Game/Game.cnaproject");
    if (!one.empty())
    {
        CNA_STUDIO_EXPECT(one != two);

        // And the name is in there, so somebody who opens the directory can tell which is which.
        CNA_STUDIO_EXPECT(one.find("Game") != std::string::npos);
    }
    CNA_STUDIO_EXPECT(StudioAssetShortcutStore::defaultPathFor({}).empty());
}

// ------------------------------------------------------------------------------------------------
// Creating a material (STUDIO-10007)
// ------------------------------------------------------------------------------------------------

