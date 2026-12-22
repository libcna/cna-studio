// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/SceneInstance.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"

using namespace CNA::Gameplay;
using namespace CNA::Studio;
using Entity = CNA::Gameplay::Entity;

namespace
{
    class Follower final : public Behaviour
    {
    public:
        static void describe(ComponentType<Follower>& type)
        {
            type.field("target", &Follower::target);
            type.field("gap", &Follower::gap);
        }
        EntityRef target;
        float gap = 2.0f;
        bool found = false;
    protected:
        void onInitialize() override { found = target.get() != nullptr; }
    };
    std::shared_ptr<ComponentTypes> gameTypes()
    {
        auto types = std::make_shared<ComponentTypes>();
        types->add<Follower>("Test.Follower");
        return types;
    }
    SceneDocument parse(const std::string& text, bool knowsGame = true)
    {
        ComponentRegistry registry;
        registerBuiltinComponents(registry);
        if (knowsGame) { registry.registerComponent(gameTypes()->find("Test.Follower")->descriptor); }
        SceneDocument scene;
        const SceneLoadResult loaded = scene.loadFromJson(Json::parse(text).value, registry);
        CNA_STUDIO_EXPECT_EQ(loaded.errorMessage, std::string{});
        return scene;
    }
    const char* const kScene = R"({
      "formatVersion": 2, "coordinates": "yUp", "name": "S",
      "sceneId": "1f6a2c40-3b7d-4e19-9c82-5a0d4e7f1b30",
      "madeBy": {"tool": "future", "build": 12345678901},
      "entities": [
        {"id": "00000000-0000-4000-8000-000000000001", "name": "Child", "parent": "00000000-0000-4000-8000-000000000002",
         "badge": [1, "two"],
         "components": {"CNA.Transform": {"position": [1, 0, 0]},
                        "Test.Follower": {"target": "00000000-0000-4000-8000-000000000002", "gap": 3, "$refs": {"target": "entity"}},
                        "Plugin.Thing": {"seed": 123456789, "nested": {"deep": [1, 2.5], "none": null}}}},
        {"id": "00000000-0000-4000-8000-000000000002", "name": "Parent",
         "components": {"CNA.Transform": {"position": [10, 0, 0], "scale": [2, 2, 2]}, "CNA.MeshRenderer": {"shape": "Sphere"}}}
      ]})";
}

CNA_STUDIO_TEST(ASceneBecomesLiveEntitiesWithTheirIdentityAndReferences)
{
    World world{gameTypes()};
    const SceneInstance made = instantiateScene(world, parse(kScene));
    world.start();
    CNA_STUDIO_EXPECT_EQ(made.roots.size(), std::size_t{1});
    Entity* child = world.find(Uuid::parse("00000000-0000-4000-8000-000000000001"));
    CNA_STUDIO_EXPECT(child != nullptr && child->parent() != nullptr && child->parent()->name() == "Parent");
    if (child == nullptr) { return; }
    CNA_STUDIO_EXPECT_EQ(child->transform().worldPosition().x, 12.0f);
    // The entity it names comes later in the file.
    CNA_STUDIO_EXPECT(child->get<Follower>()->found && child->get<Follower>()->gap == 3.0f);
    CNA_STUDIO_EXPECT(child->parent()->get<MeshRenderer>()->shape == PrimitiveShape::Sphere);
    CNA_STUDIO_EXPECT_EQ(made.problems.size(), std::size_t{1});
    CNA_STUDIO_EXPECT(made.problems.front().kind == SceneProblem::Kind::MissingType
                      && made.problems.front().message.find("Plugin.Thing") != std::string::npos);
}

CNA_STUDIO_TEST(AMissingReferenceAndAWrongValueAreReported)
{
    World world{gameTypes()};
    const SceneInstance made = instantiateScene(world, parse(R"({"formatVersion": 2, "coordinates": "yUp", "entities": [
        {"id": "00000000-0000-4000-8000-000000000001", "name": "A", "components": {
            "Test.Follower": {"target": "00000000-0000-4000-8000-0000000000ff", "speed": 1}}}]})"));
    CNA_STUDIO_EXPECT_EQ(made.problems.size(), std::size_t{2});
    CNA_STUDIO_EXPECT(made.problems[0].kind == SceneProblem::Kind::UnknownField);
    CNA_STUDIO_EXPECT(made.problems[1].kind == SceneProblem::Kind::MissingEntity);
}

CNA_STUDIO_TEST(ASceneKeepsWhatThisBuildDoesNotUnderstand)
{
    for (const bool knowsGame : {true, false})
    {
        const JsonValue before = Json::parse(kScene).value;
        const JsonValue after = Json::parse(Json::write(parse(kScene, knowsGame).toJson())).value;
        CNA_STUDIO_EXPECT_EQ(Json::write(after["madeBy"]), Json::write(before["madeBy"]));
        const JsonValue& old = before["entities"].getElements()[0];
        const JsonValue& now = after["entities"].getElements()[0];
        CNA_STUDIO_EXPECT_EQ(Json::write(now["badge"]), Json::write(old["badge"]));
        const JsonValue& plugin = now["components"]["Plugin.Thing"];
        CNA_STUDIO_EXPECT_EQ(plugin["seed"].asNumber(), 123456789.0);
        CNA_STUDIO_EXPECT_EQ(Json::write(plugin["nested"]), Json::write(old["components"]["Plugin.Thing"]["nested"]));
        CNA_STUDIO_EXPECT_EQ(now["components"]["Test.Follower"]["target"].asString(), old["components"]["Test.Follower"]["target"].asString());
    }
}

CNA_STUDIO_TEST(OnlyAYUpSceneIsWrittenInTheNewVersion)
{
    SceneDocument scene;
    CNA_STUDIO_EXPECT_EQ(scene.toJson()["formatVersion"].asInt(), 1);
    CNA_STUDIO_EXPECT(!scene.toJson().contains("coordinates"));
    scene.setCoordinates(SceneCoordinates::YUp);
    CNA_STUDIO_EXPECT_EQ(scene.toJson()["formatVersion"].asInt(), 2);
    ComponentRegistry registry;
    SceneDocument read;
    CNA_STUDIO_EXPECT(read.loadFromJson(scene.toJson(), registry).succeeded);
    CNA_STUDIO_EXPECT(read.getCoordinates() == SceneCoordinates::YUp);
    JsonValue odd = scene.toJson();
    odd.set("coordinates", JsonValue{"zUp"});
    CNA_STUDIO_EXPECT(!read.loadFromJson(odd, registry).succeeded);
}

CNA_STUDIO_TEST(ACopyOfAPrefabRefersToItself)
{
    World world{gameTypes()};
    const SceneDocument scene = parse(kScene);
    const SceneInstance first = instantiateEntities(world, scene.getEntities(), nullptr);
    const SceneInstance second = instantiateEntities(world, scene.getEntities(), first.roots.front());
    world.start();
    CNA_STUDIO_EXPECT_EQ(world.entityCount(), std::size_t{4});
    Entity* parent = second.roots.front();
    CNA_STUDIO_EXPECT(parent->parent() == first.roots.front());
    CNA_STUDIO_EXPECT(parent->children().front()->get<Follower>()->target.get() == parent);
}

CNA_STUDIO_TEST(ALivePropertyCanBeChangedByItsStoredName)
{
    World world{gameTypes()};
    instantiateScene(world, parse(kScene));
    world.start();
    const Uuid id = Uuid::parse("00000000-0000-4000-8000-000000000001");
    CNA_STUDIO_EXPECT_EQ(setLiveProperty(world, id, "Test.Follower", "gap", PropertyValue{8.0f}), std::string{});
    CNA_STUDIO_EXPECT_EQ(world.find(id)->get<Follower>()->gap, 8.0f);
    CNA_STUDIO_EXPECT_EQ(setLiveProperty(world, id, "CNA.Transform", "position", PropertyValue{StudioVector3{4, 5, 6}}), std::string{});
    CNA_STUDIO_EXPECT_EQ(world.find(id)->transform().position.y, 5.0f);
    CNA_STUDIO_EXPECT(!setLiveProperty(world, id, "CNA.Camera", "x", PropertyValue{1}).empty());
}
