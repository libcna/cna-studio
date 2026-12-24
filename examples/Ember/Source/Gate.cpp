// SPDX-License-Identifier: MS-PL
#include "Gate.hpp"

#include "Hero.hpp"

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/World.hpp"

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Gate, "Ember.Gate")

void Gate::describe(ComponentType<Gate>& type)
{
    type.field("next", &Gate::next).tooltip("The scene behind it, such as Scenes/Level2.cnascene");
}

void Gate::onCollisionEnter(const Collision& hit)
{
    const Hero* hero = hit.other.get<Hero>();
    if (hero == nullptr || hero->isGone() || open_) { return; }
    open_ = true;
    entity().get<SpriteRenderer>()->sourceRectangle.x = 48;
    for (Entity* child : entity().children()) { if (AudioSource* sound = child->get<AudioSource>()) { sound->play(); } }

    Progress& progress = world().progress();
    progress.set("scene", next);
    progress.set("sparksBefore", progress.integer("sparks"));
    if (const std::string why = progress.save(); !why.empty()) { log("The game was not saved: " + why); }
    world().loadScene(next, 0.5f);
}
