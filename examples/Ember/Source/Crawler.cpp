// SPDX-License-Identifier: MS-PL
#include "Crawler.hpp"

#include "Hero.hpp"

#include "CNA/Gameplay/Collision.hpp"
#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/World.hpp"

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Crawler, "Ember.Crawler")

void Crawler::describe(ComponentType<Crawler>& type)
{
    type.field("speed", &Crawler::speed).range(0.0f, 300.0f).tooltip("Pixels per second");
}

void Crawler::flatten()
{
    flat_ = 0.5f;
    entity().get<SpriteAnimation>()->frames = {2};
    entity().get<BoxCollider>()->setEnabled(false);
}

void Crawler::onUpdate(float elapsed)
{
    if (isFlat())
    {
        flat_ -= elapsed;
        if (!isFlat()) { world().destroy(entity()); }
        return;
    }
    const Vector3 here = transform().worldPosition();
    const Vector3 ahead{here.x + way_ * 16.0f, here.y, here.z};
    // The hero is no wall: it does not turn round before it has bitten.
    const auto before = raycast(world(), here, {way_, 0.0f, 0.0f}, 18.0f, &entity());
    const bool wall = before && before->entity->get<Hero>() == nullptr;
    const bool floor = raycast(world(), ahead, {0.0f, 1.0f, 0.0f}, 26.0f, &entity()).has_value();
    if (wall || !floor) { way_ = -way_; }
    else { transform().translate({way_ * speed * elapsed, 0.0f, 0.0f}); }
    entity().get<SpriteRenderer>()->flip = way_ > 0.0f ? SpriteFlip::Horizontal : SpriteFlip::None;
}
