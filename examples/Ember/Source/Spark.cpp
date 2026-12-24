// SPDX-License-Identifier: MS-PL
#include "Spark.hpp"

#include "Hero.hpp"

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/World.hpp"

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Spark, "Ember.Spark")

void Spark::onCollisionEnter(const Collision& hit)
{
    if (hit.other.get<Hero>() == nullptr) { return; }
    Progress& progress = world().progress();
    progress.set("sparks", progress.integer("sparks") + 1);
    for (Entity* child : hit.other.children()) { if (child->name() == "Spark Sound") { child->get<AudioSource>()->play(); } }
    world().destroy(entity());
}
