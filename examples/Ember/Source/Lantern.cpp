// SPDX-License-Identifier: MS-PL
#include "Lantern.hpp"

#include "Hero.hpp"

#include "CNA/Gameplay/Components.hpp"

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Lantern, "Ember.Lantern")

void Lantern::onCollisionEnter(const Collision& hit)
{
    Hero* hero = hit.other.get<Hero>();
    if (hero == nullptr || lit_) { return; }
    lit_ = true;
    hero->rest(transform().worldPosition());
    entity().get<SpriteRenderer>()->sourceRectangle.x = 32;
    for (Entity* child : entity().children())
    {
        child->setEnabled(true);
        if (AudioSource* sound = child->get<AudioSource>()) { sound->play(); }
    }
}
