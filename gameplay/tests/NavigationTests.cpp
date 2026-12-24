// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/Navigation.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <cmath>

using namespace CNA::Gameplay;

namespace
{
    constexpr float kStep = World::kDefaultFixedStep;
    std::shared_ptr<ComponentTypes> types() { return std::make_shared<ComponentTypes>(); }

    Entity& box(World& world, const char* name, Vector3 at, Vector3 size)
    {
        Entity& entity = world.createEntity(name);
        entity.transform().position = at;
        entity.add<BoxCollider>().size = size;
        return entity;
    }
    float lengthOf(Vector3 from, const std::vector<Vector3>& path)
    {
        float sum = 0.0f;
        for (const Vector3& corner : path) { sum += length(corner - from); from = corner; }
        return sum;
    }
}

CNA_STUDIO_TEST(AWayGoesRoundAWallAndNotThroughIt)
{
    World world{types(), CNA::Studio::SceneCoordinates::YUp};
    box(world, "Floor", {0, -0.5f, 0}, {20, 1, 20});
    box(world, "Wall", {0, 1, 0}, {10, 2, 0.5f});
    world.advance(kStep);
    const NavigationMap map{world, {0, 0, 0}, {20, 6, 20}, 0.4f};
    CNA_STUDIO_EXPECT(map.isFree({0, 0, 3}));
    CNA_STUDIO_EXPECT(!map.isFree({0, 0, 11}));
    // One could stand on the wall, but nothing leads up there.
    CNA_STUDIO_EXPECT(map.isFree({0, 2, 0}));
    CNA_STUDIO_EXPECT(map.path({0, 0, 3}, {0, 2, 0}).empty());
    const Vector3 from{0, 0, 3}, to{1, 0, -3};
    const std::vector<Vector3> path = map.path(from, to);
    CNA_STUDIO_EXPECT(path.size() >= 2);
    CNA_STUDIO_EXPECT(length(path.back() - to) < 0.001f);
    // Round the nearer end, at x = 5, and hardly farther than a string would go.
    CNA_STUDIO_EXPECT(std::ranges::any_of(path, [](const Vector3& corner) { return corner.x > 5.0f; }));
    CNA_STUDIO_EXPECT(lengthOf(from, path) < 14.5f);
    CNA_STUDIO_EXPECT(map.path(from, from).size() == 1);
    CNA_STUDIO_EXPECT((NavigationMap{}.path(from, to).empty()));
}

CNA_STUDIO_TEST(AWayGoesUpStairsButNotUpALedge)
{
    World world{types(), CNA::Studio::SceneCoordinates::YUp};
    box(world, "Floor", {0, -0.5f, 0}, {20, 1, 20});
    box(world, "Ledge", {5, 1, 0}, {4, 2, 4});
    world.advance(kStep);
    CNA_STUDIO_EXPECT((NavigationMap{world, {0, 1, 0}, {20, 8, 20}, 0.4f}.path({0, 0, 0}, {5, 2, 0}).empty()));
    for (int i = 0; i < 7; ++i) { box(world, "Stair", {-0.6f + 0.6f * static_cast<float>(i), 0.14f * static_cast<float>(i + 1), 0}, {0.6f, 0.28f * static_cast<float>(i + 1), 2}); }
    // A crate and somebody else stand in the way. They move, so the way goes on.
    box(world, "Crate", {-2, 0.5f, 0}, {1, 1, 1}).add<RigidBody>();
    world.advance(kStep);
    const std::vector<Vector3> path = NavigationMap{world, {0, 1, 0}, {20, 8, 20}, 0.4f}.path({-5, 0, 0}, {5, 2, 0});
    CNA_STUDIO_EXPECT(!path.empty());
    CNA_STUDIO_EXPECT(!path.empty() && std::fabs(path.back().y - 2.0f) < 0.01f);
}

CNA_STUDIO_TEST(ACharacterWalksItsWayToTheEnd)
{
    World world{types(), CNA::Studio::SceneCoordinates::YUp};
    box(world, "Floor", {0, -0.5f, 0}, {20, 1, 20});
    box(world, "Wall", {0, 1, 0}, {10, 2, 0.5f});
    Entity& figure = world.createEntity("Figure");
    figure.transform().position = {0, 0, 3};
    CapsuleCollider& body = figure.add<CapsuleCollider>();
    body.radius = 0.3f;
    body.height = 1.75f;
    body.center = {0, 0.875f, 0};
    Character& character = figure.add<Character>();
    world.advance(kStep);
    PathWalk walk;
    walk.begin(NavigationMap{world, {0, 0, 0}, {20, 6, 20}, 0.4f}.path(figure.transform().worldPosition(), {0, 0, -3}));
    int steps = 0;
    for (; walk.isWalking() && steps < 600; ++steps)
    {
        character.walk = walk.direction(figure) * 3.0f;
        world.advance(kStep);
    }
    CNA_STUDIO_EXPECT(steps < 330);
    CNA_STUDIO_EXPECT(length(figure.transform().worldPosition() - Vector3{0, 0, -3}) < 0.3f);
}

CNA_STUDIO_TEST(InAFlatSceneAWayLiesInThePicture)
{
    World world{types(), CNA::Studio::SceneCoordinates::YDown};
    box(world, "Wall", {100, 80, 0}, {16, 160, 1});
    world.advance(kStep);
    NavigationWalker walker;
    walker.radius = 10.0f;
    const NavigationMap map{world, {100, 100, 0}, {200, 200, 0}, 8.0f, walker};
    const std::vector<Vector3> path = map.path({40, 40, 0}, {160, 40, 0});
    CNA_STUDIO_EXPECT(path.size() >= 2);
    CNA_STUDIO_EXPECT(std::ranges::any_of(path, [](const Vector3& corner) { return corner.y > 168.0f; }));
    // Closed on that side as well, there is none, and who asks from inside the wall is led out of it.
    CNA_STUDIO_EXPECT(!map.isFree({100, 80, 0}));
    CNA_STUDIO_EXPECT(!map.path({100, 80, 0}, {160, 40, 0}).empty());
    box(world, "Rest", {100, 180, 0}, {16, 60, 1});
    world.advance(kStep);
    CNA_STUDIO_EXPECT((NavigationMap{world, {100, 100, 0}, {200, 200, 0}, 8.0f, walker}.path({40, 40, 0}, {160, 40, 0}).empty()));
}
