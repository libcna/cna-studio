// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/SceneView.hpp"
#include "CNA/Gameplay/World.hpp"
#include "TestHarness.hpp"

#include <algorithm>

using namespace CNA::Gameplay;

namespace
{
    constexpr float kStep = 1.0f / 60.0f;
    void run(World& world, float seconds) { for (int i = 0; i < static_cast<int>(seconds / kStep + 0.5f); ++i) { world.advance(kStep); } }
    bool near(float a, float b, float by) { return std::fabs(a - b) <= by; }
}

CNA_STUDIO_TEST(ParticlesBeginAtTheirRateFlyUpAndEnd)
{
    for (const auto coordinates : {CNA::Studio::SceneCoordinates::YUp, CNA::Studio::SceneCoordinates::YDown})
    {
        World world{std::make_shared<ComponentTypes>(), coordinates};
        Entity& entity = world.createEntity("Smoke");
        entity.transform().position = {5, 0, 3};
        ParticleEmitter& smoke = entity.add<ParticleEmitter>();
        smoke.rate = 60.0f;
        smoke.lifetime = 1.0f;
        smoke.variation = 0.0f;
        smoke.angle = 0.0f;
        run(world, 0.5f);
        CNA_STUDIO_EXPECT(near(static_cast<float>(smoke.particles().size()), 30.0f, 1.0f));
        run(world, 2.0f);
        CNA_STUDIO_EXPECT(near(static_cast<float>(smoke.particles().size()), 60.0f, 1.0f));
        const float up = world.isYUp() ? 1.0f : -1.0f;
        float highest = 0.0f;
        for (const ParticleEmitter::Particle& particle : smoke.particles())
        {
            highest = std::max(highest, particle.position.y * up);
            CNA_STUDIO_EXPECT(near(particle.position.y * up, particle.age * 2.0f, 1e-3f) && near(particle.position.x, 5.0f, 1e-4f) && near(particle.position.z, 3.0f, 1e-4f));
        }
        CNA_STUDIO_EXPECT(highest > 1.9f && highest < 2.01f);
    }
}

CNA_STUDIO_TEST(ABurstEndsAndTakesItsEntityAlong)
{
    World world{std::make_shared<ComponentTypes>()};
    Entity& entity = world.createEntity("Hit");
    ParticleEmitter& hit = entity.add<ParticleEmitter>();
    hit.rate = 0.0f;
    hit.burst = 200;
    hit.maximum = 50;
    hit.duration = 0.1f;
    hit.lifetime = 0.5f;
    hit.angle = 180.0f;
    hit.gravityScale = 1.0f;
    hit.removeWhenDone = true;
    world.advance(kStep);
    CNA_STUDIO_EXPECT_EQ(hit.particles().size(), std::size_t{50});
    const auto below = std::ranges::count_if(hit.particles(), [](const auto& particle) { return particle.velocity.y < 0.0f; });
    CNA_STUDIO_EXPECT(below > 10 && below < 40);
    run(world, 0.7f);
    CNA_STUDIO_EXPECT(world.find("Hit") == nullptr);
}

CNA_STUDIO_TEST(ParticlesStayBehindOrFollow)
{
    for (const bool follow : {false, true})
    {
        World world{std::make_shared<ComponentTypes>()};
        Entity& entity = world.createEntity("Trail");
        ParticleEmitter& trail = entity.add<ParticleEmitter>();
        trail.speed = 0.0f;
        trail.followEntity = follow;
        trail.rate = 120.0f;
        trail.variation = 0.0f;
        for (int i = 0; i < 60; ++i) { entity.transform().position.x += 1.0f; world.advance(kStep); }
        std::vector<Vector3> corners;
        std::vector<Color> colors;
        ViewCamera camera;
        camera.view = lookAlong({0, 0, 10}, {0, 0, -1}, {0, 1, 0});
        addParticles(trail, camera, corners, colors);
        CNA_STUDIO_EXPECT_EQ(corners.size(), colors.size() * 4);
        const auto [low, high] = std::ranges::minmax(corners, {}, &Vector3::x);
        CNA_STUDIO_EXPECT(near(high.x, 60.0f, 1.0f));
        CNA_STUDIO_EXPECT(near(low.x, follow ? 60.0f : 1.0f, 1.0f));
        // Upright, and turned to the camera: the first corner is the top left one.
        CNA_STUDIO_EXPECT(corners[0].x < corners[1].x && corners[0].y > corners[3].y && corners[0].z == corners[2].z);
    }
}
