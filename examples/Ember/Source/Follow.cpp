// SPDX-License-Identifier: MS-PL
#include "Follow.hpp"

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/World.hpp"

#include <algorithm>

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Follow, "Ember.Follow")

void Follow::describe(ComponentType<Follow>& type)
{
    type.field("target", &Follow::target);
    type.field("low", &Follow::low).tooltip("The left top corner of the level");
    type.field("high", &Follow::high).tooltip("Its right bottom corner");
    type.field("quickness", &Follow::quickness).range(0.5f, 50.0f);
}

void Follow::onLateUpdate(float elapsed)
{
    const Entity* followed = target.get();
    if (followed == nullptr) { return; }
    const Vector2 window = input().raw().surface;
    const float half = entity().get<Camera>()->orthographicSize * 0.5f;
    const float wide = half * (window.y > 0.0f ? window.x / window.y : 16.0f / 9.0f);
    const auto within = [](float value, float from, float to) { return from > to ? (from + to) * 0.5f : std::clamp(value, from, to); };
    const Vector3 at = followed->transform().worldPosition();
    const Vector3 goal{within(at.x, low.x + wide, high.x - wide), within(at.y, low.y + half, high.y - half), 0.0f};
    place_ = begun_ ? place_ + (goal - place_) * (1.0f - std::exp(-quickness * elapsed)) : goal;
    begun_ = true;

    age_ += elapsed;
    shaking_ = std::max(shaking_ - elapsed, 0.0f);
    const float much = world().settings().flag("shake", true) ? shaking_ * 20.0f : 0.0f;
    transform().position = place_ + Vector3{std::sin(age_ * 71.0f) * much, std::sin(age_ * 57.0f) * much, 0.0f};
}
