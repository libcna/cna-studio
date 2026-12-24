// SPDX-License-Identifier: MS-PL
#include "People.hpp"

#include "Explorer.hpp"
#include "Hud.hpp"
#include "Story.hpp"
#include "Usable.hpp"

#include "CNA/Gameplay/Components.hpp"

#include <algorithm>
#include <cmath>

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Keeper, "Beacon.Keeper")
CNA_GAMEPLAY_COMPONENT(Machine, "Beacon.Machine")

namespace
{
    void say(World& world, const char* who, std::vector<std::string> lines) { world.each<Hud>([&](Hud& hud) { hud.say(who, lines); }); }
}

void Keeper::onUpdate(float elapsed)
{
    if (entity().get<Usable>()->wasUsed()) { talk(); }
    if (!leaves_ && cellsFound(world()) == 3)
    {
        // Does not want to miss it: goes to the lighthouse, round the trees and the hut.
        leaves_ = true;
        if (const Entity* door = world().find("Lighthouse Door"))
        {
            const NavigationMap map{world(), {0.0f, 6.0f, 0.0f}, {80.0f, 16.0f, 80.0f}, 0.8f};
            walk_.begin(map.path(transform().worldPosition(), door->transform().worldPosition() + Vector3{4.0f, 0.0f, 2.2f}));
        }
    }
    Character& body = *entity().get<Character>();
    ModelAnimation& animation = *entity().get<ModelAnimation>();
    const Vector3 way = walk_.direction(entity(), 0.3f);
    body.walk = way * 1.9f;
    animation.clip = walk_.isWalking() ? "Walk" : "Idle";
    // Looks where it goes, or at who comes near.
    if (walk_.isWalking()) { heading_ += std::remainder(std::atan2(way.x, way.z) - heading_, 2.0f * kPi) * std::min(8.0f * elapsed, 1.0f); }
    else world().each<Explorer>([&](Explorer& explorer) {
        const Vector3 way = explorer.transform().worldPosition() - transform().worldPosition();
        const float wanted = std::hypot(way.x, way.z) < 7.0f ? std::atan2(way.x, way.z) : kPi / 2.0f;
        heading_ += std::remainder(wanted - heading_, 2.0f * kPi) * std::min(4.0f * elapsed, 1.0f);
    });
    transform().rotation = axisAngle({0, 1, 0}, heading_);
}

void Keeper::talk()
{
    Progress& story = world().progress();
    if (!story.flag("met"))
    {
        story.set("met", true);
        say(world(), "Keeper", {"Good that somebody comes! The storm has thrown the power cells out of the lamp.",
                                "One flew to the beach, where the tall rock stands. One rolled into the cave in the east.",
                                "The third I caught myself. But I hurry nowhere with these dry joints. Bring me my oil can, and it is yours.",
                                "I left it in the north-west, among the trees behind the hill."});
        return;
    }
    if (cellsFound(world()) == 3) { say(world(), "Keeper", {"You have all three! Up the lighthouse, before the ships come in."}); return; }
    if (story.flag("cell.keeper")) { say(world(), "Keeper", {"Mind the deep water in the cave. The raft always comes back, wait for it."}); return; }
    if (story.flag("can"))
    {
        story.set("cell.keeper", true);
        (void)story.save();
        world().each<Explorer>([](const Explorer& explorer) { explorer.playSound("Cell Sound"); });
        say(world(), "Keeper", {"Ah, that does good. Here, the power cell. Take care of it."});
        return;
    }
    say(world(), "Keeper", {"My oil can lies in the north-west, among the trees behind the hill."});
}

void Machine::onUpdate(float elapsed)
{
    if (lit_ >= 0.0f)
    {
        lit_ += elapsed;
        if (lit_ > 2.2f && lit_ - elapsed <= 2.2f) { world().loadScene("Scenes/End.cnascene", 1.2f); }
        return;
    }
    if (!entity().get<Usable>()->wasUsed()) { return; }
    const int found = cellsFound(world());
    if (found < 3)
    {
        say(world(), "Machine", {"Three sockets for power cells. You have " + (found == 0 ? std::string{"none"} : found == 1 ? "one" : "two") + "."});
        return;
    }
    lit_ = 0.0f;
    entity().get<Usable>()->prompt.clear();
    entity().get<AudioSource>()->play();
    Entity& light = world().createEntity("Lamp Light", &entity());
    light.transform().position = {0.0f, 1.6f, 0.0f};
    Light& shine = light.add<Light>();
    shine.kind = LightKind::Point;
    shine.color = {255, 236, 190, 255};
    shine.intensity = 3.5f;
    shine.range = 16.0f;
}
