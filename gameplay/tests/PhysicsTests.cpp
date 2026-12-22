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
