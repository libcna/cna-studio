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

CNA_STUDIO_TEST(AKeyHeldFromOneSceneToTheNextIsNotPressedAnew)
{
    const ProjectOnDisk project;
    Session session{gameTypes()};
    CNA_STUDIO_EXPECT_EQ(session.openProject(project.file()), std::string{});
    CNA_STUDIO_EXPECT_EQ(session.openScene(), std::string{});
    InputSnapshot jump = right();
    jump.down.insert("Space");
    session.frame(kFrame, jump);
    CNA_STUDIO_EXPECT(session.world()->input().wasPressed("Jump"));
    CNA_STUDIO_EXPECT_EQ(session.openScene(), std::string{});
    session.frame(kFrame, jump);
    CNA_STUDIO_EXPECT(session.world()->input().isDown("Jump"));
    CNA_STUDIO_EXPECT(!session.world()->input().wasPressed("Jump"));
    session.frame(kFrame, {});
    CNA_STUDIO_EXPECT(session.world()->input().wasReleased("Jump"));
}

CNA_STUDIO_TEST(TheMouseThatIsHeldTellsHowFarItWent)
{
    const ProjectOnDisk project;
    Session session{gameTypes()};
    (void)session.openProject(project.file());
    (void)session.openScene();
    InputSnapshot mouse;
    mouse.pointer = {100.0f, 50.0f};
    mouse.moved = {7.0f, -3.0f};
    session.frame(kFrame, mouse);
    CNA_STUDIO_EXPECT(session.world()->input().pointerDelta() == (Vector2{100.0f, 50.0f}));
    session.world()->input().holdPointer(true);
    session.frame(kFrame, mouse);
    CNA_STUDIO_EXPECT(session.world()->input().pointerDelta() == (Vector2{7.0f, -3.0f}));
    // The next scene may be a menu, which needs the pointer.
    (void)session.openScene();
    CNA_STUDIO_EXPECT(!session.world()->input().holdsPointer());

    session.world()->input().rumble(2.0f, 0.5f, 0.25f);
    const auto wanted = session.world()->input().takeRumble();
    CNA_STUDIO_EXPECT(wanted && wanted->heavy == 1.0f && wanted->light == 0.5f && wanted->seconds == 0.25f);
    CNA_STUDIO_EXPECT(!session.world()->input().takeRumble());
}

CNA_STUDIO_TEST(ATriggerIsAButtonAndAnAxisAndTheGamepadIsKnownByItsUse)
{
    Input input;
    InputMap map;
    map.actions = {{"Fire", {"MouseLeft", "PadRightTrigger"}}};
    map.axes = {{"Pedals", {}, {}, {"PadRightTrigger", "-PadLeftTrigger"}}};
    input.setMap(map);
    InputSnapshot rest;
    rest.axes = {{"PadLeftX", 0.1f}, {"PadLeftTrigger", 0.0f}, {"PadRightTrigger", 0.0f}};
    input.update(rest);
    CNA_STUDIO_EXPECT(!input.byGamepad() && !input.isDown("Fire"));

    InputSnapshot pulled = rest;
    pulled.axes["PadRightTrigger"] = 0.75f;
    input.update(pulled);
    CNA_STUDIO_EXPECT(input.byGamepad() && input.wasPressed("Fire"));
    CNA_STUDIO_EXPECT_EQ(input.axis("Pedals"), 0.75f);
    CNA_STUDIO_EXPECT_EQ(input.pressedKey(), std::string{"PadRightTrigger"});
    pulled.axes["PadLeftTrigger"] = 1.0f;
    input.update(pulled);
    CNA_STUDIO_EXPECT_EQ(input.axis("Pedals"), -0.25f);

    input.update(rest);
    CNA_STUDIO_EXPECT(input.byGamepad() && input.wasReleased("Fire"));
    // A table that is knocked against is not a hand on the mouse.
    InputSnapshot mouse = rest;
    mouse.pointer = {1.0f, 0.0f};
    input.update(mouse);
    CNA_STUDIO_EXPECT(input.byGamepad());
    mouse.pointer = {40.0f, 0.0f};
    input.update(mouse);
    CNA_STUDIO_EXPECT(!input.byGamepad());
    InputSnapshot stick = mouse;
    stick.axes["PadLeftX"] = -0.9f;
    input.update(stick);
    CNA_STUDIO_EXPECT(input.byGamepad());
    InputSnapshot key = mouse;
    key.down.insert("W");
    input.update(key);
    CNA_STUDIO_EXPECT(!input.byGamepad());
}

CNA_STUDIO_TEST(ThePlayerChoosesTheKeysAndTheyStayChosen)
{
    const ProjectOnDisk project;
    Session session{gameTypes()};
    (void)session.openProject(project.file());
    (void)session.openScene();
    InputSnapshot keys;
    keys.down.insert("K");
    session.frame(kFrame, keys);
    CNA_STUDIO_EXPECT_EQ(session.world()->input().pressedKey(), std::string{"K"});
    CNA_STUDIO_EXPECT(!session.world()->input().isDown("Jump"));
    CNA_STUDIO_EXPECT(session.world()->rebind("Jump", {"K"}));
    CNA_STUDIO_EXPECT(session.world()->rebind("MoveX-", {"L"}));
    CNA_STUDIO_EXPECT(!session.world()->rebind("Nothing", {"K"}));
    CNA_STUDIO_EXPECT(!session.world()->rebind("MoveX", {"K"}));
    CNA_STUDIO_EXPECT(session.world()->input().isDown("Jump"));
    session.frame(kFrame, keys);
    CNA_STUDIO_EXPECT(session.world()->input().pressedKey().empty());

    (void)session.openScene();
    keys.down.insert("L");
    session.frame(kFrame, keys);
    CNA_STUDIO_EXPECT(session.world()->input().isDown("Jump"));
    CNA_STUDIO_EXPECT_EQ(session.world()->input().axis("MoveX"), -1.0f);

    CNA_STUDIO_EXPECT(session.world()->rebind("Jump", {}));
    (void)session.openScene();
    CNA_STUDIO_EXPECT(!(session.world()->input().keysOf("Jump") == std::vector<std::string>{"K"}));
    CNA_STUDIO_EXPECT(session.world()->input().keysOf("MoveX-") == std::vector<std::string>{"L"});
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
