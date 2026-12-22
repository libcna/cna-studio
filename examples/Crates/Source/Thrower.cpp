#include "Thrower.hpp"

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/Input.hpp"
#include "CNA/Gameplay/World.hpp"

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Thrower, "Crates.Thrower")

namespace
{
    /** @brief Where the ball hits something hard, dust flies. Added in code only, so it needs no registration. */
    class Dust final : public Behaviour
    {
    protected:
        void onCollisionEnter(const Collision& hit) override
        {
            if (length(entity().get<RigidBody>()->velocity) < 2.0f) { return; }
            Entity& cloud = world().createEntity("Dust");
            cloud.transform().position = hit.point;
            ParticleEmitter& dust = cloud.add<ParticleEmitter>();
            dust.rate = 0.0f;
            dust.burst = 40;
            dust.duration = 0.1f;
            dust.removeWhenDone = true;
            dust.lifetime = 0.7f;
            dust.speed = 3.5f;
            dust.angle = 180.0f;
            dust.drag = 3.0f;
            dust.startSize = 0.25f;
            dust.endSize = 0.6f;
            dust.startColor = {230, 200, 160, 200};
            dust.endColor = {200, 180, 150, 0};
        }
    };
}

void Thrower::describe(ComponentType<Thrower>& type)
{
    type.field("speed", &Thrower::speed).range(0.0f, 60.0f).tooltip("Units per second");
    type.field("mass", &Thrower::mass).range(0.1f, 50.0f).tooltip("Kilograms");
}

void Thrower::onUpdate(float elapsed)
{
    transform().translate({input().axis("MoveX") * 5.0f * elapsed, 0.0f, 0.0f});
    if (!input().wasPressed("Fire")) { return; }

    Entity& ball = world().createEntity("Ball");
    ball.transform().position = transform().worldPosition();
    ball.transform().scale = {0.7f, 0.7f, 0.7f};
    MeshRenderer& mesh = ball.add<MeshRenderer>();
    mesh.shape = PrimitiveShape::Sphere;
    mesh.color = {70, 120, 210, 255};
    ball.add<SphereCollider>();
    ball.add<Dust>();
    RigidBody& body = ball.add<RigidBody>();
    body.mass = mass;
    body.velocity = transform().forward() * speed + Vector3{0.0f, 2.0f, 0.0f};
}
