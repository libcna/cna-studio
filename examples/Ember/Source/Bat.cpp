// SPDX-License-Identifier: MS-PL
#include "Bat.hpp"

#include "Hero.hpp"

#include "CNA/Gameplay/World.hpp"

#include <algorithm>

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Bat, "Ember.Bat")

void Bat::describe(ComponentType<Bat>& type)
{
    type.field("speed", &Bat::speed).range(0.0f, 400.0f).tooltip("Pixels per second");
    type.field("sight", &Bat::sight).range(0.0f, 1000.0f).tooltip("How near its home the hero has to be");
}

void Bat::onStart() { home_ = place_ = transform().position; }

void Bat::onUpdate(float elapsed)
{
    age_ += elapsed;
    Vector3 goal = home_;
    world().each<Hero>([&](Hero& hero) {
        const Vector3 at = hero.transform().worldPosition();
        if (!hero.isGone() && length(at - home_) < sight) { goal = at; }
    });
    const Vector3 way = goal - place_;
    if (length(way) > 2.0f) { place_ += normalize(way) * std::min(speed * elapsed, length(way)); }
    transform().position = place_ + Vector3{std::sin(age_ * 1.7f) * 14.0f, std::sin(age_ * 3.1f) * 8.0f, 0.0f};
}

void Bat::onCollisionEnter(const Collision& hit)
{
    if (Hero* hero = hit.other.get<Hero>()) { hero->hurt(); }
}
