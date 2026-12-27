// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/World.hpp"

#include <stdexcept>

using namespace CNA::Gameplay;

namespace
{
    std::vector<std::string> journal;
    std::string entries()
    {
        std::string text;
        for (const std::string& entry : journal) { text += (text.empty() ? "" : " ") + entry; }
        journal.clear();
        return text;
    }

    class Recorder : public Behaviour
    {
    public:
        std::string name = "a";
        std::function<void(Recorder&)> inUpdate;
        std::function<void(Recorder&)> inFixed;
        void note(const std::string& what) { journal.push_back(name + "." + what); }

    protected:
        // The callbacks below run a copy: some of them replace themselves.
        void onInitialize() override { note("init"); }
        void onEnable() override { note("enable"); }
        void onStart() override { note("start"); }
        void onFixedUpdate(float) override { note("fixed"); if (const auto call = inFixed) { call(*this); } }
        void onUpdate(float) override { note("update"); if (const auto call = inUpdate) { call(*this); } }
        void onLateUpdate(float) override { note("late"); }
        void onCollisionEnter(const Collision& c) override { note("enter:" + c.other.name()); }
        void onCollisionExit(const Collision& c) override { note("exit:" + c.other.name()); }
        void onDisable() override { note("disable"); }
        void onDestroy() override { note("destroy"); }
    };
    class Early final : public Recorder
    {
    public:
        static void describe(ComponentType<Early>& type) { type.executionOrder(-10); }
    };

    std::shared_ptr<ComponentTypes> testTypes()
    {
        auto types = std::make_shared<ComponentTypes>();
        types->add<Recorder>("Test.Recorder");
        types->add<Early>("Test.Early");
        return types;
    }
    Recorder& record(Entity& entity, std::string name)
    {
        Recorder& recorder = entity.add<Recorder>();
        recorder.name = std::move(name);
        return recorder;
    }
    constexpr float kStep = World::kDefaultFixedStep;
}

CNA_STUDIO_TEST(CallbacksRunInTheDocumentedOrder)
{
    journal.clear();
    {
        World world{testTypes()};
        record(world.createEntity("A"), "a");
        record(world.createEntity("B"), "b");
        CNA_STUDIO_EXPECT_EQ(entries(), std::string{});
        world.start();
        CNA_STUDIO_EXPECT_EQ(entries(), std::string{"a.init b.init a.enable b.enable"});
        world.advance(kStep);
        CNA_STUDIO_EXPECT_EQ(entries(), std::string{"a.start b.start a.fixed b.fixed a.update b.update a.late b.late"});
        world.advance(kStep * 0.5f);
        CNA_STUDIO_EXPECT_EQ(entries(), std::string{"a.update b.update a.late b.late"});
    }
    CNA_STUDIO_EXPECT_EQ(entries(), std::string{"b.disable b.destroy a.disable a.destroy"});
}

namespace
{
    /** @brief Something a component can be besides: what is asked for need not be where the component begins. */
    struct Named { virtual ~Named() = default; int number = 7; };
    class Both : public Behaviour, public Named {};
}

CNA_STUDIO_TEST(AnEntityFindsItsComponentsByWhateverTheyAre)
{
    World world{testTypes()};
    Entity& plain = world.createEntity("A");
    Entity& both = world.createEntity("B");
    record(plain, "a");
    both.add<Both>().number = 9;
    // Twice, as the second answer is a remembered one.
    for (int i = 0; i < 2; ++i)
    {
        CNA_STUDIO_EXPECT(plain.get<Recorder>() != nullptr && plain.get<Behaviour>() == plain.get<Recorder>());
        CNA_STUDIO_EXPECT(plain.get<Named>() == nullptr && plain.get<Both>() == nullptr);
        CNA_STUDIO_EXPECT(both.get<Recorder>() == nullptr && both.get<Both>() != nullptr);
        CNA_STUDIO_EXPECT(both.get<Named>() != nullptr && both.get<Named>()->number == 9 && both.get<Named>() == static_cast<Named*>(both.get<Both>()));
        int found = 0;
        world.each<Behaviour>([&](Behaviour&) { ++found; });
        CNA_STUDIO_EXPECT_EQ(found, 2);
    }
}

CNA_STUDIO_TEST(ExecutionOrderComesBeforeCreationOrder)
{
    World world{testTypes()};
    record(world.createEntity("A"), "a");
    world.createEntity("B").add<Early>().name = "early";
    world.start();
    entries();
    world.advance(0.0f);
    CNA_STUDIO_EXPECT_EQ(entries(), std::string{"early.start a.start early.update a.update early.late a.late"});
}

CNA_STUDIO_TEST(WhatIsCreatedInAnUpdateStartsInTheNextPhase)
{
    World world{testTypes()};
    record(world.createEntity("A"), "a").inUpdate = [&](Recorder& self) {
        self.inUpdate = nullptr;
        record(world.createEntity("B"), "b");
    };
    world.start();
    entries();
    world.advance(0.0f);
    // It is initialised while still called "a": the name is given after add() returned.
    CNA_STUDIO_EXPECT_EQ(entries(), std::string{"a.start a.update a.init a.enable b.start a.late b.late"});
}

CNA_STUDIO_TEST(WhatIsDestroyedInAnUpdateIsGoneForOthersAndFreedAfterThePhase)
{
    World world{testTypes()};
    Entity& victim = world.createEntity("Victim");
    const EntityHandle handle = victim.handle();
    record(victim, "v");
    record(world.createEntity("Child", &victim), "c");
    Entity& killer = world.createEntity("Killer");
    // Later in creation order than its victim, so the victim has already had this update.
    record(killer, "k").inUpdate = [&](Recorder& self) {
        self.inUpdate = nullptr;
        world.destroy(victim);
        CNA_STUDIO_EXPECT(victim.isDestroyed() && !victim.isActive());
        CNA_STUDIO_EXPECT(world.find(handle) == nullptr);
        self.note("after");
    };
    world.start();
    entries();
    world.advance(0.0f);
    CNA_STUDIO_EXPECT_EQ(entries(), std::string{"v.start c.start k.start v.update c.update k.update k.after "
                                                "c.disable c.destroy v.disable v.destroy k.late"});
    CNA_STUDIO_EXPECT_EQ(world.entityCount(), std::size_t{1});

    Entity& reused = world.createEntity("Reused");
    CNA_STUDIO_EXPECT(!(reused.handle() == handle));
    CNA_STUDIO_EXPECT(world.find(handle) == nullptr);
}

CNA_STUDIO_TEST(ABehaviourMayDestroyItself)
{
    World world{testTypes()};
    Entity& entity = world.createEntity("A");
    record(entity, "a").inUpdate = [&](Recorder& self) { world.destroy(self.entity()); self.note("alive"); };
    world.advance(0.0f);
    CNA_STUDIO_EXPECT(entries().ends_with("a.update a.alive a.disable a.destroy"));
    Entity& other = world.createEntity("B");
    record(other, "b").inUpdate = [](Recorder& self) { self.entity().remove(self); };
    world.advance(0.0f);
    CNA_STUDIO_EXPECT(other.components().empty());
    entries();
}

CNA_STUDIO_TEST(DisablingAParentDisablesItsChildren)
{
    World world{testTypes()};
    Entity& parent = world.createEntity("P");
    record(world.createEntity("C", &parent), "c");
    world.advance(0.0f);
    entries();
    parent.setEnabled(false);
    CNA_STUDIO_EXPECT_EQ(entries(), std::string{"c.disable"});
    world.advance(kStep);
    CNA_STUDIO_EXPECT_EQ(entries(), std::string{});
    parent.setEnabled(true);
    world.advance(0.0f);
    CNA_STUDIO_EXPECT_EQ(entries(), std::string{"c.enable c.update c.late"});
}

CNA_STUDIO_TEST(AThrowingBehaviourIsReportedAndSwitchedOffAloneByItself)
{
    World world{testTypes()};
    std::string message;
    world.setLogSink([&](LogLevel level, const std::string& text) { if (level == LogLevel::Error) { message = text; } });
    record(world.createEntity("Bad"), "a").inUpdate = [](Recorder&) { throw std::runtime_error{"no fuel"}; };
    record(world.createEntity("Good"), "b");
    world.advance(0.0f);
    CNA_STUDIO_EXPECT(message.find("'Bad'") != std::string::npos && message.find("no fuel") != std::string::npos
                      && message.find("onUpdate") != std::string::npos);
    entries();
    world.advance(0.0f);
    CNA_STUDIO_EXPECT_EQ(entries(), std::string{"b.update b.late"});
}

CNA_STUDIO_TEST(FixedStepsDependOnTimeAndNotOnFrames)
{
    const auto run = [](const std::vector<float>& frames) {
        World world{testTypes()};
        Entity& entity = world.createEntity("A");
        record(entity, "a").inFixed = [](Recorder& self) { self.transform().position.x += 0.1f; };
        for (const float frame : frames) { world.advance(frame); }
        return std::pair{world.fixedStepCount(), entity.transform().position.x};
    };
    const auto even = run(std::vector<float>(60, 1.0f / 60.0f));
    const auto coarse = run(std::vector<float>(30, 1.0f / 30.0f));
    const auto fine = run(std::vector<float>(144, 1.0f / 144.0f));
    journal.clear();
    CNA_STUDIO_EXPECT_EQ(even.first, std::uint64_t{60});
    CNA_STUDIO_EXPECT(even == coarse && even == fine);
}

CNA_STUDIO_TEST(ALongFrameDoesNotOweItsStepsForever)
{
    World world{testTypes()};
    world.advance(10.0f);
    CNA_STUDIO_EXPECT_EQ(world.fixedStepCount(), std::uint64_t{World::kMaximumStepsPerFrame});
    world.advance(kStep);
    CNA_STUDIO_EXPECT_EQ(world.fixedStepCount(), std::uint64_t{World::kMaximumStepsPerFrame + 1});
}

CNA_STUDIO_TEST(CollisionsAreReportedOnceWhenTheyBeginAndEnd)
{
    World world{testTypes()};
    Entity& a = world.createEntity("A");
    Entity& b = world.createEntity("B");
    a.add<BoxCollider>();
    b.add<BoxCollider>().size = {2, 2, 2};
    record(a, "a");
    b.transform().position = {5, 0, 0};
    world.advance(kStep);
    entries();
    b.transform().position = {1.4f, 0, 0};
    world.advance(kStep);
    CNA_STUDIO_EXPECT_EQ(entries(), std::string{"a.fixed a.enter:B a.update a.late"});
    world.advance(kStep);
    CNA_STUDIO_EXPECT_EQ(entries(), std::string{"a.fixed a.update a.late"});
    b.transform().position = {1.6f, 0, 0};
    world.advance(kStep);
    CNA_STUDIO_EXPECT_EQ(entries(), std::string{"a.fixed a.exit:B a.update a.late"});
    a.transform().rotate({0, 0, 1}, degreesToRadians(45));  // Now its corner reaches 0.707.
    world.advance(kStep);
    CNA_STUDIO_EXPECT_EQ(entries(), std::string{"a.fixed a.enter:B a.update a.late"});
}

CNA_STUDIO_TEST(TransformsComposeThroughParents)
{
    World world{testTypes()};
    Entity& parent = world.createEntity("P");
    Entity& child = world.createEntity("C", &parent);
    parent.transform().position = {10, 0, 0};
    parent.transform().rotate({0, 1, 0}, degreesToRadians(90));
    parent.transform().scale = {2, 2, 2};
    child.transform().position = {0, 0, -1};
    const auto near = [](Vector3 a, Vector3 b) { return length(a - b) < 1e-4f; };
    // A quarter turn about +Y takes -Z to -X.
    CNA_STUDIO_EXPECT(near(child.transform().worldPosition(), {8, 0, 0}));
    CNA_STUDIO_EXPECT(near(parent.transform().forward(), {-1, 0, 0}));
    child.transform().setWorldPosition({1, 2, 3});
    CNA_STUDIO_EXPECT(near(child.transform().worldPosition(), {1, 2, 3}));
    CNA_STUDIO_EXPECT(child.setParent(nullptr));
    CNA_STUDIO_EXPECT(near(child.transform().position, {1, 2, 3}));
    CNA_STUDIO_EXPECT(parent.setParent(&child));
    CNA_STUDIO_EXPECT(!child.setParent(&parent));
}

CNA_STUDIO_TEST(APreviewWorldCallsNothing)
{
    journal.clear();
    World world{testTypes(), CNA::Studio::SceneCoordinates::YUp, WorldMode::Preview};
    record(world.createEntity("A"), "a");
    world.start();
    world.advance(1.0f);
    CNA_STUDIO_EXPECT_EQ(entries(), std::string{});
}

CNA_STUDIO_TEST(ActionsAndAxesFollowTheirBindings)
{
    Input input;
    InputSnapshot keys;
    keys.down = {"D", "Space"};
    input.update(keys);
    CNA_STUDIO_EXPECT_EQ(input.axis("MoveX"), 1.0f);
    CNA_STUDIO_EXPECT(input.isDown("Jump") && input.wasPressed("Jump"));
    keys.down = {"D", "Left", "Space"};
    input.update(keys);
    CNA_STUDIO_EXPECT_EQ(input.axis("MoveX"), 0.0f);
    CNA_STUDIO_EXPECT(!input.wasPressed("Jump"));
    keys.down.clear();
    keys.axes["PadLeftX"] = -0.5f;
    input.update(keys);
    CNA_STUDIO_EXPECT_EQ(input.axis("MoveX"), -0.5f);
    CNA_STUDIO_EXPECT(input.wasReleased("Jump"));
    CNA_STUDIO_EXPECT(!input.isBound("Dance"));

    InputMap read;
    CNA_STUDIO_EXPECT_EQ(read.loadFromJson(InputMap::defaults().toJson()), std::string{});
    CNA_STUDIO_EXPECT(read.toJson()["axes"].getElements().size() == InputMap::defaults().axes.size());
    CNA_STUDIO_EXPECT(!read.loadFromJson(CNA::Studio::JsonValue::makeObject()).empty());
}

CNA_STUDIO_TEST(FindingByNameGivesTheFirstOfThatNameWhateverComesAndGoes)
{
    // The world keeps an index of names. It has to say what a walk through all entities said: the first of the name,
    // in the order they were made, and nobody who is gone.
    World world{testTypes()};
    Entity& first = world.createEntity("Lamp");
    Entity& second = world.createEntity("Lamp");
    Entity& door = world.createEntity("Door");
    CNA_STUDIO_EXPECT(world.find("Lamp") == &first && world.find("Door") == &door && world.find("Nobody") == nullptr);
    world.destroy(first);
    CNA_STUDIO_EXPECT(world.find("Lamp") == &second);
    door.setName("Lamp");
    CNA_STUDIO_EXPECT(world.find("Lamp") == &second && world.find("Door") == nullptr);
    second.setName("Gate");
    CNA_STUDIO_EXPECT(world.find("Lamp") == &door && world.find("Gate") == &second);
    Entity& late = world.createEntity("Gate");
    CNA_STUDIO_EXPECT(world.find("Gate") == &second);
    world.destroy(second);
    CNA_STUDIO_EXPECT(world.find("Gate") == &late);
}
