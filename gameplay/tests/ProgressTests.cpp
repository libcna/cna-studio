// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/PlaySession.hpp"

#include <filesystem>
#include <fstream>

using namespace CNA::Gameplay;
namespace fs = std::filesystem;

namespace
{
    struct Place
    {
        explicit Place(const char* name) : path(fs::temp_directory_path() / name) { fs::remove_all(path); }
        ~Place() { fs::remove_all(path); }
        fs::path path;
    };
}

CNA_STUDIO_TEST(ProgressIsSavedAndReadAgain)
{
    const Place place{"cna-gameplay-progress"};
    Progress one{place.path / "Hra \u017elu\u0165"};
    CNA_STUDIO_EXPECT(!one.isSaved() && !one.load().empty());
    one.set("coins", 12);
    one.set("name", "\u017dofie");
    one.set("won", true);
    CNA_STUDIO_EXPECT(one.save().empty() && one.save("slot-2").empty());
    Progress two{place.path / "Hra \u017elu\u0165"};
    CNA_STUDIO_EXPECT(two.load().empty());
    CNA_STUDIO_EXPECT(two.integer("coins") == 12 && two.text("name") == "\u017dofie" && two.flag("won"));
    CNA_STUDIO_EXPECT(two.integer("none", 7) == 7 && two.text("none", "x") == "x" && !two.has("none"));
    two.erase();
    CNA_STUDIO_EXPECT(!two.isSaved() && two.isSaved("slot-2"));
}

CNA_STUDIO_TEST(ProgressKeepsWhatItHasWhenTheFileIsDamaged)
{
    const Place place{"cna-gameplay-progress-damaged"};
    Progress progress{place.path};
    progress.set("level", 3);
    CNA_STUDIO_EXPECT(progress.save().empty());
    for (const char* text : {"", "{", "[]", "{\"version\":1}", "{\"version\":2,\"values\":{\"level\":9}}"})
    {
        std::ofstream{place.path / "save.json"} << text;
        CNA_STUDIO_EXPECT(!progress.load().empty());
        CNA_STUDIO_EXPECT_EQ(progress.integer("level"), 3);
    }
}

CNA_STUDIO_TEST(ProgressLeavesItsDirectoryForNoName)
{
    const Place place{"cna-gameplay-progress-names"};
    Progress progress{place.path / "in"};
    for (const char* name : {"../out", "a/b", "a\\b", ".", "..", "a b", "C:"})
    {
        CNA_STUDIO_EXPECT(!progress.save(name).empty() && !progress.load(name).empty() && !progress.isSaved(name));
        progress.erase(name);
    }
    CNA_STUDIO_EXPECT(!fs::exists(place.path / "out.json"));
    CNA_STUDIO_EXPECT(!Progress{}.save().empty());
    CNA_STUDIO_EXPECT(saveDirectory("a/b:c").filename() == fs::path{"a_b_c"} || saveDirectory("a").empty());
}

CNA_STUDIO_TEST(ProgressOutlivesTheSceneAndSettingsTheGame)
{
    const Place place{"cna-gameplay-progress-session"};
    fs::create_directories(place.path / "Assets");
    fs::create_directories(place.path / "Scenes");
    std::ofstream{place.path / "Game.cnaproject"} << R"({"formatVersion":1,"name":"Game","assetDirectory":"Assets","startupScene":"Scenes/One.cnascene"})";
    for (const char* name : {"One", "Two"}) { std::ofstream{place.path / "Scenes" / (std::string{name} + ".cnascene")} << R"({"formatVersion":1,"name":")" << name << R"(","entities":[]})"; }
    const auto open = [&](PlaySession& session) {
        session.setSaveDirectory(place.path / "saves");
        CNA_STUDIO_EXPECT_EQ(session.openProject((place.path / "Game.cnaproject").string()), std::string{});
        CNA_STUDIO_EXPECT_EQ(session.openScene(), std::string{});
    };
    {
        PlaySession session{std::make_shared<ComponentTypes>()};
        open(session);
        session.world()->progress().set("coins", 5);
        session.world()->settings().set("volume", 0.25);
        CNA_STUDIO_EXPECT(session.world()->settings().save().empty());
        session.world()->loadScene("Scenes/Two.cnascene");
        session.frame(0.016f, {});
        CNA_STUDIO_EXPECT_EQ(session.scenePath(), std::string{"Scenes/Two.cnascene"});
        CNA_STUDIO_EXPECT_EQ(session.world()->progress().integer("coins"), 5);

        // With a fade the old scene stays until the picture is dark.
        session.world()->loadScene("Scenes/One.cnascene", 0.5f);
        for (int i = 0; i < 4; ++i) { session.frame(0.1f, {}); }
        CNA_STUDIO_EXPECT_EQ(session.scenePath(), std::string{"Scenes/Two.cnascene"});
        CNA_STUDIO_EXPECT(session.world()->curtain() > 0.7f && session.world()->curtain() < 0.9f);
        for (int i = 0; i < 2; ++i) { session.frame(0.1f, {}); }
        CNA_STUDIO_EXPECT_EQ(session.scenePath(), std::string{"Scenes/One.cnascene"});
        CNA_STUDIO_EXPECT(session.world()->curtain() > 0.7f);
        for (int i = 0; i < 6; ++i) { session.frame(0.1f, {}); }
        CNA_STUDIO_EXPECT(session.world()->curtain() == 0.0f);
    }
    PlaySession again{std::make_shared<ComponentTypes>()};
    open(again);
    CNA_STUDIO_EXPECT(again.world()->settings().number("volume", 1.0) == 0.25 && !again.world()->progress().has("coins"));
}
