// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/World.hpp"
#include "TestHarness.hpp"

#include <chrono>

using namespace CNA::Gameplay;

namespace
{
    void work(double milliseconds)
    {
        const auto from = std::chrono::steady_clock::now();
        while (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count() < milliseconds) {}
    }

    class SlowToBegin final : public Behaviour
    {
        void onInitialize() override { work(20.0); }
    };

    class Spawner final : public Behaviour
    {
        void onUpdate(float) override
        {
            work(4.0);
            world().createEntity("Made").add<SlowToBegin>();
        }
    };
}

CNA_STUDIO_TEST(AProfileTellsWhatEachBehaviourTook)
{
    World world{std::make_shared<ComponentTypes>()};
    world.createEntity("Spawner").add<Spawner>();
    world.advance(0.02f);
    CNA_STUDIO_EXPECT(world.takeProfile().behaviours.empty());
    world.setProfiling(true);
    world.advance(0.02f);
    world.advance(0.02f);
    const World::Profile profile = world.takeProfile();
    CNA_STUDIO_EXPECT_EQ(profile.behaviours.size(), std::size_t{2});
    double spawner = 0.0, begun = 0.0;
    for (const auto& [type, cost] : profile.behaviours) { (type.find("Spawner") != std::string::npos ? spawner : begun) = cost.seconds; }
    // What it creates begins within its call, and is not its own cost.
    CNA_STUDIO_EXPECT(begun >= 0.040);
    CNA_STUDIO_EXPECT(spawner >= 0.008 && spawner < begun);
    CNA_STUDIO_EXPECT(profile.physics > 0.0 && profile.effects > 0.0);
    CNA_STUDIO_EXPECT(world.takeProfile().behaviours.empty());
}
