#include "Driver.hpp"

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/Input.hpp"
#include "CNA/Gameplay/World.hpp"

#include <algorithm>
#include <cmath>

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Driver, "Buggy.Driver")

void Driver::describe(ComponentType<Driver>& type)
{
    type.field("steeringTime", &Driver::steeringTime).range(0.0f, 2.0f).tooltip("Seconds from straight ahead to as far as the wheels turn");
}

void Driver::onUpdate(float elapsed)
{
    Vehicle* car = entity().get<Vehicle>();
    RigidBody* body = entity().get<RigidBody>();
    if (car == nullptr || body == nullptr) { return; }
    car->throttle = input().axis("MoveY");
    car->handBrake = input().isDown("Jump") ? 1.0f : 0.0f;

    // A key is all or nothing, a steering wheel takes its time, and less of it is enough at speed.
    const float wanted = input().axis("MoveX") / (1.0f + std::fabs(car->speed()) * 0.06f);
    const float step = elapsed / std::max(steeringTime, 0.01f);
    car->steering += std::clamp(wanted - car->steering, -step, step);

    if (input().wasPressed("Fire"))
    {
        // Back on its wheels, looking where it looked.
        const Vector3 ahead = transform().forward();
        transform().position.y += 1.0f;
        transform().rotation = axisAngle({0, 1, 0}, std::atan2(-ahead.x, -ahead.z));
        body->velocity = body->angularVelocity = {};
    }

    world().each<Wheel>([&](Wheel& wheel) {
        ParticleEmitter* smoke = wheel.entity().get<ParticleEmitter>();
        if (smoke != nullptr && wheel.onGround() && wheel.sliding() > 2.5f) { smoke->emit(1); }
    });
}
