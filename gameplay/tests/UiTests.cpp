// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/SceneView.hpp"
#include "CNA/Gameplay/Ui.hpp"
#include "CNA/Studio/Assets/AssetDatabase.hpp"

#include <filesystem>
#include <functional>

using namespace CNA::Gameplay;
namespace fs = std::filesystem;

namespace
{
    constexpr float kAspect = 16.0f / 9.0f;

    /** @brief At the top of a menu; notes what it is told, and does what a test wants. */
    class Listener final : public Behaviour
    {
    public:
        std::vector<std::string> heard;
        std::function<void(const UiEvent&)> does;
        int jumps = 0, shots = 0;
    protected:
        void onUi(const UiEvent& event) override
        {
            heard.push_back(event.element.name() + (event.kind == UiEvent::Kind::Clicked ? "!" : event.kind == UiEvent::Kind::Changed ? "~" : "."));
            if (does) { does(event); }
        }
        void onUpdate(float) override
        {
            jumps += input().wasPressed("Jump") ? 1 : 0;
            shots += input().wasPressed("Fire") ? 1 : 0;
        }
    };

    struct Stage
    {
        World world{std::make_shared<ComponentTypes>()};
        Entity& menu = world.createEntity("Menu");
        Listener& listener = menu.add<Listener>();
        InputSnapshot devices;

        Stage() { devices.surface = {1280.0f, 720.0f}; devices.pointer = {640.0f, 700.0f}; UiElement& element = menu.add<UiElement>(); element.stretch = UiStretch::Both; }

        template <typename T>
        T& make(const char* name, Entity& in, Vector2 size = {200.0f, 40.0f})
        {
            Entity& entity = world.createEntity(name, &in);
            UiElement& element = entity.add<UiElement>();
            element.size = size;
            element.anchor = ScreenAnchor::TopLeft;
            return entity.add<T>();
        }
        void frame(float seconds = 1.0f / 60.0f)
        {
            world.input().update(devices);
            world.advance(seconds);
            devices.typed.clear();
            devices.wheel = 0.0f;
        }
        /** @brief Down in one frame, up in the next. */
        void tap(const char* key) { devices.down.insert(key); frame(); devices.down.erase(key); frame(); }
        void click(Vector2 at) { devices.pointer = at; frame(); tap("MouseLeft"); }
        UiBox boxOf(const Entity& entity, float aspect = kAspect) const
        {
            for (const UiPlace& place : placeUi(world, aspect)) { if (place.entity == &entity) { return place.box; } }
            return {};
        }
        std::string focused() const { return world.ui().focused() != nullptr ? world.ui().focused()->name() : ""; }
    };

    bool same(const UiBox& box, float x, float y, float width, float height)
    {
        const auto near = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
        return near(box.x, x) && near(box.y, y) && near(box.width, width) && near(box.height, height);
    }
}

CNA_STUDIO_TEST(UiBoxesHangOnTheirAnchorsInAWindowOfAnyShape)
{
    Stage stage;
    Entity& corner = stage.make<UiImage>("Corner", stage.menu, {100.0f, 40.0f}).entity();
    corner.get<UiElement>()->anchor = ScreenAnchor::BottomRight;
    corner.transform().position = {-10.0f, 20.0f, 0.0f};  // +Y up: twenty above the edge.
    Entity& inside = stage.make<UiImage>("Inside", corner, {20.0f, 10.0f}).entity();
    inside.get<UiElement>()->anchor = ScreenAnchor::Center;
    Entity& wide = stage.make<UiImage>("Wide", stage.menu, {1.0f, 30.0f}).entity();
    wide.get<UiElement>()->stretch = UiStretch::Width;
    wide.get<UiElement>()->margin = {50.0f, 0.0f};
    for (const float aspect : {1.0f, kAspect, 0.5f})
    {
        const float width = 720.0f * aspect;
        CNA_STUDIO_EXPECT(same(stage.boxOf(stage.menu, aspect), 0, 0, width, 720));
        CNA_STUDIO_EXPECT(same(stage.boxOf(corner, aspect), width - 110, 660, 100, 40));
        CNA_STUDIO_EXPECT(same(stage.boxOf(inside, aspect), width - 70, 675, 20, 10));
        CNA_STUDIO_EXPECT(same(stage.boxOf(wide, aspect), 50, 0, width - 100, 30));
    }
    corner.setEnabled(false);
    CNA_STUDIO_EXPECT(same(stage.boxOf(inside), 0, 0, 0, 0));
}

CNA_STUDIO_TEST(UiLayoutsPutElementsAfterEachOther)
{
    Stage stage;
    UiLayout& layout = stage.make<UiLayout>("List", stage.menu, {220.0f, 400.0f});
    std::vector<Entity*> rows;
    for (const char* name : {"A", "B", "C"}) { rows.push_back(&stage.make<UiButton>(name, layout.entity()).entity()); }
    CNA_STUDIO_EXPECT(same(stage.boxOf(*rows[0]), 10, 10, 200, 40) && same(stage.boxOf(*rows[2]), 10, 110, 200, 40));
    layout.gather = UiGather::End;
    CNA_STUDIO_EXPECT(same(stage.boxOf(*rows[2]), 10, 350, 200, 40));
    // One that is off takes no room, and one that stretches takes what is left.
    rows[1]->setEnabled(false);
    rows[0]->get<UiElement>()->stretch = UiStretch::Height;
    CNA_STUDIO_EXPECT(same(stage.boxOf(*rows[0]), 10, 10, 200, 330) && same(stage.boxOf(*rows[2]), 10, 350, 200, 40));
    rows[1]->setEnabled(true);
    rows[0]->get<UiElement>()->stretch = UiStretch::None;
    layout.gather = UiGather::Begin;
    layout.direction = UiDirection::Grid;
    layout.columns = 2;
    for (Entity* row : rows) { row->get<UiElement>()->stretch = UiStretch::Width; }
    CNA_STUDIO_EXPECT(same(stage.boxOf(*rows[1]), 115, 10, 95, 40) && same(stage.boxOf(*rows[2]), 10, 60, 95, 40));
    layout.direction = UiDirection::Row;
    CNA_STUDIO_EXPECT(same(stage.boxOf(*rows[1]), 10 + 60 + 10, 10, 60, 40));
}

CNA_STUDIO_TEST(UiButtonsAreClickedByTheMouseAndTheGameHearsNothingOfIt)
{
    Stage stage;
    UiButton& play = stage.make<UiButton>("Play", stage.menu);
    stage.click({50.0f, 20.0f});
    CNA_STUDIO_EXPECT(stage.listener.heard == std::vector<std::string>{"Play!"});
    CNA_STUDIO_EXPECT(play.wasClicked() && stage.listener.shots == 0);
    stage.frame();
    CNA_STUDIO_EXPECT(!play.wasClicked());
    // Beside it, it is a shot.
    stage.click({500.0f, 300.0f});
    CNA_STUDIO_EXPECT(stage.listener.heard.size() == 1 && stage.listener.shots == 1);
    // Let go elsewhere, it is nothing at all; nor is a press from elsewhere that ends on it.
    stage.devices.pointer = {50.0f, 20.0f};
    stage.devices.down.insert("MouseLeft");
    stage.frame();
    stage.devices.pointer = {500.0f, 300.0f};
    stage.frame();
    stage.devices.down.clear();
    stage.frame();
    stage.devices.down.insert("MouseLeft");
    stage.frame();
    stage.devices.pointer = {50.0f, 20.0f};
    stage.devices.down.clear();
    stage.frame();
    CNA_STUDIO_EXPECT(stage.listener.heard.size() == 1 && stage.listener.shots == 2);
    play.interactable = false;
    stage.click({50.0f, 20.0f});
    CNA_STUDIO_EXPECT(stage.listener.heard.size() == 1);
    // In a window of another size the same place is elsewhere in pixels.
    play.interactable = true;
    stage.devices.surface = {2560.0f, 1440.0f};
    stage.click({350.0f, 70.0f});
    CNA_STUDIO_EXPECT(stage.listener.heard.size() == 2);
}

CNA_STUDIO_TEST(UiWhatLiesOverAButtonKeepsTheMouseFromIt)
{
    Stage stage;
    stage.make<UiButton>("Under", stage.menu);
    Entity& cover = stage.make<UiImage>("Cover", stage.menu, {100.0f, 40.0f}).entity();
    stage.click({50.0f, 20.0f});
    CNA_STUDIO_EXPECT(stage.listener.heard.empty() && stage.world.ui().hasPointer());
    stage.click({150.0f, 20.0f});
    CNA_STUDIO_EXPECT_EQ(stage.listener.heard.size(), std::size_t{1});
    cover.setEnabled(false);
    stage.click({50.0f, 20.0f});
    CNA_STUDIO_EXPECT_EQ(stage.listener.heard.size(), std::size_t{2});
}

CNA_STUDIO_TEST(UiIsUsedByKeysAndGamepadOnlyWhenItHasThem)
{
    Stage stage;
    UiLayout& layout = stage.make<UiLayout>("List", stage.menu, {220.0f, 400.0f});
    std::vector<Entity*> rows;
    for (const char* name : {"A", "B", "C"}) { rows.push_back(&stage.make<UiButton>(name, layout.entity()).entity()); }
    stage.tap("Space");
    CNA_STUDIO_EXPECT(stage.listener.heard.empty() && stage.listener.jumps == 1);
    rows[0]->get<UiElement>()->focused = true;
    stage.frame();
    CNA_STUDIO_EXPECT_EQ(stage.focused(), std::string{"A"});
    stage.tap("Down");
    CNA_STUDIO_EXPECT_EQ(stage.focused(), std::string{"B"});
    stage.tap("PadDPadDown");
    stage.tap("Down");  // There is none below.
    CNA_STUDIO_EXPECT_EQ(stage.focused(), std::string{"C"});
    stage.tap("Tab");
    CNA_STUDIO_EXPECT_EQ(stage.focused(), std::string{"A"});
    stage.devices.axes["PadLeftY"] = -1.0f;
    for (int i = 0; i < 10; ++i) { stage.frame(); }
    CNA_STUDIO_EXPECT_EQ(stage.focused(), std::string{"B"});
    stage.devices.axes.clear();
    stage.frame();
    stage.tap("PadA");
    stage.tap("Enter");
    CNA_STUDIO_EXPECT((stage.listener.heard == std::vector<std::string>{"B!", "B!"}));
    CNA_STUDIO_EXPECT_EQ(stage.listener.jumps, 1);
    // One that cannot be used is passed over.
    rows[1]->get<UiButton>()->interactable = false;
    rows[0]->get<UiElement>()->focused = false;
    stage.world.ui().focus(rows[0]);
    stage.tap("Down");
    CNA_STUDIO_EXPECT_EQ(stage.focused(), std::string{"C"});
}

CNA_STUDIO_TEST(UiAMenuThatClosesItselfDoesNotLeaveItsKeyToTheGame)
{
    Stage stage;
    UiButton& go = stage.make<UiButton>("Go", stage.menu);
    go.entity().get<UiElement>()->focused = true;
    stage.listener.does = [&](const UiEvent& event) { event.element.setEnabled(false); };
    stage.devices.down.insert("Space");
    for (int i = 0; i < 5; ++i) { stage.frame(); }
    CNA_STUDIO_EXPECT(stage.listener.heard.size() == 1 && stage.listener.jumps == 0);
    stage.devices.down.clear();
    stage.frame();
    stage.tap("Space");
    CNA_STUDIO_EXPECT_EQ(stage.listener.jumps, 1);
    // Destroying it in its own event is as good; and shown again, a menu has its keys again.
    go.entity().setEnabled(true);
    stage.listener.does = [&](const UiEvent& event) { stage.world.destroy(event.element); };
    stage.frame();
    CNA_STUDIO_EXPECT_EQ(stage.focused(), std::string{"Go"});
    stage.tap("Enter");
    CNA_STUDIO_EXPECT(stage.world.find("Go") == nullptr && stage.listener.heard.size() == 2);
    stage.click({50.0f, 20.0f});
}

CNA_STUDIO_TEST(UiSlidersAndTogglesTellWhenTheyChange)
{
    Stage stage;
    UiSlider& volume = stage.make<UiSlider>("Volume", stage.menu, {220.0f, 40.0f});
    volume.maximum = 10.0f;
    volume.value = 5.0f;
    volume.step = 1.0f;
    UiToggle& full = stage.make<UiToggle>("Full", stage.menu);
    full.entity().transform().position = {0.0f, -100.0f, 0.0f};
    stage.devices.pointer = {110.0f, 20.0f};
    stage.frame();
    stage.devices.down.insert("MouseLeft");
    stage.frame();
    CNA_STUDIO_EXPECT(volume.value == 5.0f && stage.listener.heard.empty());
    stage.devices.pointer = {5000.0f, 300.0f};  // Held, it follows from outside too.
    stage.frame();
    CNA_STUDIO_EXPECT_EQ(volume.value, 10.0f);
    stage.devices.pointer = {-20.0f, 300.0f};
    stage.frame();
    CNA_STUDIO_EXPECT_EQ(volume.value, 0.0f);
    stage.devices.down.clear();
    stage.frame();
    CNA_STUDIO_EXPECT_EQ(stage.listener.heard.size(), std::size_t{2});
    stage.tap("Right");
    stage.tap("Right");
    stage.tap("Left");
    CNA_STUDIO_EXPECT(volume.value == 1.0f && stage.focused() == "Volume");
    // A key that is held goes on after a while.
    stage.devices.down.insert("Right");
    for (int i = 0; i < 40; ++i) { stage.frame(); }
    CNA_STUDIO_EXPECT(volume.value > 3.0f && volume.value < 8.0f);
    stage.devices.down.clear();
    stage.frame();
    stage.tap("Down");
    stage.listener.heard.clear();
    stage.tap("Space");
    stage.click({20.0f, 120.0f});
    stage.click({20.0f, 120.0f});
    CNA_STUDIO_EXPECT(full.on && stage.listener.heard == (std::vector<std::string>{"Full~", "Full~", "Full~"}));
}

CNA_STUDIO_TEST(UiTextIsWrittenInCharactersAndTheGameDoesNotSeeTheKeys)
{
    Stage stage;
    UiTextInput& name = stage.make<UiTextInput>("Name", stage.menu);
    name.maximumLength = 5;
    stage.world.ui().focus(&name.entity());
    CNA_STUDIO_EXPECT(stage.world.ui().isTyping());
    stage.devices.typed = "\u017dlu\u0165\n\x7f";
    stage.frame();
    CNA_STUDIO_EXPECT_EQ(name.value, std::string{"\u017dlu\u0165"});
    stage.tap("Left");
    stage.tap("Back");
    CNA_STUDIO_EXPECT_EQ(name.value, std::string{"\u017dl\u0165"});
    stage.devices.typed = "abc";
    stage.frame();
    CNA_STUDIO_EXPECT_EQ(name.value, std::string{"\u017dlab\u0165"});  // Five, and no more.
    stage.tap("Home");
    stage.tap("Delete");
    stage.tap("End");
    stage.tap("Space");
    CNA_STUDIO_EXPECT(name.value == "lab\u0165" && stage.listener.jumps == 0);
    stage.devices.down.insert("Back");
    for (int i = 0; i < 90; ++i) { stage.frame(); }
    stage.devices.down.clear();
    CNA_STUDIO_EXPECT(name.value.empty());
    stage.listener.heard.clear();
    stage.tap("Enter");
    CNA_STUDIO_EXPECT((stage.listener.heard == std::vector<std::string>{"Name."}));
    // A click into nothing gives the keys back.
    stage.click({600.0f, 600.0f});
    stage.tap("Space");
    CNA_STUDIO_EXPECT(!stage.world.ui().isTyping() && stage.listener.jumps == 1);
}

CNA_STUDIO_TEST(UiListsScrollByTheWheelAndFollowTheFocus)
{
    Stage stage;
    UiLayout& list = stage.make<UiLayout>("List", stage.menu, {220.0f, 160.0f});
    list.scrolls = true;
    std::vector<Entity*> rows;
    for (int i = 0; i < 10; ++i)
    {
        rows.push_back(&stage.make<UiButton>(("Row" + std::to_string(i)).c_str(), list.entity()).entity());
        rows.back()->add<UiImage>();
    }
    const auto seen = [&](const Entity& entity) { for (const UiPlace& place : placeUi(stage.world, kAspect)) { if (place.entity == &entity) { return !place.box.common(place.seen).isEmpty(); } } return false; };
    CNA_STUDIO_EXPECT(seen(*rows[0]) && !seen(*rows[9]));
    // What is not seen cannot be clicked, wherever its box is.
    stage.click({50.0f, 330.0f});
    CNA_STUDIO_EXPECT(stage.listener.heard.empty());
    stage.devices.pointer = {50.0f, 50.0f};
    stage.devices.wheel = -100.0f;
    stage.frame();
    stage.frame();
    CNA_STUDIO_EXPECT(!seen(*rows[0]) && seen(*rows[9]) && list.offset == 490.0f - 140.0f);
    stage.world.ui().focus(rows[9]);
    for (int i = 0; i < 9; ++i) { stage.tap("Up"); }
    CNA_STUDIO_EXPECT(stage.focused() == "Row0" && seen(*rows[0]) && list.offset < 1.0f);
}

CNA_STUDIO_TEST(UiWorksWhileTheGameStandsStill)
{
    Stage stage;
    stage.make<UiButton>("Resume", stage.menu);
    stage.world.setTimeScale(0.0f);
    const double before = stage.world.time();
    stage.listener.does = [&](const UiEvent&) { stage.world.setTimeScale(1.0f); };
    for (int i = 0; i < 5; ++i) { stage.frame(); }
    CNA_STUDIO_EXPECT(stage.world.time() == before && stage.world.fixedStepCount() == 0 && stage.world.realElapsed() > 0.0f);
    stage.click({50.0f, 20.0f});
    stage.frame();
    CNA_STUDIO_EXPECT(stage.world.time() > before);
}

CNA_STUDIO_TEST(UiIsDrawnInItsBoxesAndCutWhereItScrolls)
{
    const fs::path root = fs::temp_directory_path() / "cna-gameplay-ui";
    fs::remove_all(root);
    fs::create_directories(root / "Assets");
    fs::copy_file(fs::path{CNA_STUDIO_SOURCE_ROOT} / "third_party/fonts/IBMPlexSans-Regular.ttf", root / "Assets/Plex.ttf");
    CNA::Studio::AssetDatabase assets;
    assets.setProjectRoot(root.string());
    (void)assets.scan();
    Fonts fonts{assets};
    const TextLayoutProvider texts = [&](const Text& text) { return fonts.layout(text); };
    const TextureSizeProvider sizes = [](const Uuid&) { return Vector2{30.0f, 30.0f}; };

    Stage stage;
    UiImage& panel = stage.make<UiImage>("Panel", stage.menu, {300.0f, 100.0f});
    CNA_STUDIO_EXPECT(uiQuads(stage.world, kAspect, sizes, texts).size() == 1 && uiQuads(stage.world, kAspect, sizes, texts)[0].plain);
    panel.texture.id = Uuid::generate();
    panel.border = 10;
    const auto nine = uiQuads(stage.world, kAspect, sizes, texts);
    CNA_STUDIO_EXPECT_EQ(nine.size(), std::size_t{9});
    CNA_STUDIO_EXPECT(std::fabs(nine[0].corners[1].x - nine[0].corners[0].x - 10.0f) < 0.01f && std::fabs(nine[4].corners[1].x - nine[4].corners[0].x - 280.0f) < 0.01f);
    CNA_STUDIO_EXPECT(std::fabs(nine[4].uv[0].x - 1.0f / 3.0f) < 0.01f && std::fabs(nine[4].uv[2].x - 2.0f / 3.0f) < 0.01f);

    // A picture turns with its entity about its middle, anticlockwise: a needle that lay to the right stands up.
    {
        Stage dial;
        UiImage& needle = dial.make<UiImage>("Needle", dial.menu, {100.0f, 20.0f});
        const auto lying = uiQuads(dial.world, kAspect, sizes, texts);
        needle.entity().transform().rotation = CNA::Studio::quaternionFromZRotation(1.5707963f);
        const auto standing = uiQuads(dial.world, kAspect, sizes, texts);
        CNA_STUDIO_EXPECT(lying.size() == 1 && standing.size() == 1);
        const Vector3 along = lying[0].corners[1] - lying[0].corners[0], up = standing[0].corners[1] - standing[0].corners[0];
        CNA_STUDIO_EXPECT(std::fabs(along.x - 100.0f) < 0.01f && std::fabs(along.y) < 0.01f && std::fabs(up.x) < 0.01f && std::fabs(up.y - 100.0f) < 0.01f);
        const Vector3 was = (lying[0].corners[0] + lying[0].corners[2]) * 0.5f, is = (standing[0].corners[0] + standing[0].corners[2]) * 0.5f;
        CNA_STUDIO_EXPECT(std::fabs(was.x - is.x) < 0.01f && std::fabs(was.y - is.y) < 0.01f);
    }

    // Words keep to the width of the box, in the middle of it, and are not drawn a second time as a text of the scene.
    Text& words = panel.entity().add<Text>();
    words.font.id = assets.findByPath("Assets/Plex.ttf")->id;
    words.size = 20.0f;
    words.text = "A sentence that is a good deal longer than the box it has to be in";
    words.alignment = TextAlignment::Center;
    words.origin = TextOrigin::Middle;
    const auto lettered = screenQuads(stage.world, kAspect, sizes, texts);
    CNA_STUDIO_EXPECT(lettered.size() == 10 && lettered.back().text == &words && spriteQuads(stage.world, sizes, texts).empty());
    const TextLayout& layout = lettered.back().layout;
    CNA_STUDIO_EXPECT(layout.size.x <= 300.0f && layout.size.x > 200.0f && layout.size.y > 45.0f);
    const float middle = (lettered.back().corners[0].y + lettered.back().corners[2].y) * 0.5f;
    CNA_STUDIO_EXPECT(std::fabs(middle - (360.0f - 50.0f)) < 0.1f);

    UiLayout& list = stage.make<UiLayout>("List", stage.menu, {100.0f, 60.0f});
    panel.entity().setEnabled(false);
    list.scrolls = true;
    list.padding = {0.0f, 0.0f};
    for (int i = 0; i < 3; ++i) { stage.make<UiImage>("Row", list.entity(), {200.0f, 40.0f}); }
    const auto rows = uiQuads(stage.world, kAspect, sizes, texts);
    CNA_STUDIO_EXPECT(rows.size() == 2);
    CNA_STUDIO_EXPECT(std::fabs(rows[0].corners[1].x - rows[0].corners[0].x - 100.0f) < 0.01f && std::fabs(rows[1].corners[0].y - rows[1].corners[3].y - 10.0f) < 0.01f);
    fs::remove_all(root);
}

CNA_STUDIO_TEST(WhatIsOverTheCurtainIsDrawnAfterIt)
{
    // The curtain is the dark a picture fades to. An element that is to be read while it is dark, and what is in such
    // an element, comes after it; everything else before it.
    const TextLayoutProvider texts = [](const Text&) { return TextLayout{}; };
    const TextureSizeProvider sizes = [](const Uuid&) { return Vector2{30.0f, 30.0f}; };
    Stage stage;
    UiImage& under = stage.make<UiImage>("Under", stage.menu, {300.0f, 100.0f});
    UiImage& word = stage.make<UiImage>("Word", stage.menu, {100.0f, 40.0f});
    word.entity().get<UiElement>()->overCurtain = true;
    UiImage& inside = stage.make<UiImage>("Inside", word.entity(), {20.0f, 20.0f});
    CNA_STUDIO_EXPECT_EQ(uiQuads(stage.world, kAspect, sizes, texts).size(), std::size_t{3});
    stage.world.setCurtain(1.0f);
    const auto quads = uiQuads(stage.world, kAspect, sizes, texts);
    CNA_STUDIO_EXPECT_EQ(quads.size(), std::size_t{4});
    CNA_STUDIO_EXPECT(quads[0].entity == &under.entity() && quads[1].entity == nullptr && quads[2].entity == &word.entity() && quads[3].entity == &inside.entity());
}
