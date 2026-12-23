#include "Walker.hpp"

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/Input.hpp"

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Walker, "Walker.Walker")

void Walker::describe(ComponentType<Walker>& type)
{
    type.field("speed", &Walker::speed).range(0.0f, 5.0f).tooltip("Units per second");
    type.field("jump", &Walker::jump).range(0.0f, 10.0f).tooltip("Units per second, upwards");
    type.field("turning", &Walker::turning).tooltip("How fast it turns to where it goes");
}

void Walker::onUpdate(float elapsed)
{
    ModelAnimation* animation = entity().get<ModelAnimation>();
    Character* body = entity().get<Character>();
    if (animation == nullptr || body == nullptr) { return; }
    if (input().wasPressed("Jump") && body->onGround()) { body->jump(jump); }

    // The arm has its own way while the legs go on.
    if (input().wasPressed("Fire") && !animation->isPlayingOver("ArmRight")) { animation->playOver("ArmRight", "Wave"); }

    // It blinks by itself, as its animation has it. In the air the game has a say in its eyes.
    if (body->onGround()) { animation->releaseShape("Wide"); }
    else { animation->setShape("Wide", 1.0f); }

    const Vector3 way{input().axis("MoveX"), 0.0f, -input().axis("MoveY")};
    const float size = std::min(length(way), 1.0f);
    body->walk = {};
    if (size > 0.1f)
    {
        // The model looks along +Z. The shorter way round.
        const float wanted = std::atan2(way.x, way.z);
        const float apart = std::remainder(wanted - heading_, 2.0f * kPi);
        heading_ += apart * std::min(turning * elapsed, 1.0f);
        transform().rotation = axisAngle({0, 1, 0}, heading_);
        body->walk = normalize(way) * (size * speed);  // Stairs, slopes and walls are the Character's to see to.
        animation->clip = "Walk";
        animation->loop = true;
        // A step is as long as the legs reach, whatever the speed.
        animation->speed = size * speed / 1.6f;
        return;
    }
    animation->speed = 1.0f;
    animation->clip = "Idle";
}
