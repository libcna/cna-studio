// SPDX-License-Identifier: MS-PL
/**
 * @file StudioRecoveryTests.cpp
 * @brief Work a crash would have cost is written down, offered once, and never replaces anything by itself.
 */

#include "TestHarness.hpp"

#include "CNA/Studio/Core/Uuid.hpp"
#include "CNA/Studio/StudioContext.hpp"
#include "CNA/Studio/StudioRecovery.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace CNA::Studio;

namespace
{
    /** @brief A project and a place for snapshots, removed on the way out. */
    class Scratch
    {
    public:
        explicit Scratch(const std::string& name)
            : root_{std::filesystem::temp_directory_path() / ("cna-studio-recovery-" + name)}
        {
            std::filesystem::remove_all(root_);
            std::filesystem::create_directories(root_ / "snapshots");
            std::ofstream{project()} << R"({"formatVersion":1,"name":"Game","kind":"CnaNative","assetDirectory":"Assets"})";
        }
        ~Scratch() { std::error_code ignored; std::filesystem::remove_all(root_, ignored); }
        Scratch(const Scratch&) = delete;
        Scratch& operator=(const Scratch&) = delete;

        [[nodiscard]] std::string snapshots() const { return (root_ / "snapshots").generic_string(); }
        [[nodiscard]] std::string project() const { return (root_ / "Game.cnaproject").generic_string(); }
        [[nodiscard]] std::size_t count() const
        {
            const std::filesystem::directory_iterator files{root_ / "snapshots"};
            return static_cast<std::size_t>(std::count_if(begin(files), end(files), [](const auto& file) { return file.is_regular_file(); }));
        }

    private:
        std::filesystem::path root_;
    };

    /** @brief One run of Studio over a scratch project. A second one is what follows a crash. */
    struct Studio
    {
        StudioContext context;
        std::vector<std::string> log;
        StudioRecoverySession recovery{context};

        Studio(const Scratch& scratch, double interval)
        {
            context.setLogSink([this](LogSeverity, const std::string& message) { log.push_back(message); });
            recovery.setDirectory(scratch.snapshots());
            recovery.setIntervalSeconds(interval);
            CNA_STUDIO_EXPECT(context.openProject(scratch.project()));
        }

        void leaveUnsaved(const std::string& name)
        {
            context.getScene().setName(name);
            context.getHistory().markUnsaved();
            recovery.update(2.0);
        }
    };
}

CNA_STUDIO_TEST(ASnapshotIsWrittenWhileTheSceneIsUnsavedAndDroppedOnceItIsSaved)
{
    const Scratch scratch{"writes"};
    Studio studio{scratch, 1.0};
    studio.recovery.update(2.0);
    CNA_STUDIO_EXPECT_EQ(scratch.count(), std::size_t{0});

    studio.leaveUnsaved("Level01");
    CNA_STUDIO_EXPECT_EQ(scratch.count(), std::size_t{1});

    // Otherwise the next start offers work that is already saved, and users learn to dismiss it.
    studio.context.getHistory().markSaved();
    studio.recovery.update(0.1);
    CNA_STUDIO_EXPECT_EQ(scratch.count(), std::size_t{0});
}

CNA_STUDIO_TEST(AnAutosaveIntervalOfZeroWritesNothing)
{
    const Scratch scratch{"off"};
    Studio studio{scratch, 0.0};
    for (int i = 0; i < 100; ++i) { studio.leaveUnsaved("Level01"); }
    CNA_STUDIO_EXPECT_EQ(scratch.count(), std::size_t{0});
}

CNA_STUDIO_TEST(WorkFromAPreviousSessionIsOfferedAndRecoveredOnlyWhenAsked)
{
    const Scratch scratch{"recover"};
    { Studio crashed{scratch, 1.0}; crashed.leaveUnsaved("Level01"); }

    // Autosave turned off after the crash does not hide the work that is already on disk.
    Studio next{scratch, 0.0};
    CNA_STUDIO_EXPECT(next.recovery.scan());
    CNA_STUDIO_EXPECT(next.recovery.hasRecoverable());
    CNA_STUDIO_EXPECT(next.context.getScene().getName() != "Level01");

    CNA_STUDIO_EXPECT(next.recovery.recover());
    CNA_STUDIO_EXPECT_EQ(next.context.getScene().getName(), std::string{"Level01"});
    CNA_STUDIO_EXPECT(!next.recovery.hasRecoverable());
    // It was never saved anywhere, and the history must not claim that it was.
    CNA_STUDIO_EXPECT(next.context.getHistory().isDirty());
}

CNA_STUDIO_TEST(DiscardingRemovesTheSnapshotAndTheOffer)
{
    const Scratch scratch{"discard"};
    { Studio crashed{scratch, 1.0}; crashed.leaveUnsaved("Level01"); }
    Studio next{scratch, 0.0};
    CNA_STUDIO_EXPECT(next.recovery.scan());
    CNA_STUDIO_EXPECT(next.recovery.discard());
    CNA_STUDIO_EXPECT(!next.recovery.hasRecoverable());
    CNA_STUDIO_EXPECT(!next.recovery.discard());
    CNA_STUDIO_EXPECT_EQ(scratch.count(), std::size_t{0});
}

CNA_STUDIO_TEST(AutosaveNeverOverwritesWorkThatIsWaitingToBeRecovered)
{
    // Snapshots are named by scene, so this session's would replace the one not answered for yet.
    const Scratch scratch{"suspend"};
    { Studio crashed{scratch, 1.0}; crashed.leaveUnsaved("Hours of work"); }
    Studio next{scratch, 1.0};
    CNA_STUDIO_EXPECT(next.recovery.scan());
    if (!next.recovery.hasRecoverable()) { return; }
    next.context.getScene().setSceneId(next.recovery.recoverable()->sceneId);
    for (int i = 0; i < 10; ++i) { next.leaveUnsaved("Seconds of work"); }

    // Said once, however long it goes on.
    CNA_STUDIO_EXPECT_EQ(std::count_if(next.log.begin(), next.log.end(), [](const std::string& line) {
        return line.find("Autosave is suspended") != std::string::npos; }), 1);
    CNA_STUDIO_EXPECT(next.recovery.recover());
    CNA_STUDIO_EXPECT_EQ(next.context.getScene().getName(), std::string{"Hours of work"});
}

CNA_STUDIO_TEST(ARecoveredSceneGoesBackToItsOwnFileAndNotIntoTheOneThatIsOpen)
{
    const Scratch scratch{"which"};
    const std::filesystem::path folder = std::filesystem::path{scratch.project()}.parent_path();
    const std::string first = (folder / "Scenes/First.cnascene").generic_string(), second = (folder / "Scenes/Second.cnascene").generic_string();
    {
        Studio crashed{scratch, 1.0};
        crashed.context.newScene("First");
        CNA_STUDIO_EXPECT(crashed.context.saveScene(first));
        crashed.context.newScene("Second");
        CNA_STUDIO_EXPECT(crashed.context.saveScene(second));
        crashed.leaveUnsaved("Second, and hours of work");
    }
    const auto read = [](const std::string& path) { std::ifstream stream{path}; return std::string{std::istreambuf_iterator<char>{stream}, {}}; };
    const std::string before = read(first);

    Studio next{scratch, 1.0};
    CNA_STUDIO_EXPECT(next.context.openScene(first));
    CNA_STUDIO_EXPECT(next.recovery.scan());
    const std::string offer = next.recovery.describe();
    CNA_STUDIO_EXPECT(offer.find("Second, and hours of work") != std::string::npos);
    CNA_STUDIO_EXPECT(offer.find("less than a minute ago") != std::string::npos);
    CNA_STUDIO_EXPECT(offer.find("Scenes/Second.cnascene") != std::string::npos);
    CNA_STUDIO_EXPECT(next.recovery.recover());
    CNA_STUDIO_EXPECT_EQ(next.context.getScenePath(), second);
    CNA_STUDIO_EXPECT(next.context.saveScene());
    CNA_STUDIO_EXPECT_EQ(read(first), before);
    CNA_STUDIO_EXPECT(read(second).find("hours of work") != std::string::npos);
}

CNA_STUDIO_TEST(EveryUnsavedSceneIsOfferedAndWhatWasGivenUpIsNot)
{
    const Scratch scratch{"several"};
    {
        Studio crashed{scratch, 1.0};
        crashed.leaveUnsaved("One");
        crashed.context.newScene("Two");
        crashed.leaveUnsaved("Two");
        crashed.context.newScene("Three");
        crashed.leaveUnsaved("Three");
        // The user said that the changes of the third are not wanted.
        crashed.recovery.discardForCurrentScene();
    }
    CNA_STUDIO_EXPECT_EQ(scratch.count(), std::size_t{2});
    Studio next{scratch, 1.0};
    CNA_STUDIO_EXPECT(next.recovery.scan());
    // Saving something else over a scene that waits for an answer does not answer for the user.
    next.context.getScene().setSceneId(next.recovery.recoverable()->sceneId);
    next.recovery.discardForCurrentScene();
    CNA_STUDIO_EXPECT_EQ(scratch.count(), std::size_t{2});
    CNA_STUDIO_EXPECT(next.recovery.discard());
    CNA_STUDIO_EXPECT(next.recovery.hasRecoverable());
    CNA_STUDIO_EXPECT(next.recovery.discard());
    CNA_STUDIO_EXPECT(!next.recovery.hasRecoverable());
    CNA_STUDIO_EXPECT_EQ(formatRecoveryAge(61), std::string{"1 minute ago"});
    CNA_STUDIO_EXPECT_EQ(formatRecoveryAge(7300), std::string{"2 hours ago"});
    CNA_STUDIO_EXPECT_EQ(formatRecoveryAge(3 * 86400), std::string{"3 days ago"});
}
