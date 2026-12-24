// SPDX-License-Identifier: MS-PL
#include "Hero.hpp"

#include "Crawler.hpp"
#include "Follow.hpp"

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/Input.hpp"
#include "CNA/Gameplay/World.hpp"

#include <algorithm>

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Hero, "Ember.Hero")

void Hero::describe(ComponentType<Hero>& type)
{
    type.field("speed", &Hero::speed).range(0.0f, 600.0f).tooltip("Pixels per second");
    type.field("jump", &Hero::jump).range(0.0f, 1200.0f).tooltip("Pixels per second, upwards");
}

void Hero::onStart() { spawn_ = transform().worldPosition(); }

void Hero::show(std::vector<int> frames, float speed)
{
    SpriteAnimation& animation = *entity().get<SpriteAnimation>();
    animation.framesPerSecond = speed;
    if (animation.frames != frames) { animation.frames = std::move(frames); animation.restart(); }
}

void Hero::sound(const char* name)
{
    for (Entity* child : entity().children()) { if (child->name() == name) { child->get<AudioSource>()->play(); } }
}

void Hero::onUpdate(float elapsed)
{
    if (elapsed <= 0.0f) { return; }  // The game stands still.
    Character& body = *entity().get<Character>();
    SpriteRenderer& sprite = *entity().get<SpriteRenderer>();
    if (gone_ > 0.0f)
    {
        body.walk = {};
        gone_ -= elapsed;
        if (gone_ > 0.0f || world().progress().integer("lives") <= 0) { return; }
        transform().setWorldPosition(spawn_);
        body.jump(0.0f);
        safe_ = 1.5f;
    }
    safe_ = std::max(safe_ - elapsed, 0.0f);
    if (transform().worldPosition().y > 1200.0f || hazards_ > 0) { hurt(); }
    if (isGone()) { return; }

    const float way = input().axis("MoveX");
    body.walk = Vector3{way, 0.0f, 0.0f} * speed;
    if (way != 0.0f) { sprite.flip = way < 0.0f ? SpriteFlip::Horizontal : SpriteFlip::None; }

    sinceGround_ = body.onGround() ? 0.0f : sinceGround_ + elapsed;
    sinceAsked_ = input().wasPressed("Jump") ? 0.0f : sinceAsked_ + elapsed;
    if (sinceAsked_ < 0.12f && sinceGround_ < 0.1f)
    {
        body.jump(jump);
        sound("Jump Sound");
        sinceAsked_ = sinceGround_ = 1.0f;
        rising_ = true;
    }
    // Let go early, it does not go as high.
    if (rising_ && !input().isDown("Jump") && body.velocity().y < -jump * 0.4f) { body.jump(jump * 0.4f); rising_ = false; }
    if (body.velocity().y > 0.0f) { rising_ = false; }

    sprite.tint.a = safe_ > 0.0f && static_cast<int>(safe_ * 12.0f) % 2 == 0 ? 90 : 255;
    if (!body.onGround()) { show({body.velocity().y < 0.0f ? 6 : 7}, 1.0f); }
    else if (way != 0.0f) { show({2, 3, 4, 5}, 12.0f); }
    else { show({0, 1}, 3.0f); }
}

void Hero::bounce()
{
    entity().get<Character>()->jump(jump * 0.65f);
    sound("Stomp Sound");
}

void Hero::hurt()
{
    if (safe_ > 0.0f || gone_ > 0.0f) { return; }
    Progress& progress = world().progress();
    progress.set("lives", progress.integer("lives") - 1);
    gone_ = 0.8f;
    sound("Hurt Sound");
    show({8}, 1.0f);
    entity().get<Character>()->jump(260.0f);
    for (Entity* child : entity().children()) { if (ParticleEmitter* sparks = child->get<ParticleEmitter>()) { sparks->emit(24); } }
    world().each<Follow>([](Follow& camera) { camera.shake(0.3f); });
}

void Hero::onCollisionExit(const Collision& hit)
{
    if (const Tags* tags = hit.other.get<Tags>(); tags != nullptr && tags->has("Hazard")) { hazards_ = std::max(hazards_ - 1, 0); }
}

void Hero::onCollisionEnter(const Collision& hit)
{
    if (const Tags* tags = hit.other.get<Tags>(); tags != nullptr && tags->has("Hazard")) { ++hazards_; return; }
    if (isGone()) { return; }
    if (Crawler* crawler = hit.other.get<Crawler>(); crawler != nullptr && !crawler->isFlat())
    {
        const bool above = entity().get<Character>()->velocity().y > 40.0f && transform().worldPosition().y < hit.other.transform().worldPosition().y - 4.0f;
        if (above) { crawler->flatten(); bounce(); }
        else { hurt(); }
    }
}
