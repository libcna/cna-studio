#include "Thrower.hpp"

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/Input.hpp"
#include "CNA/Gameplay/World.hpp"

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Thrower, "Crates.Thrower")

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
    RigidBody& body = ball.add<RigidBody>();
    body.mass = mass;
    body.velocity = transform().forward() * speed + Vector3{0.0f, 2.0f, 0.0f};
}
