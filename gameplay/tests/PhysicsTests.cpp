// SPDX-License-Identifier: MS-PL
// Bodies, walls, triggers and rays, without a graphics device.
#include "CNA/Gameplay/Collision.hpp"
#include "CNA/Gameplay/Components.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <chrono>
#include <functional>

using namespace CNA::Gameplay;

namespace
{
    std::vector<std::string> told;
    Vector3 lastNormal;

    class Listener final : public Behaviour
    {
    public:
        static void describe(ComponentType<Listener>&) {}
        std::function<void(Listener&)> each;
        using Component::transform;

    protected:
        void onFixedUpdate(float) override { if (each) { each(*this); } }
        void onCollisionEnter(const Collision& c) override
        {
            told.push_back(entity().name() + "+" + c.other.name() + (c.trigger ? "?" : ""));
            lastNormal = c.normal;
        }
        void onCollisionExit(const Collision& c) override { told.push_back(entity().name() + "-" + c.other.name()); }
    };

    std::string news()
    {
        std::string all;
        for (const std::string& one : std::exchange(told, {})) { all += (all.empty() ? "" : " ") + one; }
        return all;
    }
    std::shared_ptr<ComponentTypes> types()
    {
        auto all = std::make_shared<ComponentTypes>();
        all->add<Listener>("Test.Listener");
        return all;
    }
    constexpr float kStep = World::kDefaultFixedStep;
    void run(World& world, float seconds) { for (int i = 0; i < static_cast<int>(seconds / kStep + 0.5f); ++i) { world.advance(kStep); } }
    bool near(float a, float b, float by = 0.02f) { return std::fabs(a - b) <= by; }

    Entity& box(World& world, std::string name, Vector3 at, Vector3 size, bool falls)
    {
        Entity& entity = world.createEntity(std::move(name));
        entity.transform().position = at;
        entity.add<BoxCollider>().size = size;
        if (falls) { entity.add<RigidBody>(); }
        return entity;
    }
}

CNA_STUDIO_TEST(ABodyFallsAsFastAsItShouldAndStaysOnTheFloor)
{
    told.clear();
    World world{types()};
    box(world, "Floor", {0, -0.5f, 0}, {20, 1, 20}, false);
    Entity& crate = box(world, "Crate", {0, 5.5f, 0}, {1, 1, 1}, true);
    crate.add<Listener>();
    run(world, 0.5f);
    CNA_STUDIO_EXPECT(near(crate.transform().position.y, 5.5f - 0.5f * 9.81f * 0.25f, 0.05f));
    CNA_STUDIO_EXPECT(near(crate.get<RigidBody>()->velocity.y, -9.81f * 0.5f, 0.05f));
    CNA_STUDIO_EXPECT(!crate.get<RigidBody>()->onGround() && news().empty());
    run(world, 3.0f);  // Long enough to fall asleep, which must not look like leaving the floor.
    CNA_STUDIO_EXPECT(near(crate.transform().position.y, 0.5f));
    CNA_STUDIO_EXPECT(length(crate.get<RigidBody>()->velocity) == 0.0f);
    CNA_STUDIO_EXPECT(crate.get<RigidBody>()->onGround());
    CNA_STUDIO_EXPECT_EQ(news(), std::string{"Crate+Floor"});
    CNA_STUDIO_EXPECT(near(lastNormal.y, 1.0f));

    crate.get<RigidBody>()->addImpulse({0, 5, 0});
    run(world, 0.2f);
    CNA_STUDIO_EXPECT(crate.transform().position.y > 1.0f && !crate.get<RigidBody>()->onGround());
    CNA_STUDIO_EXPECT_EQ(news(), std::string{"Crate-Floor"});
}

CNA_STUDIO_TEST(WhatHoldsABodyUpIsMissedWhenItGoes)
{
    World world{types()};
    Entity& floor = box(world, "Floor", {0, -0.5f, 0}, {20, 1, 20}, false);
    Entity& crate = box(world, "Crate", {0, 0.5f, 0}, {1, 1, 1}, true);
    run(world, 2.0f);
    floor.transform().position.y = -10.5f;
    run(world, 0.5f);
    CNA_STUDIO_EXPECT(crate.transform().position.y < -0.3f);
    floor.transform().position.y = -0.5f;
    crate.transform().position = {0, 0.5f, 0};
    crate.get<RigidBody>()->velocity = {};
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(near(crate.transform().position.y, 0.5f));
    floor.setEnabled(false);
    run(world, 0.5f);
    CNA_STUDIO_EXPECT(crate.transform().position.y < -0.3f);
    crate.get<RigidBody>()->setEnabled(false);  // Now it is a wall itself.
    const float stopped = crate.transform().position.y;
    run(world, 0.5f);
    CNA_STUDIO_EXPECT_EQ(crate.transform().position.y, stopped);
    world.destroy(crate);
    run(world, 0.1f);
}

CNA_STUDIO_TEST(AFlatWorldCountsInPixelsAndFallsDownThePicture)
{
    World world{types(), CNA::Studio::SceneCoordinates::YDown};
    box(world, "Floor", {400, 632, 0}, {800, 64, 1}, false);
    Entity& crate = box(world, "Crate", {400, 100, 7}, {32, 32, 1}, true);
    crate.transform().rotation = axisAngle({0, 0, 1}, 0.3f);
    run(world, 0.5f);
    CNA_STUDIO_EXPECT(near(crate.transform().position.y, 100 + 0.5f * 981.0f * 0.25f, 5.0f));
    run(world, 4.0f);
    CNA_STUDIO_EXPECT(near(crate.transform().position.y, 584.0f, 0.5f));
    CNA_STUDIO_EXPECT_EQ(crate.transform().position.z, 7.0f);
    const Quaternion q = crate.transform().rotation;
    CNA_STUDIO_EXPECT(near(q.x, 0.0f, 1e-5f) && near(q.y, 0.0f, 1e-5f));
    CNA_STUDIO_EXPECT(crate.get<RigidBody>()->onGround());
}

CNA_STUDIO_TEST(BodiesPushRollBounceAndSlideByTheirMaterial)
{
    World world{types()};
    Entity& floor = box(world, "Floor", {0, -0.5f, 0}, {100, 1, 100}, false);
    floor.get<BoxCollider>()->friction = 1.0f;
    Entity& rubber = world.createEntity("Rubber");
    rubber.transform().position = {0, 3, 0};
    rubber.add<SphereCollider>().bounciness = 0.8f;
    rubber.add<RigidBody>();
    Entity& ice = box(world, "Ice", {0, 0.5f, 10}, {1, 1, 1}, true);
    ice.get<BoxCollider>()->friction = 0.0f;
    ice.get<RigidBody>()->velocity = {3, 0, 0};
    Entity& rough = box(world, "Rough", {0, 0.5f, 20}, {1, 1, 1}, true);
    rough.get<BoxCollider>()->friction = 1.0f;
    rough.get<RigidBody>()->velocity = {3, 0, 0};
    Entity& heavy = box(world, "Heavy", {0, 0.5f, 30}, {1, 1, 1}, true);
    heavy.get<RigidBody>()->mass = 10.0f;
    heavy.get<RigidBody>()->velocity = {4, 0, 0};
    heavy.get<BoxCollider>()->friction = 0.0f;
    Entity& light = box(world, "Light", {2, 0.5f, 30}, {1, 1, 1}, true);
    light.get<BoxCollider>()->friction = 0.0f;
    float highest = 0.0f;
    run(world, 0.8f);
    for (int i = 0; i < 60; ++i) { world.advance(kStep); highest = std::max(highest, rubber.transform().position.y); }
    CNA_STUDIO_EXPECT(highest > 1.5f && highest < 3.0f);
    CNA_STUDIO_EXPECT(near(ice.transform().position.x, 5.4f, 0.2f));
    CNA_STUDIO_EXPECT(rough.transform().position.x < 1.0f);
    CNA_STUDIO_EXPECT(light.get<RigidBody>()->velocity.x > 3.0f && heavy.get<RigidBody>()->velocity.x > 2.5f);
}

CNA_STUDIO_TEST(TriggersReportAndLetThrough)
{
    told.clear();
    World world{types()};
    Entity& gate = box(world, "Gate", {0, 0, 0}, {2, 1, 2}, false);
    gate.get<BoxCollider>()->trigger = true;
    gate.add<Listener>();
    Entity& ball = world.createEntity("Ball");
    ball.transform().position = {0, 3, 0};
    ball.add<SphereCollider>();
    ball.add<RigidBody>();
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(ball.transform().position.y < -5.0f);
    CNA_STUDIO_EXPECT_EQ(news(), std::string{"Gate+Ball? Gate-Ball"});
}

CNA_STUDIO_TEST(CollidersBelowABodyArePartOfIt)
{
    told.clear();
    World world{types()};
    box(world, "Floor", {0, -0.5f, 0}, {20, 1, 20}, false);
    Entity& root = world.createEntity("Table");
    root.transform().position = {0, 2, 0};
    root.add<RigidBody>();
    root.add<Listener>();
    for (const float x : {-1.0f, 1.0f})
    {
        Entity& leg = world.createEntity("Leg", &root);
        leg.transform().position = {x, 0, 0};
        leg.transform().scale = {0.2f, 2.0f, 1.0f};
        leg.add<BoxCollider>();
    }
    Entity& held = world.createEntity("Held", &root);
    held.transform().position = {0, 1, 0};
    run(world, 3.0f);
    CNA_STUDIO_EXPECT(near(root.transform().position.y, 1.0f));
    CNA_STUDIO_EXPECT(near(held.transform().worldPosition().y, 2.0f));
    CNA_STUDIO_EXPECT_EQ(news(), std::string{"Table+Floor"});
}

CNA_STUDIO_TEST(ABodyBelowAnotherEntityIsWrittenRelativeToIt)
{
    World world{types()};
    Entity& parent = world.createEntity("Parent");
    parent.transform().position = {10, 4, 0};
    parent.transform().rotation = axisAngle({0, 1, 0}, kPi / 2);
    parent.transform().scale = {2, 2, 2};
    Entity& child = world.createEntity("Child", &parent);
    child.transform().position = {1, 0, 0};
    child.add<SphereCollider>();
    child.add<RigidBody>();
    const Vector3 before = child.transform().worldPosition();
    run(world, 0.5f);
    const Vector3 after = child.transform().worldPosition();
    CNA_STUDIO_EXPECT(near(after.x, before.x, 1e-3f) && near(after.z, before.z, 1e-3f) && near(after.y, before.y - 1.22f, 0.05f));
    CNA_STUDIO_EXPECT(near(child.transform().position.x, 1.0f, 1e-3f));
}

CNA_STUDIO_TEST(AWallThatMovesCarriesAndPushes)
{
    World world{types()};
    Entity& lift = box(world, "Lift", {0, -0.5f, 0}, {4, 1, 4}, false);
    lift.add<Listener>().each = [](Listener& self) { self.transform().position += Vector3{1.0f * kStep, 2.0f * kStep, 0}; };
    Entity& rider = box(world, "Rider", {0, 0.5f, 0}, {1, 1, 1}, true);
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(near(rider.transform().position.y, 4.5f, 0.1f));
    CNA_STUDIO_EXPECT(near(rider.transform().position.x, 2.0f, 0.2f));
    lift.get<Listener>()->each = nullptr;
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(near(rider.transform().position.y, 4.5f, 0.1f));
}

CNA_STUDIO_TEST(SettingsForSpecialBodies)
{
    World world{types()};
    box(world, "Floor", {0, -0.5f, 0}, {20, 1, 20}, false);
    box(world, "Wall", {5, 5, 0}, {0.05f, 10, 10}, false);
    Entity& walker = world.createEntity("Walker");
    walker.transform().position = {0, 1.0f, 0};
    walker.add<CapsuleCollider>();
    RigidBody& body = walker.add<RigidBody>();
    body.freezeRotation = true;
    walker.add<Listener>().each = [&](Listener&) { body.velocity.x = 2.0f; };
    Entity& bullet = world.createEntity("Bullet");
    bullet.transform().position = {0, 3, 0};
    bullet.add<SphereCollider>().radius = 0.05f;
    bullet.add<RigidBody>().velocity = {200, 0, 0};
    bullet.get<RigidBody>()->continuous = true;
    bullet.get<RigidBody>()->gravityScale = 0.0f;
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(near(walker.transform().position.x, 2.0f, 0.1f) && near(walker.transform().position.y, 1.0f));
    CNA_STUDIO_EXPECT(near(walker.transform().rotation.w, 1.0f, 1e-4f));
    CNA_STUDIO_EXPECT(bullet.transform().position.x < 5.0f);
    CNA_STUDIO_EXPECT(near(bullet.transform().position.y, 3.0f, 0.3f));

    auto space = world.environment();
    space.gravityScale = 0.0f;
    world.setEnvironment(space);
    CNA_STUDIO_EXPECT(length(world.gravity()) == 0.0f);
    body.addForce({0, 60, 0});  // One step of it: a sixtieth of a second at 60 units/s².
    world.advance(kStep);
    CNA_STUDIO_EXPECT(near(body.velocity.y, 1.0f, 0.05f));
}

CNA_STUDIO_TEST(ARayMeetsTheNearestCollider)
{
    World world{types()};
    Entity& near1 = box(world, "Near", {5, 0, 0}, {2, 2, 2}, false);
    box(world, "Far", {10, 0, 0}, {2, 2, 2}, false);
    Entity& gate = box(world, "Gate", {2, 0, 0}, {1, 1, 1}, false);
    gate.get<BoxCollider>()->trigger = true;
    Entity& self = box(world, "Self", {0, 0, 0}, {1, 1, 1}, true);
    const auto hit = raycast(world, {0, 0, 0}, {3, 0, 0}, 100.0f, &self);
    CNA_STUDIO_EXPECT(hit.has_value());
    if (hit)
    {
        CNA_STUDIO_EXPECT(hit->entity == &near1 && near(hit->distance, 4.0f, 1e-3f) && near(hit->point.x, 4.0f, 1e-3f) && near(hit->normal.x, -1.0f, 1e-3f));
    }
    const auto past = raycast(world, {0, 0, 0}, {1, 0, 0}, 100.0f, &near1);
    CNA_STUDIO_EXPECT(past && past->entity->name() == "Far");
    CNA_STUDIO_EXPECT(!raycast(world, {0, 0, 0}, {1, 0, 0}, 3.0f, &self));
    CNA_STUDIO_EXPECT(!raycast(world, {0, 0, 0}, {0, 0, 1}, 100.0f, &self));
}

CNA_STUDIO_TEST(ShapesWithoutBodiesTouchOnlyWhereTheyReallyDo)
{
    told.clear();
    World world{types()};
    Entity& a = world.createEntity("A");
    a.add<SphereCollider>();
    a.add<Listener>();
    Entity& b = world.createEntity("B");
    b.add<SphereCollider>();
    b.transform().position = {0.8f, 0.8f, 0};  // Their boxes overlap, they do not.
    world.advance(kStep);
    CNA_STUDIO_EXPECT(news().empty());
    b.transform().position = {0.6f, 0.6f, 0};
    world.advance(kStep);
    CNA_STUDIO_EXPECT_EQ(news(), std::string{"A+B"});
    CNA_STUDIO_EXPECT(near(lastNormal.x, -0.707f) && near(lastNormal.y, -0.707f));
}

CNA_STUDIO_TEST(TheSameStepsGiveTheSameHeap)
{
    const auto heap = [] {
        World world{types()};
        box(world, "Floor", {0, -0.5f, 0}, {40, 1, 40}, false);
        std::vector<Entity*> crates;
        for (int i = 0; i < 300; ++i)
        {
            crates.push_back(&box(world, "Crate", {static_cast<float>(i % 7) * 1.05f, 0.5f + static_cast<float>(i / 49) * 1.1f, static_cast<float>(i / 7 % 7) * 1.05f}, {1, 1, 1}, true));
        }
        const auto begin = std::chrono::steady_clock::now();
        run(world, 1.0f);
        const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        std::printf("  300 crates: %.2f ms a step\n", took / 60.0);
        std::vector<Vector3> places;
        for (const Entity* crate : crates) { places.push_back(crate->transform().position); }
        return places;
    };
    const auto one = heap(), other = heap();
    bool equal = true;
    for (std::size_t i = 0; i < one.size(); ++i) { equal = equal && length(one[i] - other[i]) == 0.0f; }
    CNA_STUDIO_EXPECT(equal);
    CNA_STUDIO_EXPECT(std::ranges::all_of(one, [](const Vector3& at) { return at.y > 0.4f; }));
}

CNA_STUDIO_TEST(TilesAreAFloorThatNothingStumblesOn)
{
    World world{types(), CNA::Studio::SceneCoordinates::YDown};
    Entity& level = world.createEntity("Level");
    level.transform().position = {100, 200, 0};
    Tilemap& map = level.add<Tilemap>();
    map.columns = 20;
    map.rows = 4;
    map.tiles.assign(80, -1);
    for (int column = 0; column < 20; ++column) { map.tiles[static_cast<std::size_t>(40 + column)] = 3; map.tiles[static_cast<std::size_t>(60 + column)] = 5; }
    map.tiles[19] = map.tiles[39] = 3;  // A wall at the right end,
    map.tiles[25] = 9;                  // and a flower to walk through.
    TilemapCollider& stone = level.add<TilemapCollider>();
    CNA_STUDIO_EXPECT_EQ(stone.solidAreas().size(), std::size_t{3});
    stone.solid = {3, 5};
    CNA_STUDIO_EXPECT_EQ(stone.solidAreas().size(), std::size_t{2});
    map.tiles[45] = 5;  // Other tiles of the same floor.

    Entity& walker = world.createEntity("Walker");
    walker.transform().position = {140, 230, 0};
    walker.add<BoxCollider>().size = {24, 40, 1};
    walker.get<BoxCollider>()->friction = 0.0f;
    RigidBody& body = walker.add<RigidBody>();
    body.freezeRotation = true;
    walker.add<Listener>().each = [&](Listener&) { body.velocity.x = 200.0f; };
    run(world, 0.3f);
    float highest = 1000.0f, lowest = 0.0f;
    for (int i = 0; i < 90; ++i)
    {
        world.advance(kStep);
        highest = std::min(highest, walker.transform().position.y);
        lowest = std::max(lowest, walker.transform().position.y);
    }
    CNA_STUDIO_EXPECT(near(highest, 244.0f, 0.5f) && near(lowest, 244.0f, 0.5f));  // The floor begins at 264.
    CNA_STUDIO_EXPECT(walker.transform().position.x > 470.0f);
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(near(walker.transform().position.x, 100 + 19 * 32 - 12, 0.6f));
    map.tiles.assign(80, -1);
    run(world, 0.5f);
    CNA_STUDIO_EXPECT(walker.transform().position.y > 300.0f);
}

namespace
{
    /** @brief Boxes as an importer would give them, with Y down: from low to high as a scene with Y up sees them. */
    CNA::Studio::MeshData boxes(const std::vector<std::pair<Vector3, Vector3>>& all)
    {
        CNA::Studio::MeshData mesh;
        CNA::Studio::MeshPart& part = mesh.parts.emplace_back();
        for (const auto& [low, high] : all)
        {
            const auto from = static_cast<std::uint32_t>(part.vertices.size());
            for (int i = 0; i < 8; ++i)
            {
                CNA::Studio::MeshVertex vertex;
                vertex.position = {(i & 1) != 0 ? high.x : low.x, -((i & 2) != 0 ? high.y : low.y), (i & 4) != 0 ? high.z : low.z};
                part.vertices.push_back(vertex);
            }
            // Counter-clockwise from outside with Y up; mirroring it makes that clockwise, so an importer turns it round.
            for (const auto& [a, b, c, d] : {std::array{4, 5, 7, 6}, {1, 0, 2, 3}, {5, 1, 3, 7}, {0, 4, 6, 2}, {6, 7, 3, 2}, {0, 1, 5, 4}})
            {
                for (const int k : {a, c, b, a, d, c}) { part.indices.push_back(from + static_cast<std::uint32_t>(k)); }
            }
        }
        return mesh;
    }
    /** @brief An entity that shows @p mesh and is as solid as that. */
    Entity& shown(World& world, std::string name, const CNA::Studio::MeshData& mesh, Vector3 at)
    {
        world.setModelProvider([&mesh](const Uuid&) { return &mesh; });
        Entity& entity = world.createEntity(std::move(name));
        entity.transform().position = at;
        entity.add<ModelRenderer>().model.id = Uuid::generate();
        entity.add<ModelCollider>();
        return entity;
    }
}

CNA_STUDIO_TEST(AGateOfAModelLetsThroughAndItsHullDoesNot)
{
    told.clear();
    // Two posts and what lies on them, 3 wide and 3 high, as large again by its Transform.
    const CNA::Studio::MeshData gate = boxes({{{-1.5f, 0, -0.5f}, {-1, 2.5f, 0.5f}}, {{1, 0, -0.5f}, {1.5f, 2.5f, 0.5f}}, {{-1.5f, 2.5f, -0.5f}, {1.5f, 3, 0.5f}}});
    World world{types()};
    Entity& arch = shown(world, "Gate", gate, {0, 0, 0});
    arch.transform().scale = {2, 2, 2};
    CNA_STUDIO_EXPECT(!raycast(world, {0, 1, 10}, {0, 0, -1}, 20));
    const auto post = raycast(world, {2.5f, 1, 10}, {0, 0, -1}, 20);
    CNA_STUDIO_EXPECT(post && post->entity == &arch && near(post->point.z, 1.0f) && near(post->normal.z, 1.0f));

    Entity& ball = world.createEntity("Ball");
    ball.transform().position = {0, 1, 5};
    ball.add<SphereCollider>();
    ball.add<RigidBody>().gravityScale = 0;
    ball.get<RigidBody>()->velocity = {0, 0, -10};
    Entity& drop = world.createEntity("Drop");
    drop.transform().position = {0, 8, 0};
    drop.add<SphereCollider>();
    drop.add<RigidBody>();
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(near(ball.transform().position.z, -5.0f, 0.05f));
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(near(drop.transform().position.y, 6.5f, 0.03f));

    arch.get<ModelCollider>()->convex = true;
    ball.transform().position = {0, 1, 5};
    ball.get<RigidBody>()->velocity = {0, 0, -10};
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(ball.transform().position.z > 1.4f);
    CNA_STUDIO_EXPECT_EQ(arch.get<ModelCollider>()->outline().size(), std::size_t{12});  // The hull is a box.

    // A gate that falls has the hull whatever it says, and stands on its feet.
    arch.get<ModelCollider>()->convex = false;
    CNA_STUDIO_EXPECT(arch.get<ModelCollider>()->outline().size() > 40);
    world.destroy(drop);
    world.destroy(ball);
    box(world, "Floor", {0, -3.5f, 0}, {30, 1, 30}, false);
    arch.add<RigidBody>().mass = 50;
    run(world, 3.0f);
    CNA_STUDIO_EXPECT(near(arch.transform().position.y, -3.0f, 0.03f));
    CNA_STUDIO_EXPECT(arch.get<RigidBody>()->onGround());
}

CNA_STUDIO_TEST(AModelInAFlatWorldIsItsSilhouette)
{
    const CNA::Studio::MeshData slab = boxes({{{-50, -10, 300}, {50, 10, 320}}});  // Far from the plane where everything moves.
    World world{types(), CNA::Studio::SceneCoordinates::YDown};
    shown(world, "Slab", slab, {0, 200, 0});
    Entity& crate = box(world, "Crate", {40, 0, 0}, {20, 20, 1}, true);
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(near(crate.transform().position.y, 180.0f, 0.5f));
}

CNA_STUDIO_TEST(WhatHasNoBodyIsToldOfAModelsRealShape)
{
    told.clear();
    const CNA::Studio::MeshData gate = boxes({{{-1.5f, 0, -0.5f}, {-1, 2.5f, 0.5f}}, {{1, 0, -0.5f}, {1.5f, 2.5f, 0.5f}}, {{-1.5f, 2.5f, -0.5f}, {1.5f, 3, 0.5f}}});
    World world{types()};
    shown(world, "Gate", gate, {0, 0, 0}).add<Listener>();
    shown(world, "Other", gate, {0, 0, 0});  // Two of triangles do not meet.
    Entity& hand = box(world, "Hand", {0, 1, 0}, {0.5f, 0.5f, 0.5f}, false);
    run(world, 0.1f);
    CNA_STUDIO_EXPECT_EQ(news(), std::string{});
    hand.transform().position.x = 1.0f;
    run(world, 0.1f);
    CNA_STUDIO_EXPECT_EQ(news(), std::string{"Gate+Hand"});
}

CNA_STUDIO_TEST(LayersSayWhatPassesThroughWhat)
{
    told.clear();
    World world{types()};
    world.setLayersCollide("Shots", "Default", false);
    CNA_STUDIO_EXPECT(!world.layersCollide("Default", "Shots") && world.layersCollide("Shots", "Shots"));
    box(world, "Floor", {0, -0.5f, 0}, {20, 1, 20}, false);
    Entity& shot = box(world, "Shot", {0, 1, 0}, {1, 1, 1}, true);
    shot.add<Layer>().layer = "Shots";
    shot.add<Listener>();
    Entity& crate = box(world, "Crate", {3, 1, 0}, {1, 1, 1}, true);
    // The collider below a body is on the body's layer, unless it says another.
    Entity& cart = world.createEntity("Cart");
    cart.transform().position = {6, 1, 0};
    cart.add<Layer>().layer = "Shots";
    cart.add<RigidBody>();
    Entity& wheel = world.createEntity("Wheel", &cart);
    wheel.add<BoxCollider>();
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(shot.transform().position.y < -2.0f && cart.transform().position.y < -2.0f);
    CNA_STUDIO_EXPECT(near(crate.transform().position.y, 0.5f));
    CNA_STUDIO_EXPECT_EQ(news(), std::string{});

    // Changed while something rests: it falls. And changed back, it stands.
    world.setLayersCollide("Default", "Default", false);
    run(world, 0.5f);
    CNA_STUDIO_EXPECT(crate.transform().position.y < 0.0f);
    world.setLayersCollide("Shots", "Default", true);
    shot.transform().position = {0, 1, 0};
    shot.get<RigidBody>()->velocity = {};
    cart.transform().position = {6, 1, 0};
    cart.get<RigidBody>()->velocity = {};
    wheel.add<Layer>().layer = "Default";
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(near(shot.transform().position.y, 0.5f));
    CNA_STUDIO_EXPECT(cart.transform().position.y < -2.0f);

    // Without a body, too.
    World still{types()};
    box(still, "A", {}, {1, 1, 1}, false).add<Listener>();
    box(still, "B", {}, {1, 1, 1}, false).add<Layer>().layer = "Shots";
    still.setLayersCollide("Shots", "Default", false);
    told.clear();
    run(still, 0.1f);
    CNA_STUDIO_EXPECT_EQ(news(), std::string{});
    still.setLayersCollide("Shots", "Default", true);
    run(still, 0.1f);
    CNA_STUDIO_EXPECT_EQ(news(), std::string{"A+B"});
}

CNA_STUDIO_TEST(ASmoothBodyMovesEvenlyAtAnyRate)
{
    const auto unevenness = [](bool smooth) {
        World world{types()};
        Entity& car = world.createEntity("Car");
        car.add<SphereCollider>();
        RigidBody& body = car.add<RigidBody>();
        body.gravityScale = 0;
        body.velocity = {6, 0, 0};
        body.smooth = smooth;
        float worst = 0.0f, last = 0.0f;
        for (int frame = 0; frame < 288; ++frame)  // Two seconds at 144 pictures a second.
        {
            world.advance(1.0f / 144.0f);
            const float x = car.transform().position.x;
            if (frame > 10) { worst = std::max(worst, std::fabs((x - last) - 6.0f / 144.0f)); }
            last = x;
        }
        CNA_STUDIO_EXPECT(near(last, 12.0f, 0.11f));
        return worst;
    };
    CNA_STUDIO_EXPECT(unevenness(false) > 0.04f);
    CNA_STUDIO_EXPECT(unevenness(true) < 0.002f);

    // Fixed steps see where it really is, and who puts it elsewhere is obeyed at once.
    World world{types()};
    Entity& car = world.createEntity("Car");
    car.add<SphereCollider>();
    RigidBody& body = car.add<RigidBody>();
    body.gravityScale = 0;
    body.velocity = {6, 0, 0};
    body.smooth = true;
    std::vector<float> seen;
    car.add<Listener>().each = [&](Listener& one) { seen.push_back(one.transform().position.x); };
    for (int frame = 0; frame < 48; ++frame) { world.advance(1.0f / 144.0f); }
    for (std::size_t i = 1; i < seen.size(); ++i) { CNA_STUDIO_EXPECT(near(seen[i] - seen[i - 1], 0.1f, 0.0005f)); }
    car.transform().position = {100, 0, 0};
    world.advance(1.0f / 144.0f);
    CNA_STUDIO_EXPECT(car.transform().position.x >= 100.0f && car.transform().position.x < 100.2f);
    world.advance(1.0f / 144.0f);
    CNA_STUDIO_EXPECT(car.transform().position.x >= 100.0f && car.transform().position.x < 100.2f);
}

CNA_STUDIO_TEST(ADoorTurnsAboutItsHingeAndIsDrivenAndLimited)
{
    World world{types()};
    Entity& door = box(world, "Door", {1, 0, 0}, {2, 2, 0.1f}, true);
    door.get<RigidBody>()->gravityScale = 0;
    Joint& hinge = door.add<Joint>();
    hinge.anchor = {-1, 0, 0};
    hinge.motorSpeed = 90;
    hinge.motorForce = 100;
    run(world, 0.5f);
    CNA_STUDIO_EXPECT(near(hinge.position(), 45.0f, 1.0f));
    // As a rotation about +Y turns: what was at +X goes to -Z.
    const Vector3 at = door.transform().position;
    CNA_STUDIO_EXPECT(near(at.x, std::cos(hinge.position() * kPi / 180.0f), 0.01f) && near(at.z, -std::sin(hinge.position() * kPi / 180.0f), 0.01f) && near(at.y, 0.0f, 0.001f));

    // Limits count from where it began, though the joint is made anew.
    hinge.limited = true;
    hinge.lowest = -30;
    hinge.highest = 60;
    door.get<RigidBody>()->mass = 3;
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(near(hinge.position(), 60.0f, 1.0f));
    hinge.motorSpeed = -90;
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(near(hinge.position(), -30.0f, 1.0f));
    CNA_STUDIO_EXPECT(near(length(door.transform().position), 1.0f, 0.01f));
    hinge.motorSpeed = 0;
    door.get<RigidBody>()->addImpulse({0, 0, -10});
    run(world, 0.5f);
    CNA_STUDIO_EXPECT(near(hinge.position(), -25.0f, 3.0f));  // It brakes: 2.5 radians per second within a tenth of one.
}

CNA_STUDIO_TEST(AChainHangsAndTearsWhereItIsAskedTo)
{
    told.clear();
    World world{types()};
    Entity& hook = box(world, "Hook", {0, 10, 0}, {0.2f, 0.2f, 0.2f}, false);
    Entity* above = &hook;
    std::vector<Entity*> links;
    for (int i = 0; i < 5; ++i)
    {
        Entity& link = box(world, "Link" + std::to_string(i), {0.5f + static_cast<float>(i), 10, 0}, {1.1f, 0.2f, 0.2f}, true);
        Joint& joint = link.add<Joint>();
        joint.kind = JointKind::Ball;
        joint.other = EntityRef{*above};
        joint.anchor = {-0.5f, 0, 0};
        link.add<Listener>();
        links.push_back(&link);
        above = &link;
    }
    for (Entity* link : links) { link->get<RigidBody>()->angularDrag = 2; link->get<RigidBody>()->drag = 1; }
    run(world, 12.0f);
    for (std::size_t i = 0; i < links.size(); ++i)
    {
        CNA_STUDIO_EXPECT(near(links[i]->transform().position.x, 0.0f, 0.15f));  // It falls asleep on its last swing.
        CNA_STUDIO_EXPECT(near(links[i]->transform().position.y, 9.5f - static_cast<float>(i), 0.05f));
    }
    // They overlap, and those that are joined do not touch.
    CNA_STUDIO_EXPECT(news().find("Hook") == std::string::npos);

    // Five kilograms pull at the first, one at the last.
    for (Entity* link : links) { link->get<Joint>()->breakForce = 25; }
    links[0]->get<Joint>()->breakForce = links[1]->get<Joint>()->breakForce = 0;
    run(world, 0.1f);
    CNA_STUDIO_EXPECT(links[2]->get<Joint>()->isBroken() && !links[0]->get<Joint>()->isBroken() && !links[3]->get<Joint>()->isBroken());
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(links[2]->transform().position.y < 5.0f && near(links[1]->transform().position.y, 8.5f, 0.05f));

    // What it hangs on goes: everything falls, and nothing is left behind.
    world.destroy(hook);
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(links[0]->transform().position.y < 7.0f);
    world.destroy(*links[0]);
    run(world, 0.2f);
}

CNA_STUDIO_TEST(RopesSpringsSlidersAndWhatIsFixed)
{
    World world{types()};
    Entity& beam = box(world, "Beam", {0, 10, 0}, {10, 0.2f, 0.2f}, false);
    const auto hang = [&](float x, JointKind kind) -> Entity& {
        Entity& one = box(world, "One", {x, 8, 0}, {0.5f, 0.5f, 0.5f}, true);
        one.get<RigidBody>()->drag = 1;
        Joint& joint = one.add<Joint>();
        joint.kind = kind;
        joint.other = EntityRef{beam};
        joint.otherAnchor = {x, 0, 0};
        return one;
    };
    Entity& rod = hang(-4, JointKind::Distance);
    Entity& rope = hang(-2, JointKind::Distance);
    rope.get<Joint>()->limited = true;
    rope.get<Joint>()->highest = 5;
    Entity& spring = hang(0, JointKind::Distance);
    spring.get<Joint>()->spring = 1;
    Entity& fixed = hang(2, JointKind::Fixed);
    fixed.get<RigidBody>()->angularVelocity = {5, 5, 5};
    Entity& lift = hang(4, JointKind::Slider);
    lift.get<Joint>()->limited = true;
    lift.get<Joint>()->lowest = -3;
    lift.get<Joint>()->highest = 1;
    run(world, 8.0f);
    CNA_STUDIO_EXPECT(near(rod.transform().position.y, 8.0f) && near(rope.transform().position.y, 5.0f));
    // A mass on a spring of 1 Hz hangs g / (2 pi)^2 lower.
    CNA_STUDIO_EXPECT(near(spring.transform().position.y, 8.0f - 9.81f / (4 * kPi * kPi), 0.03f));
    CNA_STUDIO_EXPECT(near(fixed.transform().position.y, 8.0f) && std::fabs(fixed.transform().rotation.w) > 0.9999f);
    CNA_STUDIO_EXPECT(near(lift.transform().position.y, 5.0f) && near(lift.get<Joint>()->position(), -3.0f));
    lift.get<Joint>()->motorSpeed = 2;
    lift.get<Joint>()->motorForce = 50;
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(near(lift.transform().position.y, 7.0f, 0.1f) && near(lift.transform().position.x, 4.0f));
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(near(lift.transform().position.y, 9.0f));

    // A wall that a behaviour moves takes them along.
    beam.add<Listener>().each = [](Listener& one) { one.transform().position.x += 0.01f; };
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(near(fixed.transform().position.x, 2.0f + 1.2f, 0.03f) && near(lift.transform().position.x, 5.2f, 0.03f));
}

CNA_STUDIO_TEST(JointsInAFlatWorldTurnInThePicture)
{
    World world{types(), CNA::Studio::SceneCoordinates::YDown};
    Entity& arm = box(world, "Arm", {150, 100, 0}, {100, 10, 1}, true);
    arm.add<Joint>().anchor = {-50, 0, 0};
    arm.get<RigidBody>()->angularDrag = 3;
    Entity& stuck = box(world, "Stuck", {400, 100, 0}, {40, 40, 1}, true);
    stuck.add<Joint>().kind = JointKind::Fixed;
    stuck.get<RigidBody>()->angularVelocity = {0, 0, 8};
    Entity& lift = box(world, "Lift", {600, 100, 0}, {40, 40, 1}, true);
    Joint& slider = lift.add<Joint>();
    slider.kind = JointKind::Slider;
    slider.motorSpeed = -50;
    slider.motorForce = 5000;
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(near(lift.transform().position.y, 50.0f, 2.0f) && near(lift.transform().position.x, 600.0f, 0.5f));
    run(world, 9.0f);
    CNA_STUDIO_EXPECT(near(arm.transform().position.x, 100.0f, 2.0f) && near(arm.transform().position.y, 150.0f, 1.0f));
    CNA_STUDIO_EXPECT(near(arm.get<Joint>()->position(), 90.0f, 2.0f));
    CNA_STUDIO_EXPECT(near(stuck.transform().position.y, 100.0f, 0.5f) && std::fabs(stuck.transform().rotation.w) > 0.9999f);
}

namespace
{
    Entity& figure(World& world, Vector3 at)
    {
        Entity& entity = world.createEntity("Figure");
        entity.transform().position = at;
        CapsuleCollider& shape = entity.add<CapsuleCollider>();
        shape.radius = 0.3f;
        shape.height = 1.8f;
        entity.add<Character>();
        return entity;
    }
    /** @brief A slope of that many degrees that begins at x = 2 and rises to the right. */
    void slope(World& world, float degrees)
    {
        Entity& entity = box(world, "Slope", {}, {20, 1, 20}, false);
        const float angle = degrees * 3.14159265f / 180.0f;
        entity.transform().rotation = CNA::Studio::quaternionFromZRotation(angle);
        entity.transform().position = {2.0f + 10.0f * std::cos(angle) + 0.5f * std::sin(angle), 10.0f * std::sin(angle) - 0.5f * std::cos(angle), 0};
    }
}

CNA_STUDIO_TEST(ACharacterWalksStopsAndJumps)
{
    told.clear();
    World world{types()};
    box(world, "Floor", {0, -0.5f, 0}, {40, 1, 40}, false);
    Entity& entity = figure(world, {0, 2, 0});
    entity.add<Listener>();
    Character& character = *entity.get<Character>();
    run(world, 0.1f);
    CNA_STUDIO_EXPECT(!character.onGround());
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(character.onGround() && near(entity.transform().position.y, 0.9f, 0.03f));
    CNA_STUDIO_EXPECT_EQ(news(), std::string{"Figure+Floor"});
    CNA_STUDIO_EXPECT(near(character.groundNormal().y, 1.0f));

    character.walk = {3, 100, 0};  // Up and down are not its to choose.
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(near(entity.transform().position.x, 3.0f, 0.05f) && near(entity.transform().position.y, 0.9f, 0.03f));
    CNA_STUDIO_EXPECT(near(character.velocity().x, 3.0f, 0.05f));
    character.walk = {};
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(near(entity.transform().position.x, 3.0f, 0.05f));
    CNA_STUDIO_EXPECT(news().empty());  // It never left the floor, nor was it told so.

    character.jump(5.0f);
    float highest = 0.0f;
    for (int i = 0; i < 120; ++i) { world.advance(kStep); highest = std::max(highest, entity.transform().position.y); }
    CNA_STUDIO_EXPECT(near(highest, 0.9f + 25.0f / (2 * 9.81f), 0.08f));
    CNA_STUDIO_EXPECT(character.onGround());
    CNA_STUDIO_EXPECT_EQ(news(), std::string{"Figure-Floor Figure+Floor"});
}

CNA_STUDIO_TEST(ACharacterClimbsStairsButNoWall)
{
    World world{types()};
    box(world, "Floor", {0, -0.5f, 0}, {40, 1, 40}, false);
    for (int i = 0; i < 5; ++i)
    {
        const float height = 0.3f * static_cast<float>(i + 1);
        box(world, "Stair", {2.0f + 0.5f * static_cast<float>(i) + 5.0f, height * 0.5f, 0}, {10, height, 4}, false);
    }
    Entity& entity = figure(world, {0, 0.9f, 0});
    Character& character = *entity.get<Character>();
    character.walk = {2, 0, 0};
    run(world, 3.5f);
    CNA_STUDIO_EXPECT(near(entity.transform().position.y, 0.9f + 1.5f, 0.05f) && entity.transform().position.x > 5.0f);
    // Down again, and at no moment in the air.
    character.walk = {-2, 0, 0};
    bool always = true;
    for (int i = 0; i < 200; ++i) { world.advance(kStep); always = always && character.onGround(); }
    CNA_STUDIO_EXPECT(near(entity.transform().position.y, 0.9f, 0.05f) && always);

    entity.transform().position = {0, 0.9f, 0};
    character.stepHeight = 0.1f;  // Its round end takes it a little higher.
    character.walk = {2, 0, 0};
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(entity.transform().position.x < 1.75f && near(entity.transform().position.y, 0.9f, 0.05f));
    CNA_STUDIO_EXPECT(near(character.velocity().x, 0.0f, 0.05f));
}

CNA_STUDIO_TEST(ACharacterWalksUpASlopeAndSlidesDownASteepOne)
{
    for (const float degrees : {30.0f, 65.0f})
    {
        World world{types()};
        box(world, "Floor", {-10, -0.5f, 0}, {24, 1, 40}, false);
        slope(world, degrees);
        Entity& entity = figure(world, {0, 0.9f, 0});
        Character& character = *entity.get<Character>();
        character.stepHeight = 0.1f;
        character.walk = {3, 0, 0};
        run(world, 2.5f);
        if (degrees < 50.0f)
        {
            CNA_STUDIO_EXPECT(entity.transform().position.y > 2.5f && character.onGround());
            // It stands where it stops.
            character.walk = {};
            run(world, 0.2f);
            const Vector3 at = entity.transform().position;
            run(world, 2.0f);
            CNA_STUDIO_EXPECT(near(entity.transform().position.x, at.x) && near(entity.transform().position.y, at.y));
            CNA_STUDIO_EXPECT(near(character.groundNormal().y, std::cos(degrees * 3.14159265f / 180.0f)));
        }
        else
        {
            CNA_STUDIO_EXPECT(entity.transform().position.y < 1.2f);
            character.walk = {};
            entity.transform().position = {5.0f, 8.0f, 0};
            run(world, 2.0f);
            CNA_STUDIO_EXPECT(entity.transform().position.x < 2.5f && entity.transform().position.y < 1.2f);
        }
    }
}

CNA_STUDIO_TEST(ACharacterRidesPushesAndIsSeen)
{
    World world{types()};
    box(world, "Floor", {0, -0.5f, 0}, {40, 1, 40}, false);
    Entity& platform = box(world, "Platform", {10, 0.5f, 0}, {4, 1, 4}, false);
    platform.add<Listener>().each = [](Listener& self) { self.transform().position += Vector3{1, 0.5f, 0} * kStep; };
    Entity& rider = figure(world, {10, 1.9f, 0});
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(near(rider.transform().position.x, 12.0f, 0.1f) && near(rider.transform().position.y, 2.9f, 0.06f));
    CNA_STUDIO_EXPECT(rider.get<Character>()->onGround());

    // It moves what is light, and stops at what is heavy.
    for (const float mass : {5.0f, 5000.0f})
    {
        Entity& crate = box(world, "Crate", {-8, 0.5f, 0}, {1, 1, 1}, true);
        crate.get<RigidBody>()->mass = mass;
        Entity& pusher = figure(world, {-10, 0.9f, 0});
        pusher.get<Character>()->walk = {2, 0, 0};
        run(world, 2.0f);
        CNA_STUDIO_EXPECT(mass < 100.0f ? crate.transform().position.x > -7.0f : near(crate.transform().position.x, -8.0f, 0.05f));
        CNA_STUDIO_EXPECT(pusher.transform().position.x < crate.transform().position.x - 0.7f);
        const std::optional<RayHit> seen = raycast(world, {-20, 1.0f, 0}, {1, 0, 0}, 50.0f);
        CNA_STUDIO_EXPECT(seen && seen->entity == &pusher);
        world.destroy(crate);
        world.destroy(pusher);
        world.advance(kStep);
    }
}

CNA_STUDIO_TEST(ACharacterMeetsTriggersAndLayers)
{
    told.clear();
    World world{types()};
    world.setDefaultLayer("Ground");
    world.setLayersCollide("Figures", "Ghosts", false);
    box(world, "Floor", {0, -0.5f, 0}, {40, 1, 40}, false);
    box(world, "Gate", {3, 1, 0}, {0.5f, 2, 4}, false).get<BoxCollider>()->trigger = true;
    box(world, "Ghost", {5, 1, 0}, {0.5f, 2, 4}, false).add<Layer>().layer = "Ghosts";
    box(world, "Wall", {8, 1, 0}, {0.5f, 2, 4}, false);
    Entity& entity = figure(world, {0, 0.9f, 0});
    entity.add<Layer>().layer = "Figures";
    entity.add<Listener>();
    // Its own reach is not told to it.
    Entity& reach = world.createEntity("Reach", &entity);
    reach.add<SphereCollider>().radius = 0.5f;
    reach.get<SphereCollider>()->trigger = true;
    entity.get<Character>()->walk = {4, 0, 0};
    run(world, 3.0f);
    CNA_STUDIO_EXPECT(near(entity.transform().position.x, 7.45f, 0.05f));
    CNA_STUDIO_EXPECT_EQ(news(), std::string{"Figure+Floor Figure+Gate? Figure-Gate Figure+Wall"});
    CNA_STUDIO_EXPECT(near(lastNormal.x, -1.0f));
}

CNA_STUDIO_TEST(ACharacterInAFlatWorldWalksInPixels)
{
    World world{types(), CNA::Studio::SceneCoordinates::YDown};
    box(world, "Floor", {0, 116, 0}, {4000, 32, 1}, false);
    box(world, "Step", {400, 95, 0}, {200, 10, 1}, false);
    Entity& entity = world.createEntity("Figure");
    entity.transform().position = {0, 0, 3};
    CapsuleCollider& shape = entity.add<CapsuleCollider>();
    shape.radius = 12;
    shape.height = 48;
    Character& character = entity.add<Character>();
    character.stepHeight = 12;
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(character.onGround() && near(entity.transform().position.y, 76.0f, 1.0f));
    character.walk = {200, 0, 50};
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(near(entity.transform().position.x, 400.0f, 5.0f) && near(entity.transform().position.y, 66.0f, 1.0f));
    CNA_STUDIO_EXPECT(near(entity.transform().position.z, 3.0f, 0.001f));
    character.jump(400.0f);
    run(world, 0.3f);
    CNA_STUDIO_EXPECT(entity.transform().position.y < 0.0f && !character.onGround());
}

CNA_STUDIO_TEST(QuestionsAskForLayersAndForTriggers)
{
    World world{types()};
    world.setLayersCollide("Shots", "Glass", false);
    Entity& pane = box(world, "Pane", {2, 0, 0}, {1, 1, 1}, false);
    pane.add<Layer>().layer = "Glass";
    Entity& zone = box(world, "Zone", {4, 0, 0}, {1, 1, 1}, false);
    zone.get<BoxCollider>()->trigger = true;
    Entity& wall = box(world, "Wall", {6, 0, 0}, {1, 1, 1}, false);
    wall.add<Layer>().layer = "Walls";
    const auto first = [&](const QueryFilter& filter) { const auto hit = raycast(world, {}, {1, 0, 0}, 20.0f, filter); return hit ? hit->entity : nullptr; };
    CNA_STUDIO_EXPECT(first({}) == &pane);
    CNA_STUDIO_EXPECT(first({nullptr, {"Walls"}, {}, false}) == &wall);
    CNA_STUDIO_EXPECT(first({nullptr, {"Water"}, {}, false}) == nullptr);
    CNA_STUDIO_EXPECT(first({nullptr, {}, "Shots", false}) == &wall);
    CNA_STUDIO_EXPECT(first({nullptr, {}, "Shots", true}) == &zone);
    CNA_STUDIO_EXPECT(first({&pane, {}, {}, false}) == &wall);

    const auto round = [&](float x, float radius, const QueryFilter& filter) {
        std::string names;
        for (const Entity* entity : overlapSphere(world, {x, 0, 0}, radius, filter)) { names += entity->name() + " "; }
        return names;
    };
    CNA_STUDIO_EXPECT_EQ(round(4.0f, 1.6f, {}), std::string{"Pane Wall "});
    CNA_STUDIO_EXPECT_EQ(round(4.0f, 1.4f, {}), std::string{});
    CNA_STUDIO_EXPECT_EQ(round(4.0f, 1.6f, {nullptr, {}, "Shots", true}), std::string{"Zone Wall "});
}

CNA_STUDIO_TEST(AWallThatMovesPushesACharacterAndASmoothOneIsShownBetweenSteps)
{
    World world{types()};
    box(world, "Floor", {0, -0.5f, 0}, {40, 1, 40}, false);
    Entity& press = box(world, "Press", {-2, 1, 0}, {1, 2, 4}, false);
    press.add<Listener>().each = [](Listener& self) { self.transform().position.x += 1.0f * kStep; };
    Entity& entity = figure(world, {0, 0.9f, 0});
    run(world, 3.0f);  // The press's side is at 1.5 by now.
    CNA_STUDIO_EXPECT(near(entity.transform().position.x, 1.8f, 0.05f) && near(entity.transform().position.y, 0.9f, 0.03f));

    Entity& quick = figure(world, {0, 0.9f, 5});
    quick.get<Character>()->smooth = true;
    quick.get<Character>()->walk = {3, 0, 0};
    run(world, 0.5f);
    const float from = quick.transform().position.x;
    float last = from;
    bool even = true;
    for (int i = 0; i < 40; ++i)  // 240 pictures a second.
    {
        world.advance(kStep / 4);
        const float gone = quick.transform().position.x - last;
        even = even && near(gone, 3.0f * kStep / 4, 0.002f);
        last = quick.transform().position.x;
    }
    CNA_STUDIO_EXPECT(even && near(last - from, 0.5f, 0.02f));
}

namespace
{
    /** @brief A car that looks to -Z, with its wheels on the ground when it stands at a height of 0.8. */
    Entity& car(World& world, Vector3 at)
    {
        Entity& chassis = box(world, "Car", at, {1.6f, 0.5f, 3.6f}, true);
        chassis.get<RigidBody>()->mass = 1200.0f;
        Vehicle& vehicle = chassis.add<Vehicle>();
        vehicle.centerOfMass = {0, -0.3f, 0};
        for (const auto& [name, x, z] : {std::tuple{"FrontLeft", -0.8f, -1.3f}, {"FrontRight", 0.8f, -1.3f}, {"BackLeft", -0.8f, 1.1f}, {"BackRight", 0.8f, 1.1f}})
        {
            Entity& entity = world.createEntity(name, &chassis);
            entity.transform().position = {x, -0.45f, z};
            // A cylinder on its side, which stands along Y as it is made.
            entity.transform().rotation = CNA::Studio::quaternionFromZRotation(1.5707963f);
            entity.transform().scale = {0.7f, 0.2f, 0.7f};
            Wheel& wheel = entity.add<Wheel>();
            wheel.radius = 0.5f;
            wheel.width = 1.0f;
            wheel.steer = z < 0.0f ? 30.0f : 0.0f;
            wheel.handBrake = z > 0.0f;
        }
        return chassis;
    }
    Entity& road(World& world)
    {
        Entity& ground = box(world, "Road", {0, -0.5f, 0}, {2000, 1, 2000}, false);
        ground.get<BoxCollider>()->friction = 1.0f;
        return ground;
    }
    float heading(const Entity& entity) { const Vector3 to = entity.transform().forward(); return std::atan2(to.x, -to.z) * 57.29578f; }
}

CNA_STUDIO_TEST(AVehicleStandsAsItWasPutAndRolls)
{
    told.clear();
    World world{types()};
    road(world);
    Entity& entity = car(world, {0, 0.8f, 0});
    entity.add<Listener>();
    Vehicle& vehicle = *entity.get<Vehicle>();
    Entity& front = *world.find("FrontLeft");
    CNA_STUDIO_EXPECT(near(front.get<Wheel>()->size().radius, 0.35f, 0.001f) && near(front.get<Wheel>()->size().width, 0.2f, 0.001f));
    run(world, 3.0f);
    // The wheels are not in the middle, and yet it stands level, and still.
    CNA_STUDIO_EXPECT(near(entity.transform().position.y, 0.8f, 0.01f) && near(entity.transform().position.z, 0.0f, 0.02f) && entity.transform().up().y > 0.9999f);
    CNA_STUDIO_EXPECT(near(front.transform().position.y, -0.45f, 0.01f) && near(front.transform().position.x, -0.8f, 0.001f));
    CNA_STUDIO_EXPECT(front.get<Wheel>()->onGround() && near(front.get<Wheel>()->groundPoint().y, 0.0f, 0.02f) && entity.get<RigidBody>()->onGround());
    CNA_STUDIO_EXPECT(vehicle.gear() == 0 && near(vehicle.speed(), 0.0f));
    CNA_STUDIO_EXPECT_EQ(news(), std::string{"Car+Road"});

    vehicle.throttle = 1.0f;
    const Quaternion before = front.transform().rotation;
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(vehicle.speed() > 5.0f && vehicle.speed() < 9.0f && vehicle.gear() >= 1 && vehicle.engine() > 0.1f);
    CNA_STUDIO_EXPECT(near(vehicle.speed(), -entity.get<RigidBody>()->velocity.z, 0.05f) && entity.transform().position.z < -2.0f);
    CNA_STUDIO_EXPECT(!(front.transform().rotation == before) && near(std::fabs(rotate(front.transform().rotation, {0, 1, 0}).x), 1.0f, 0.001f));

    vehicle.throttle = 0.0f;
    vehicle.brake = 1.0f;
    const float speed = vehicle.speed(), from = entity.transform().position.z;
    run(world, 3.0f);
    const float way = from - entity.transform().position.z;
    CNA_STUDIO_EXPECT(near(vehicle.speed(), 0.0f, 0.02f) && near(way, speed * speed / 20.0f, 0.15f * speed));
}

CNA_STUDIO_TEST(AVehicleReachesItsTopSpeedAndGoesBackwards)
{
    World world{types()};
    road(world);
    Entity& entity = car(world, {0, 0.8f, 0});
    Vehicle& vehicle = *entity.get<Vehicle>();
    vehicle.topSpeed = 15.0f;
    vehicle.throttle = 1.0f;
    run(world, 15.0f);
    CNA_STUDIO_EXPECT(near(vehicle.speed(), 15.0f, 0.8f) && vehicle.gear() == 5);
    CNA_STUDIO_EXPECT(near(heading(entity), 0.0f, 0.5f) && near(entity.transform().position.x, 0.0f, 0.5f));
    // It brakes first.
    vehicle.throttle = -1.0f;
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(vehicle.speed() > 2.0f && vehicle.speed() < 9.0f);
    run(world, 8.0f);
    CNA_STUDIO_EXPECT(vehicle.speed() < -2.5f && vehicle.speed() > -5.0f && vehicle.gear() == -1);
}

/** @brief With `manual` the gear is the driver's: none and it stands, the pedal down and it stands, reverse and it goes backwards. */
CNA_STUDIO_TEST(AVehicleWhoseDriverChangesGearsGoesAsTheGearSays)
{
    World world{types()};
    road(world);
    Entity& entity = car(world, {0, 0.8f, 0});
    Vehicle& vehicle = *entity.get<Vehicle>();
    vehicle.manual = true;
    vehicle.shift = 0;
    vehicle.throttle = 1.0f;
    run(world, 2.0f);
    // Gas in no gear: the engine turns, the car does not go.
    CNA_STUDIO_EXPECT(near(vehicle.speed(), 0.0f, 0.1f) && vehicle.gear() == 0 && vehicle.engine() > 0.3f);
    vehicle.shift = 1;
    vehicle.clutch = 1.0f;
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(near(vehicle.speed(), 0.0f, 0.1f));
    vehicle.clutch = 0.0f;
    run(world, 3.0f);
    // In the first gear it goes, and it stays in it however fast the engine turns.
    CNA_STUDIO_EXPECT(vehicle.speed() > 4.0f && vehicle.gear() == 1);
    const float first = vehicle.speed();
    vehicle.shift = 3;
    run(world, 6.0f);
    CNA_STUDIO_EXPECT(vehicle.speed() > first + 3.0f && vehicle.gear() == 3);
    // Reverse, from standing: gas drives it backwards.
    vehicle.throttle = 0.0f;
    vehicle.brake = 1.0f;
    run(world, 6.0f);
    vehicle.brake = 0.0f;
    vehicle.shift = -1;
    vehicle.throttle = 1.0f;
    run(world, 3.0f);
    CNA_STUDIO_EXPECT(vehicle.speed() < -1.0f && vehicle.gear() == -1);
}

CNA_STUDIO_TEST(AVehicleFarFromTheOriginDrivesAsOneNearIt)
{
    // Three kilometres out a place in the world is known to a quarter of a millimetre only. Where a collider below a
    // body is in that body must not be found from two such places: the body seemed to change shape every few steps,
    // was made anew with its wheels, and the vehicle braked by itself. A game with a large country showed it.
    float reached[2] = {};
    for (int far = 0; far < 2; ++far)
    {
        World world{types()};
        const Vector3 out = far != 0 ? Vector3{3100.0f, 0.0f, 2900.0f} : Vector3{};
        Entity& ground = box(world, "Road", out + Vector3{0, -0.5f, 0}, {2000, 1, 2000}, false);
        ground.get<BoxCollider>()->friction = 1.0f;
        Entity& entity = car(world, out + Vector3{0, 0.8f, 0});
        // A cabin, turned a little, on an entity of its own: what a car of a game has.
        Entity& cabin = world.createEntity("Cabin", &entity);
        cabin.transform().position = {0.013f, 0.47f, 0.211f};
        cabin.transform().rotation = CNA::Studio::quaternionFromZRotation(0.03f);
        cabin.add<BoxCollider>().size = {1.4f, 0.5f, 1.7f};
        Vehicle& vehicle = *entity.get<Vehicle>();
        vehicle.topSpeed = 30.0f;
        vehicle.throttle = 1.0f;
        vehicle.steering = 0.04f;  // Round a wide bend, so that it is turned every way there is.
        run(world, 12.0f);
        reached[far] = vehicle.speed();
        const Vector3 inside = cabin.transform().within(entity).position;
        CNA_STUDIO_EXPECT(near(inside.x, 0.013f, 1.0e-6f) && near(inside.y, 0.47f, 1.0e-6f) && near(inside.z, 0.211f, 1.0e-6f));
    }
    CNA_STUDIO_EXPECT(reached[0] > 15.0f);
    CNA_STUDIO_EXPECT(near(reached[1], reached[0], 0.6f));
}

CNA_STUDIO_TEST(AVehicleTurnsWhereItIsSteeredAndSlidesOnIce)
{
    World world{types()};
    Entity& ground = road(world);
    Entity& entity = car(world, {0, 0.8f, 0});
    Vehicle& vehicle = *entity.get<Vehicle>();
    vehicle.throttle = 0.4f;
    vehicle.steering = 1.0f;
    run(world, 1.5f);
    CNA_STUDIO_EXPECT(heading(entity) > 15.0f && entity.transform().position.x > 0.2f);
    // Seen from above, the front wheels are turned and the back ones are not.
    const auto turned = [&](const char* name) { const Vector3 axle = rotate(world.find(name)->transform().rotation, {0, 1, 0}); return std::atan2(axle.z, axle.x) * 57.29578f; };
    CNA_STUDIO_EXPECT(near(std::fabs(std::remainder(turned("FrontLeft"), 180.0f)), 30.0f, 1.0f) && near(std::fabs(std::remainder(turned("BackLeft"), 180.0f)), 0.0f, 1.0f));

    Entity& other = car(world, {50, 0.8f, 0});
    Vehicle& skater = *other.get<Vehicle>();
    run(world, 0.5f);
    ground.get<BoxCollider>()->friction = 0.0f;
    skater.throttle = 1.0f;
    run(world, 1.0f);
    CNA_STUDIO_EXPECT(near(skater.speed(), 0.0f, 0.1f) && world.entities().size() == 11);
    float slides = 0.0f;
    world.each<Wheel>([&](const Wheel& wheel) { if (wheel.entity().parent() == &other) { slides = std::max(slides, wheel.sliding()); } });
    CNA_STUDIO_EXPECT(slides > 3.0f);
}

CNA_STUDIO_TEST(TheHandBrakeHoldsAVehicleOnASlope)
{
    World world{types()};
    Entity& slope = box(world, "Slope", {}, {40, 1, 400}, false);
    slope.transform().rotation = axisAngle({1, 0, 0}, 0.2f);  // Up to where the car looks.
    slope.get<BoxCollider>()->friction = 1.0f;
    Entity& entity = car(world, rotate(slope.transform().rotation, {0, 1.3f, 0}));
    entity.transform().rotation = slope.transform().rotation;
    entity.get<Vehicle>()->handBrake = 1.0f;
    const Vector3 at = entity.transform().position;
    run(world, 3.0f);
    CNA_STUDIO_EXPECT(length(entity.transform().position - at) < 0.15f);
    entity.get<Vehicle>()->handBrake = 0.0f;
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(length(entity.transform().position - at) > 2.0f && entity.get<Vehicle>()->speed() < -2.0f);
}

CNA_STUDIO_TEST(WheelsMeetWhatTheirVehicleMeets)
{
    World world{types()};
    world.setLayersCollide("Ghosts", "Cars", false);
    road(world);
    Entity& entity = car(world, {0, 0.8f, 0});
    entity.add<Layer>().layer = "Cars";
    // What turns with a wheel is no part of the body.
    Entity& hub = world.createEntity("Hub", world.find("FrontLeft"));
    hub.add<BoxCollider>().size = {3, 3, 3};
    Entity& ghost = box(world, "Ghost", {0, 0.1f, -4}, {4, 0.2f, 1}, false);
    ghost.add<Layer>().layer = "Ghosts";
    box(world, "Zone", {0, 0.1f, -8}, {4, 0.2f, 1}, false).get<BoxCollider>()->trigger = true;
    Entity& bump = box(world, "Bump", {0, 0.05f, -20}, {4, 0.1f, 1}, false);
    float highest = 0.0f, lifted = -1.0f;
    entity.add<Listener>().each = [&](Listener& self) {
        const float ahead = self.transform().position.z;
        if (ahead > -15.0f) { highest = std::max(highest, std::fabs(self.transform().position.y - 0.8f)); }
        lifted = std::max(lifted, world.find("FrontLeft")->transform().position.y);
    };
    entity.get<Vehicle>()->throttle = 0.5f;
    run(world, 5.0f);
    CNA_STUDIO_EXPECT(entity.transform().position.z < bump.transform().position.z - 3.0f && highest < 0.06f);
    CNA_STUDIO_EXPECT(lifted > -0.42f);  // The spring gave way.
}

CNA_STUDIO_TEST(AVehicleCanRollOverUnlessItMayNot)
{
    for (const float lean : {180.0f, 30.0f})
    {
        World world{types()};
        road(world);
        Entity& entity = car(world, {0, 1.0f, 0});
        entity.get<Vehicle>()->steepestLean = lean;
        entity.get<RigidBody>()->angularVelocity = {0, 0, 7.0f};
        entity.get<RigidBody>()->velocity = {0, 6.0f, 0};
        float worst = 1.0f;
        entity.add<Listener>().each = [&](Listener& self) { worst = std::min(worst, self.transform().up().y); };
        run(world, 4.0f);
        CNA_STUDIO_EXPECT(lean > 90.0f ? worst < -0.5f : worst > 0.8f && entity.transform().up().y > 0.99f);
    }
}

CNA_STUDIO_TEST(WhatChangesAboutAVehicleCountsAtOnceAndASmoothOneIsShownBetweenSteps)
{
    World world{types()};
    road(world);
    Entity& entity = car(world, {0, 0.8f, 0});
    Vehicle& vehicle = *entity.get<Vehicle>();
    vehicle.throttle = 1.0f;
    run(world, 2.0f);
    const float speed = vehicle.speed();
    const int gear = vehicle.gear();
    world.each<Wheel>([](Wheel& wheel) { wheel.spring = 3.0f; });
    run(world, kStep);
    CNA_STUDIO_EXPECT(near(vehicle.speed(), speed, 0.3f) && vehicle.gear() == gear);

    entity.get<RigidBody>()->smooth = true;
    vehicle.throttle = 0.0f;
    run(world, 0.5f);
    Entity& wheel = *world.find("BackLeft");
    float last = entity.transform().position.z;
    Quaternion faced = wheel.transform().rotation;
    bool even = true;
    for (int i = 0; i < 20; ++i)  // 240 pictures a second.
    {
        world.advance(kStep / 4);
        const float gone = last - entity.transform().position.z;
        const Quaternion& now = wheel.transform().rotation;
        const float turned = 2.0f * std::acos(std::min(1.0f, std::fabs(now.x * faced.x + now.y * faced.y + now.z * faced.z + now.w * faced.w)));
        even = even && gone > 0.0f && near(turned, gone / 0.35f, 0.02f);
        last = entity.transform().position.z;
        faced = now;
    }
    CNA_STUDIO_EXPECT(even);

    // Without a wheel it lies on its side of the road; a vehicle that is no more is a box.
    entity.remove(vehicle);
    run(world, 3.0f);
    CNA_STUDIO_EXPECT(near(entity.transform().position.y, 0.25f, 0.03f));
}

CNA_STUDIO_TEST(AVehicleInAFlatWorldDrivesToTheRight)
{
    World world{types(), CNA::Studio::SceneCoordinates::YDown};
    box(world, "Road", {0, 116, 0}, {40000, 32, 1}, false).get<BoxCollider>()->friction = 1.0f;
    Entity& entity = box(world, "Cart", {0, 70, 5}, {120, 20, 1}, true);
    entity.get<RigidBody>()->mass = 5.0f;
    Vehicle& vehicle = entity.add<Vehicle>();
    vehicle.topSpeed = 600.0f;
    vehicle.acceleration = 200.0f;
    vehicle.braking = 300.0f;
    vehicle.centerOfMass = {0, 10, 0};
    for (const float x : {-40.0f, 40.0f})
    {
        Entity& wheel = world.createEntity(x < 0.0f ? "Back" : "Front", &entity);
        wheel.transform().position = {x, 14, 0};
        Wheel& its = wheel.add<Wheel>();
        its.radius = 16;
        its.travel = 6;
    }
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(near(entity.transform().position.y, 70.0f, 0.5f) && near(entity.transform().position.x, 0.0f, 1.0f) && near(entity.transform().position.z, 5.0f, 0.001f));
    vehicle.throttle = 1.0f;
    run(world, 1.5f);
    CNA_STUDIO_EXPECT(vehicle.speed() > 120.0f && vehicle.speed() < 320.0f && entity.transform().position.x > 80.0f);
    CNA_STUDIO_EXPECT(near(world.find("Front")->transform().position.x, 40.0f, 0.5f) && near(world.find("Front")->transform().position.y, 14.0f, 6.0f));
    const float angle = CNA::Studio::zRotationOf(world.find("Front")->transform().rotation);
    world.advance(kStep);
    const float turned = std::remainder(CNA::Studio::zRotationOf(world.find("Front")->transform().rotation) - angle, 6.2831853f);
    CNA_STUDIO_EXPECT(near(turned, vehicle.speed() * kStep / 16.0f, 0.05f));  // Clockwise as one sees it: to the right.
    CNA_STUDIO_EXPECT(near(entity.transform().position.z, 5.0f, 0.001f));
}

CNA_STUDIO_TEST(AWheelWithoutAVehicleSaysSoOnce)
{
    World world{types()};
    std::vector<std::string> said;
    world.setLogSink([&](LogLevel, const std::string& text) { said.push_back(text); });
    road(world);
    box(world, "Crate", {5, 2, 0}, {1, 1, 1}, true);
    world.createEntity("Loose").add<Wheel>();
    Entity& hull = world.createEntity("Hull");
    hull.add<Vehicle>();
    world.createEntity("Its", &hull).add<Wheel>();
    run(world, 0.5f);
    CNA_STUDIO_EXPECT(said.size() == 2 && said[0].find("Hull") != std::string::npos && said[1].find("Loose") != std::string::npos);
}

CNA_STUDIO_TEST(TilesHoldThingsUpInASpaceToo)
{
    World world{types()};
    Entity& level = world.createEntity("Level");
    level.transform().position = {0, 4, 0};
    level.transform().scale = {1.0f / 32, 1.0f / 32, 1.0f / 32};  // A tile is a metre.
    Tilemap& map = level.add<Tilemap>();
    map.columns = 10;
    map.rows = 4;
    map.tiles.assign(40, -1);
    for (std::size_t column = 0; column < 10; ++column) { map.tiles[30 + column] = 1; }
    map.tiles[9] = map.tiles[19] = map.tiles[29] = 1;  // A wall at the right end.
    level.add<TilemapCollider>();
    Entity& ball = world.createEntity("Ball");
    ball.transform().position = {2, 3, 0};
    ball.add<SphereCollider>().radius = 0.25f;
    RigidBody& body = ball.add<RigidBody>();
    run(world, 2.0f);
    CNA_STUDIO_EXPECT(near(ball.transform().position.y, 1.25f) && body.onGround());  // The floor is the fourth row down.
    body.velocity = {6, 0, 0};
    float furthest = 0.0f;
    for (int i = 0; i < 180; ++i) { world.advance(kStep); furthest = std::max(furthest, ball.transform().position.x); }
    CNA_STUDIO_EXPECT(near(furthest, 8.75f, 0.06f) && near(ball.transform().position.y, 1.25f));
    const std::optional<RayHit> wall = raycast(world, {5, 3.5f, 0}, {1, 0, 0}, 50.0f);
    CNA_STUDIO_EXPECT(wall && wall->entity == &level && near(wall->point.x, 9.0f));
}

CNA_STUDIO_TEST(ABodyThatHitsACharacterPushesItAsMuchAsItWeighs)
{
    struct Seen { float figure, rock, speed; };
    const auto hit = [](float speed, float mass) {
        World world{types()};
        box(world, "Floor", {0, -0.5f, 0}, {200, 1, 40}, false);
        Entity& entity = figure(world, {0, 0.9f, 0});
        Entity& rock = box(world, "Rock", {-3, 1.0f, 0}, {2, 2, 2}, true);
        rock.get<BoxCollider>()->friction = 0.0f;
        RigidBody& body = *rock.get<RigidBody>();
        body.mass = mass;
        body.freezeRotation = true;
        body.velocity = {speed, 0, 0};
        run(world, 1.0f);
        CNA_STUDIO_EXPECT(near(entity.transform().position.y, 0.9f) && entity.transform().position.x > rock.transform().position.x + 1.25f);
        return Seen{entity.transform().position.x, rock.transform().position.x, body.velocity.x};
    };
    const Seen light = hit(4.0f, 2.0f), equal = hit(4.0f, 70.0f), heavy = hit(4.0f, 2000.0f), fast = hit(25.0f, 2000.0f);
    CNA_STUDIO_EXPECT(light.figure < 0.15f && near(light.speed, 0.0f));
    CNA_STUDIO_EXPECT(equal.figure > 1.0f && equal.figure < heavy.figure && equal.speed < 2.0f);
    CNA_STUDIO_EXPECT(near(heavy.speed, 4.0f, 0.2f) && heavy.figure > 2.0f);
    CNA_STUDIO_EXPECT(near(fast.speed, 25.0f, 0.5f) && fast.figure > 20.0f);
}
