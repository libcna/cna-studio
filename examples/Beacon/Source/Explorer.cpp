// SPDX-License-Identifier: MS-PL
#include "Explorer.hpp"

#include "Hud.hpp"
#include "OrbitCamera.hpp"
#include "Usable.hpp"

#include "CNA/Gameplay/Collision.hpp"
#include "CNA/Gameplay/Components.hpp"

#include <algorithm>
#include <cmath>

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Explorer, "Beacon.Explorer")

void Explorer::describe(ComponentType<Explorer>& type)
{
    type.field("speed", &Explorer::speed).range(0.0f, 10.0f).tooltip("Metres per second");
    type.field("jump", &Explorer::jump).range(0.0f, 12.0f).tooltip("Metres per second, upwards");
}

void Explorer::onStart()
{
    // Where it came from says where it stands.
    if (const Entity* arrival = world().find(world().progress().text("arrival", "Begin")))
    {
        transform().setWorldPosition(arrival->transform().worldPosition());
        transform().rotation = arrival->transform().rotation;
    }
    const Vector3 ahead = rotate(transform().world().rotation, {0.0f, 0.0f, 1.0f});
    heading_ = std::atan2(ahead.x, ahead.z);
    safe_ = transform().worldPosition();
    world().each<OrbitCamera>([this](OrbitCamera& camera) { camera.lookAlong(heading_); });
}

Usable* Explorer::within() const
{
    const Entity* entity = world().find(near_);
    return entity != nullptr ? entity->get<Usable>() : nullptr;
}

void Explorer::playSound(const char* name) const
{
    for (Entity* child : entity().children()) { if (child->name() == name) { child->get<AudioSource>()->play(); } }
}

void Explorer::onUpdate(float elapsed)
{
    if (elapsed <= 0.0f) { return; }
    Character& body = *entity().get<Character>();
    ModelAnimation& animation = *entity().get<ModelAnimation>();
    const Vector3 at = transform().worldPosition();

    if (at.y < -0.9f)
    {
        playSound("Splash Sound");
        transform().setWorldPosition(safe_);
        body.jump(0.0f);
        return;
    }
    // Ground it has stood on for a while, that does not move, and that is not the edge of something.
    firm_ = body.onGround() && at.y > 0.02f - 0.1f ? firm_ + elapsed : 0.0f;
    if (firm_ > 0.4f)
    {
        const auto below = raycast(world(), at + Vector3{0.0f, 0.5f, 0.0f}, {0.0f, -1.0f, 0.0f}, 1.0f, &entity());
        if (below && below->entity->name() != "Raft" && below->entity->get<RigidBody>() == nullptr) { safe_ = at; }
        firm_ = 0.0f;
    }

    bool talking = false;
    world().each<Hud>([&](const Hud& hud) { talking = talking || hud.isTalking(); });

    near_ = {};
    float best = 1000.0f;
    world().each<Usable>([&](Usable& one) {
        const Vector3 there = one.transform().worldPosition();
        const float away = std::hypot(there.x - at.x, there.z - at.z);
        if (one.entity().isActive() && away < one.reach && away < best && std::fabs(there.y - at.y) < 2.2f && !one.prompt.empty()) { best = away; near_ = one.entity().handle(); }
    });
    if (talking) { near_ = {}; }
    if (Usable* usable = within(); usable != nullptr && input().wasPressed("Use")) { usable->use(); }

    // Forward is where the camera looks.
    float look = 0.0f;
    world().each<OrbitCamera>([&](const OrbitCamera& camera) { look = camera.heading(); });
    const Vector3 ahead{std::sin(look), 0.0f, std::cos(look)}, right{-ahead.z, 0.0f, ahead.x};
    Vector3 way = talking ? Vector3{} : ahead * input().axis("MoveY") + right * input().axis("MoveX");
    const float size = std::min(length(way), 1.0f);
    body.walk = size > 0.1f ? normalize(way) * (size * speed) : Vector3{};
    if (!talking && input().wasPressed("Jump") && body.onGround()) { body.jump(jump); playSound("Jump Sound"); }

    if (size > 0.1f)
    {
        const float wanted = std::atan2(way.x, way.z);
        heading_ += std::remainder(wanted - heading_, 2.0f * kPi) * std::min(10.0f * elapsed, 1.0f);
        transform().rotation = axisAngle({0, 1, 0}, heading_);
        animation.clip = "Walk";
        animation.speed = body.onGround() ? size * speed / 1.9f : 0.3f;
        if (body.onGround()) { walked_ += size * speed * elapsed; }
        if (walked_ > 1.05f) { walked_ = 0.0f; playSound("Step Sound"); }
        return;
    }
    animation.clip = "Idle";
    animation.speed = 1.0f;
}
