// SPDX-License-Identifier: MS-PL
#include "OrbitCamera.hpp"

#include "CNA/Gameplay/Collision.hpp"
#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/World.hpp"

#include <algorithm>
#include <cmath>

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(OrbitCamera, "Beacon.OrbitCamera")

void OrbitCamera::describe(ComponentType<OrbitCamera>& type)
{
    type.field("target", &OrbitCamera::target);
    type.field("distance", &OrbitCamera::distance).range(1.0f, 20.0f);
    type.field("height", &OrbitCamera::height).range(0.0f, 5.0f).tooltip("Of what it looks at, over the feet of the target");
}

void OrbitCamera::onLateUpdate(float elapsed)
{
    const Entity* followed = target.get();
    if (followed == nullptr) { return; }
    if (elapsed > 0.0f)
    {
        const float quick = 0.4f + 1.6f * static_cast<float>(world().settings().number("look", 0.4));
        const Vector2 mouse = input().holdsPointer() ? input().pointerDelta() : Vector2{};
        heading_ -= (mouse.x * 0.0025f + input().axis("LookX") * 2.2f * elapsed) * quick;
        down_ = std::clamp(down_ + (mouse.y * 0.0025f - input().axis("LookY") * 1.6f * elapsed) * quick, -0.35f, 1.2f);
    }
    // It follows softly up and down, so that stairs do not shake the picture.
    const Vector3 wanted = followed->transform().worldPosition() + Vector3{0.0f, height, 0.0f};
    middle_ = begun_ ? Vector3{wanted.x, middle_.y + (wanted.y - middle_.y) * (1.0f - std::exp(-9.0f * elapsed)), wanted.z} : wanted;

    const Vector3 back{-std::sin(heading_) * std::cos(down_), std::sin(down_), -std::cos(heading_) * std::cos(down_)};
    // Not behind a wall. Nearer at once, away again slowly.
    const auto wall = raycast(world(), middle_, back, distance + 0.3f, followed);
    const float room = wall ? std::max(wall->distance - 0.3f, 0.6f) : distance;
    away_ = !begun_ || room < away_ ? room : away_ + (room - away_) * (1.0f - std::exp(-4.0f * elapsed));
    begun_ = true;
    transform().position = middle_ + back * away_;
    transform().rotation = combine(axisAngle({1, 0, 0}, -down_), axisAngle({0, 1, 0}, heading_ + kPi));
}
