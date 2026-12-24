// SPDX-License-Identifier: MS-PL
#include "Things.hpp"

#include "Explorer.hpp"
#include "Usable.hpp"

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/World.hpp"

#include <algorithm>
#include <cmath>

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Cell, "Beacon.Cell")
CNA_GAMEPLAY_COMPONENT(Portal, "Beacon.Portal")
CNA_GAMEPLAY_COMPONENT(Lever, "Beacon.Lever")
CNA_GAMEPLAY_COMPONENT(Door, "Beacon.Door")
CNA_GAMEPLAY_COMPONENT(Platform, "Beacon.Platform")
CNA_GAMEPLAY_COMPONENT(OilCan, "Beacon.OilCan")
CNA_GAMEPLAY_COMPONENT(Flicker, "Beacon.Flicker")
CNA_GAMEPLAY_COMPONENT(Turn, "Beacon.Turn")
CNA_GAMEPLAY_COMPONENT(Drift, "Beacon.Drift")

namespace
{
    void hear(World& world, const char* sound) { world.each<Explorer>([&](const Explorer& explorer) { explorer.playSound(sound); }); }
}

void Cell::describe(ComponentType<Cell>& type) { type.field("kind", &Cell::kind).tooltip("Which of the three: shore, cave or keeper"); }

void Cell::onStart() { if (world().progress().flag("cell." + kind)) { world().destroy(entity()); } }

void Cell::onUpdate(float elapsed)
{
    age_ += elapsed;
    transform().rotation = axisAngle({0, 1, 0}, age_ * 1.4f);
    if (!entity().get<Usable>()->wasUsed()) { return; }
    world().progress().set("cell." + kind, true);
    (void)world().progress().save();
    hear(world(), "Cell Sound");
    world().destroy(entity());
}

void Portal::describe(ComponentType<Portal>& type)
{
    type.field("scene", &Portal::scene).tooltip("Such as Scenes/Cave.cnascene");
    type.field("arrival", &Portal::arrival).tooltip("The name of the entity there at which one arrives");
}

void Portal::onUpdate(float)
{
    if (!entity().get<Usable>()->wasUsed()) { return; }
    if (AudioSource* sound = entity().get<AudioSource>()) { sound->play(); }
    Progress& progress = world().progress();
    progress.set("arrival", arrival);
    progress.set("scene", scene);
    if (const std::string why = progress.save(); !why.empty()) { log("The game was not saved: " + why); }
    world().loadScene(scene, 0.5f);
}

void Lever::describe(ComponentType<Lever>& type) { type.field("flag", &Lever::flag).tooltip("Of the saved game; a Door with the same opens"); }

void Lever::onUpdate(float elapsed)
{
    Usable& usable = *entity().get<Usable>();
    if (usable.wasUsed())
    {
        world().progress().set(flag, true);
        entity().get<AudioSource>()->play();
    }
    const bool pulled = world().progress().flag(flag);
    if (pulled) { usable.prompt.clear(); }
    turned_ += std::clamp((pulled ? -45.0f : 45.0f) - turned_, -240.0f * elapsed, 240.0f * elapsed);
    for (Entity* child : entity().children()) { if (child->name() == "Arm") { child->transform().rotation = axisAngle({1, 0, 0}, turned_ * kPi / 180.0f); } }
}

void Door::describe(ComponentType<Door>& type)
{
    type.field("flag", &Door::flag);
    type.field("rise", &Door::rise).tooltip("How far it goes up");
}

void Door::onStart()
{
    shut_ = transform().position.y;
    // One that was opened before is open.
    if (world().progress().flag(flag)) { up_ = rise; transform().position.y = shut_ + rise; }
}

void Door::onFixedUpdate(float elapsed)
{
    if (!world().progress().flag(flag) || up_ >= rise) { return; }
    if (up_ == 0.0f) { entity().get<AudioSource>()->play(); }
    up_ = std::min(up_ + 2.0f * elapsed, rise);
    transform().position.y = shut_ + up_;
}

void Platform::describe(ComponentType<Platform>& type)
{
    type.field("by", &Platform::by).tooltip("How far, and where to");
    type.field("seconds", &Platform::seconds).range(0.1f, 60.0f).tooltip("One way");
    type.field("rest", &Platform::rest).range(0.0f, 60.0f).tooltip("Seconds at each end");
}

void Platform::onStart() { from_ = transform().position; }

void Platform::onFixedUpdate(float elapsed)
{
    age_ = std::fmod(age_ + elapsed, 2.0f * (seconds + rest));
    const float there = std::clamp((age_ - rest) / seconds, 0.0f, 1.0f), back = std::clamp((age_ - 2.0f * rest - seconds) / seconds, 0.0f, 1.0f);
    const float share = there - back;
    transform().position = from_ + by * (share * share * (3.0f - 2.0f * share));
}

void OilCan::onStart() { if (world().progress().flag("can")) { world().destroy(entity()); } }

void OilCan::onUpdate(float)
{
    if (!entity().get<Usable>()->wasUsed()) { return; }
    world().progress().set("can", true);
    hear(world(), "Cell Sound");
    world().destroy(entity());
}

void Flicker::onStart()
{
    bright_ = entity().get<Light>()->intensity;
    age_ = transform().position.x * 7.0f;  // Not all of them alike.
}

void Flicker::onUpdate(float elapsed)
{
    age_ += elapsed;
    entity().get<Light>()->intensity = bright_ * (0.92f + 0.08f * std::sin(age_ * 11.0f) * std::sin(age_ * 3.7f));
}

void Turn::describe(ComponentType<Turn>& type) { type.field("speed", &Turn::speed).tooltip("Degrees per second"); }
void Turn::onUpdate(float elapsed) { transform().rotation = combine(transform().rotation, axisAngle({0, 1, 0}, speed * elapsed * kPi / 180.0f)); }

void Drift::describe(ComponentType<Drift>& type)
{
    type.field("around", &Drift::around);
    type.field("distance", &Drift::distance);
    type.field("height", &Drift::height).tooltip("Over what it goes round");
}

void Drift::onUpdate(float)
{
    age_ += world().realElapsed();
    const float turn = std::sin(age_ * 0.05f) * 0.7f;
    transform().position = around + Vector3{std::sin(turn) * distance, height, std::cos(turn) * distance};
    transform().rotation = combine(axisAngle({1, 0, 0}, -std::atan2(height, distance)), axisAngle({0, 1, 0}, turn));
}
