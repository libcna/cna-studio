// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/PlaySession.hpp"

#include <filesystem>
#include <fstream>

using namespace CNA::Gameplay;
namespace Json = CNA::Studio::Json;
using CNA::Studio::StudioMessage;
using CNA::Studio::StudioMessageType;
using Session = CNA::Gameplay::PlaySession;

namespace
{
    class Mover final : public Behaviour
    {
    public:
        static void describe(ComponentType<Mover>& type) { type.field("speed", &Mover::speed); }
        float speed = 1.0f;
    protected:
        void onFixedUpdate(float step) override { transform().position.x += input().axis("MoveX") * speed * step; }
    };

    struct ProjectOnDisk
    {
        std::filesystem::path root = std::filesystem::temp_directory_path() / "cna-gameplay-session";
        ProjectOnDisk()
        {
            std::filesystem::remove_all(root);
            std::filesystem::create_directories(root / "Scenes");
            std::filesystem::create_directories(root / "Assets");
            write("Game.cnaproject", R"({"formatVersion": 1, "name": "Game", "startupScene": "Scenes/Main.cnascene"})");
            write("Assets/new.txt", "x");
            write("Scenes/Main.cnascene", R"({"formatVersion": 2, "coordinates": "yUp", "name": "Main", "entities": [
                {"id": "00000000-0000-4000-8000-000000000001", "name": "Cube", "components": {"Test.Mover": {"speed": 6}}}]})");
        }
        ~ProjectOnDisk() { std::filesystem::remove_all(root); }
        void write(const std::string& path, const std::string& text) const { std::ofstream{root / path} << text; }
        [[nodiscard]] std::string file() const { return (root / "Game.cnaproject").generic_string(); }
    };
    std::shared_ptr<ComponentTypes> gameTypes()
    {
        auto types = std::make_shared<ComponentTypes>();
        types->add<Mover>("Test.Mover");
        return types;
    }
    InputSnapshot right()
    {
        InputSnapshot keys;
        keys.down = {"D"};
        return keys;
    }
    constexpr float kFrame = World::kDefaultFixedStep;
}

CNA_STUDIO_TEST(TheSavedSceneRunsAndMovesByInput)
{
    const ProjectOnDisk project;
    Session session{gameTypes()};
    CNA_STUDIO_EXPECT_EQ(session.openProject(project.file()), std::string{});
    CNA_STUDIO_EXPECT_EQ(session.openScene(), std::string{});
    for (int i = 0; i < 60; ++i) { session.frame(kFrame, right()); }
    CNA_STUDIO_EXPECT(std::fabs(session.world()->find("Cube")->transform().position.x - 6.0f) < 1e-3f);
    // Running a game writes nothing beside its assets.
    CNA_STUDIO_EXPECT(!std::filesystem::exists(project.root / "Assets/new.txt.cnaasset"));
}

CNA_STUDIO_TEST(TwoRunsWithTheSameInputEndTheSame)
{
    const ProjectOnDisk project;
    const auto run = [&] {
        Session session{gameTypes()};
        (void)session.openProject(project.file());
        (void)session.openScene();
        for (int i = 0; i < 100; ++i) { session.frame(i % 3 == 0 ? 0.031f : 0.007f, i % 7 < 4 ? right() : InputSnapshot{}); }
        return Json::write(describeWorld(*session.world()));
    };
    CNA_STUDIO_EXPECT_EQ(run(), run());
}

CNA_STUDIO_TEST(StudioCanPauseStepEditAndSteer)
{
    const ProjectOnDisk project;
    Session session{gameTypes()};
    (void)session.openProject(project.file());
    (void)session.openScene();
    Session::Outbox outbox;
    const auto send = [&](StudioMessageType type) { StudioMessage m; m.type = type; session.handle(m, outbox); };
    const auto x = [&] { return session.world()->find("Cube")->transform().position.x; };

    CNA::Studio::PlayerInputSnapshot keys;
    keys.keys = {"D"};
    session.handle(StudioMessage::makeInput(keys), outbox);
    session.frame(kFrame, {});
    CNA_STUDIO_EXPECT(std::fabs(x() - 0.1f) < 1e-4f);

    send(StudioMessageType::Pause);
    session.frame(1.0f, {});
    CNA_STUDIO_EXPECT(std::fabs(x() - 0.1f) < 1e-4f);
    session.handle(StudioMessage::makeSetProperty(session.world()->find("Cube")->id(), "Test.Mover", "speed", PropertyValue{60.0f}), outbox);
    send(StudioMessageType::StepFrame);
    session.frame(1.0f, {});
    session.frame(1.0f, {});
    CNA_STUDIO_EXPECT(std::fabs(x() - 1.1f) < 1e-4f);
    CNA_STUDIO_EXPECT(outbox.empty());

    session.handle(StudioMessage::makeLoadScene("Scenes/None.cnascene"), outbox);
    CNA_STUDIO_EXPECT_EQ(outbox.size(), std::size_t{1});
    CNA_STUDIO_EXPECT(session.world() != nullptr);  // The running scene stays.
    send(StudioMessageType::Quit);
    CNA_STUDIO_EXPECT(session.shouldQuit());
}
