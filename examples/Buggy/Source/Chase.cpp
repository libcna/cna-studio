#include "Chase.hpp"

#include "CNA/Gameplay/World.hpp"

#include <algorithm>
#include <cmath>

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Chase, "Buggy.Chase")

void Chase::describe(ComponentType<Chase>& type)
{
    type.field("target", &Chase::target);
    type.field("distance", &Chase::distance).range(1.0f, 30.0f);
    type.field("height", &Chase::height).range(0.0f, 20.0f);
    type.field("quickness", &Chase::quickness).range(0.1f, 20.0f).tooltip("How soon it is where it wants to be");
}

void Chase::onLateUpdate(float elapsed)
{
    const Entity* leader = target.get();
    if (leader == nullptr) { return; }
    const Vector3 at = leader->transform().worldPosition();
    Vector3 behind = leader->transform().forward() * -1.0f;
    behind.y = 0.0f;
    if (length(behind) < 0.1f) { return; }  // It stands on its nose.
    const Vector3 wanted = at + normalize(behind) * distance + Vector3{0, height, 0};
    transform().position = transform().position + (wanted - transform().position) * (1.0f - std::exp(-quickness * elapsed));

    const Vector3 look = at + Vector3{0, 0.8f, 0} - transform().position;
    const Quaternion turn = axisAngle({0, 1, 0}, std::atan2(-look.x, -look.z));
    transform().rotation = turn;
    transform().rotate({1, 0, 0}, std::atan2(look.y, std::hypot(look.x, look.z)));
}
