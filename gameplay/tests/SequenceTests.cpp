// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/SceneInstance.hpp"
#include "CNA/Gameplay/Sequence.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"

using namespace CNA::Gameplay;
using namespace CNA::Studio;
using Entity = CNA::Gameplay::Entity;

namespace
{
    std::shared_ptr<ComponentTypes> types() { return std::make_shared<ComponentTypes>(); }
    constexpr float kFrame = 1.0f / 60.0f;
    void run(World& world, float seconds) { for (float t = 0.0f; t < seconds; t += kFrame) { world.advance(kFrame); } }

    std::shared_ptr<SceneDocument> parse(const std::string& text)
    {
        ComponentRegistry registry;
        registerBuiltinComponents(registry);
        auto scene = std::make_shared<SceneDocument>();
        const SceneLoadResult loaded = scene->loadFromJson(Json::parse(text).value, registry);
        CNA_STUDIO_EXPECT_EQ(loaded.errorMessage, std::string{});
        return scene;
    }
}

CNA_STUDIO_TEST(ASequenceDoesItsLinesOneAfterAnother)
{
    World world{types()};
    Entity& gate = world.createEntity("Gate");
    Entity& open = world.createEntity("Gate Open");
    open.transform().position = {0.0f, 4.0f, 0.0f};
    Entity& lamp = world.createEntity("Lamp");
    Entity& teller = world.createEntity("Story");
    Sequence& story = teller.add<Sequence>();
    story.script = "# The gate opens when somebody says so.\n"
                   "disable Lamp\n"
                   "wait for knock\n"
                   "move Gate to \"Gate Open\" in 1\n"
                   "enable Lamp\n"
                   "set opened 2\n"
                   "if opened is 2 goto twice\n"
                   "set wrong true\n"
                   "label twice\n"
                   "count 3\n"
                   "set done true\n";
    int counted = 0;
    Sequence::addCommand(world, "count", [&](Sequence&, const std::vector<std::string>& words, bool first, float) {
        if (first) { counted = 0; }
        return ++counted >= std::stoi(words.at(0));
    });
    world.start();
    run(world, 0.5f);
    CNA_STUDIO_EXPECT(!lamp.isEnabled() && story.isRunning());
    CNA_STUDIO_EXPECT_EQ(gate.transform().position.y, 0.0f);
    Sequence::signal(world, "knock");
    run(world, 0.5f);
    // Half of the way, softly at both ends: half of the height.
    CNA_STUDIO_EXPECT(std::fabs(gate.transform().position.y - 2.0f) < 0.2f && !lamp.isEnabled());
    run(world, 0.7f);
    CNA_STUDIO_EXPECT_EQ(gate.transform().position.y, 4.0f);
    CNA_STUDIO_EXPECT(lamp.isEnabled());
    CNA_STUDIO_EXPECT_EQ(world.progress().number("opened"), 2.0);
    CNA_STUDIO_EXPECT(!world.progress().has("wrong") && world.progress().flag("done") && !story.isRunning());
    // Called until it said so, and no more.
    CNA_STUDIO_EXPECT_EQ(counted, 3);
}

CNA_STUDIO_TEST(ALineThatIsSkippedEndsWhereItWouldHave)
{
    // Whoever presses a key in the first second of a cutscene must not be left behind a curtain half drawn.
    World world{types()};
    Entity& gate = world.createEntity("Gate");
    Entity& open = world.createEntity("Gate Open");
    open.transform().position = {0.0f, 4.0f, 0.0f};
    Sequence& story = world.createEntity("Story").add<Sequence>();
    story.script = "fade out 0\nfade in 2\nmove Gate to \"Gate Open\" in 3\nwait 5\nset done true\n";
    world.start();
    run(world, 0.5f);
    CNA_STUDIO_EXPECT(world.curtain() > 0.5f && world.curtain() < 1.0f);
    story.skip();
    run(world, 0.5f);
    CNA_STUDIO_EXPECT_EQ(world.curtain(), 0.0f);
    CNA_STUDIO_EXPECT(gate.transform().position.y > 0.0f && gate.transform().position.y < 2.0f);
    story.skip();
    run(world, 0.1f);
    CNA_STUDIO_EXPECT_EQ(gate.transform().position.y, 4.0f);
    // A wait that is skipped is simply over.
    story.skip();
    run(world, 0.1f);
    CNA_STUDIO_EXPECT(world.progress().flag("done") && !story.isRunning());
}

CNA_STUDIO_TEST(WhatIsWrongWithASequenceIsSaidBeforeItRuns)
{
    CNA_STUDIO_EXPECT(Sequence::check("wait 2\nwait for it\nmove A to B in 3\nfade out\nsay \"Guard\" \"It is open.\" 2.5\nlabel end\ngoto end\nspawn Man at Door\n").empty());
    const std::vector<std::string> problems = Sequence::check("wait long\ngoto nowhere\nmove A B\nfade away\n");
    CNA_STUDIO_EXPECT_EQ(problems.size(), std::size_t{4});
    CNA_STUDIO_EXPECT(problems[0].starts_with("line 1") && problems[1].find("nowhere") != std::string::npos);
}

CNA_STUDIO_TEST(WhatASequenceWasToldBelongsToItsWorld)
{
    {
        World first{types()};
        Sequence::signal(first, "said");
        CNA_STUDIO_EXPECT(Sequence::isSaid(first, "said"));
        World second{types()};
        CNA_STUDIO_EXPECT(!Sequence::isSaid(second, "said"));
        Sequence::withdraw(first, "said");
        CNA_STUDIO_EXPECT(!Sequence::isSaid(first, "said"));
    }
}

CNA_STUDIO_TEST(ASceneIsPartOfAnother)
{
    const char* const kTown = R"({"formatVersion": 2, "coordinates": "yUp", "name": "Town", "entities": [
        {"id": "00000000-0000-4000-8000-0000000000a1", "name": "House", "components": {"CNA.Transform": {"position": [3, 0, 0]}, "CNA.MeshRenderer": {}}},
        {"id": "00000000-0000-4000-8000-0000000000a2", "name": "Door", "parent": "00000000-0000-4000-8000-0000000000a1", "components": {"CNA.Camera": {}}}]})";
    const char* const kGame = R"({"formatVersion": 2, "coordinates": "yUp", "name": "Game", "entities": [
        {"id": "00000000-0000-4000-8000-0000000000b1", "name": "East", "components": {"CNA.Transform": {"position": [100, 0, 0]}, "CNA.SceneInclude": {"scene": "Scenes/Town.cnascene"}}},
        {"id": "00000000-0000-4000-8000-0000000000b2", "name": "West", "components": {"CNA.SceneInclude": {"scene": "Scenes/Town.cnascene"}}},
        {"id": "00000000-0000-4000-8000-0000000000b3", "name": "Lost", "components": {"CNA.SceneInclude": {"scene": "Scenes/Nowhere.cnascene"}}},
        {"id": "00000000-0000-4000-8000-0000000000b4", "name": "Eye", "components": {"CNA.Camera": {}}}]})";
    const auto town = parse(kTown);
    const auto reader = [&](const std::string& path) -> std::shared_ptr<const SceneDocument> { return path == "Scenes/Town.cnascene" ? town : nullptr; };
    std::vector<Uuid> before;
    for (int round = 0; round < 2; ++round)
    {
        World world{types()};
        world.setSceneReader(reader);
        const SceneInstance made = instantiateScene(world, *parse(kGame));
        world.start();
        // Two towns, each below the one that asked for it, and the one that is not there is said.
        std::vector<Entity*> houses;
        for (Entity* entity : world.entities()) { if (entity->name() == "House") { houses.push_back(entity); } }
        CNA_STUDIO_EXPECT_EQ(houses.size(), std::size_t{2});
        if (houses.size() != 2) { return; }
        CNA_STUDIO_EXPECT(houses[0]->parent() != nullptr && houses[0]->parent()->name() == "East" && houses[1]->parent()->name() == "West");
        CNA_STUDIO_EXPECT_EQ(houses[0]->transform().worldPosition().x, 103.0f);
        CNA_STUDIO_EXPECT(houses[0]->children().size() == 1 && houses[0]->children().front()->name() == "Door");
        CNA_STUDIO_EXPECT(!(houses[0]->id() == houses[1]->id()));
        CNA_STUDIO_EXPECT_EQ(made.problems.size(), std::size_t{1});
        CNA_STUDIO_EXPECT(made.problems.front().kind == SceneProblem::Kind::MissingScene);
        // The picture stays that of the scene itself.
        int primary = 0;
        world.each<Camera>([&](const Camera& camera) { primary += camera.isPrimary ? 1 : 0; });
        CNA_STUDIO_EXPECT_EQ(primary, 1);
        // The same every time: what is saved about them finds them again.
        if (round == 0) { before = {houses[0]->id(), houses[1]->id()}; }
        else { CNA_STUDIO_EXPECT(before[0] == houses[0]->id() && before[1] == houses[1]->id()); }
    }
    // One that includes itself would never end.
    const auto loop = parse(R"({"formatVersion": 2, "coordinates": "yUp", "entities": [
        {"id": "00000000-0000-4000-8000-0000000000c1", "name": "Again", "components": {"CNA.SceneInclude": {"scene": "Scenes/Loop.cnascene"}}}]})");
    World world{types()};
    world.setSceneReader([&](const std::string&) -> std::shared_ptr<const SceneDocument> { return loop; });
    const SceneInstance made = instantiateScene(world, *loop);
    CNA_STUDIO_EXPECT_EQ(world.entityCount(), std::size_t{2});
    CNA_STUDIO_EXPECT(made.problems.size() == 1 && made.problems.front().message.find("includes itself") != std::string::npos);
}

CNA_STUDIO_TEST(EveryComponentOfAKindIsFoundWhateverComesAndGoes)
{
    World world{types()};
    for (int i = 0; i < 5; ++i) { world.createEntity("Lamp " + std::to_string(i)).add<Light>(); }
    world.start();
    int seen = 0;
    world.each<Light>([&](Light&) { ++seen; });
    CNA_STUDIO_EXPECT_EQ(seen, 5);
    // One more, one switched off, one gone: asked again, the answer is another.
    world.createEntity("Late").add<Light>();
    world.find("Lamp 1")->setEnabled(false);
    world.destroy(*world.find("Lamp 2"));
    seen = 0;
    world.each<Light>([&](Light&) { ++seen; });
    CNA_STUDIO_EXPECT_EQ(seen, 4);
    // What a visit destroys is not visited after it.
    std::vector<std::string> visited;
    world.each<Light>([&](Light& light) {
        visited.push_back(light.entity().name());
        if (light.entity().name() == "Lamp 0") { world.destroy(*world.find("Lamp 3")); }
    });
    CNA_STUDIO_EXPECT(std::ranges::find(visited, "Lamp 3") == visited.end() && visited.size() == 3);
}

CNA_STUDIO_TEST(AFigureMovesAsAnotherModelDoes)
{
    // Two figures with joints of the same names, in another order and of another size. Only one of them can wave.
    const auto node = [](const char* name, int parent, StudioVector3 at) { ModelNode made; made.name = name; made.parent = parent; made.translation = at; return made; };
    MeshData teacher, pupil;
    teacher.nodes = {node("Hips", -1, {0.0f, 1.0f, 0.0f}), node("Arm", 0, {0.5f, 0.0f, 0.0f}), node("Tail", 0, {0.0f, -0.5f, 0.0f})};
    pupil.nodes = {node("Rig", -1, {}), node("Hips", 0, {0.0f, 2.0f, 0.0f}), node("Arm", 1, {1.0f, 0.0f, 0.0f})};
    ModelClip wave;
    wave.name = "Wave";
    wave.duration = 1.0f;
    ModelTrack turn;
    turn.node = 1;
    turn.path = ModelTrack::Path::Rotation;
    turn.times = {0.0f, 1.0f};
    turn.values = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.70710678f, 0.70710678f};
    ModelTrack rise = turn;
    rise.node = 0;
    rise.path = ModelTrack::Path::Translation;
    rise.values = {0.0f, 1.0f, 0.0f, 0.0f, 1.5f, 0.0f};
    ModelTrack reach = rise;  // Of a joint that is not the topmost: its place stays the pupil's own.
    reach.node = 1;
    reach.values = {0.5f, 0.0f, 0.0f, 9.0f, 0.0f, 0.0f};
    ModelTrack wag = turn;    // Of a joint the pupil does not have.
    wag.node = 2;
    wave.tracks = {turn, rise, reach, wag};
    teacher.clips = {wave};

    World world{types()};
    const Uuid teacherId = Uuid::generate(), pupilId = Uuid::generate();
    world.setModelProvider([&](const Uuid& id) -> const MeshData* { return id == teacherId ? &teacher : id == pupilId ? &pupil : nullptr; });
    Entity& entity = world.createEntity("Pupil");
    entity.add<ModelRenderer>().model = AssetRef{pupilId};
    ModelAnimation& animation = entity.add<ModelAnimation>();
    animation.movesFrom = AssetRef{teacherId};
    animation.clip = "Wave";
    animation.loop = false;
    world.start();
    CNA_STUDIO_EXPECT_EQ(animation.clips().size(), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(animation.duration(), 1.0f);
    animation.advance(1.0f);
    const std::vector<Matrix>& places = animation.places();
    CNA_STUDIO_EXPECT_EQ(places.size(), std::size_t{3});
    if (places.size() != 3) { return; }
    // The hips rise twice as far as the teacher's, for they are twice as high; the arm keeps its own length and turns.
    CNA_STUDIO_EXPECT(std::fabs(places[1].m42 - 3.0f) < 1e-4f);
    CNA_STUDIO_EXPECT(std::fabs(places[2].m41 - 1.0f) < 1e-4f && std::fabs(places[2].m42 - 3.0f) < 1e-4f);
    CNA_STUDIO_EXPECT(std::fabs(places[2].m11) < 1e-4f && std::fabs(std::fabs(places[2].m12) - 1.0f) < 1e-4f);
}
