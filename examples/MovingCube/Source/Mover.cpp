#include "Mover.hpp"

#include "CNA/Gameplay/Input.hpp"

using namespace CNA::Gameplay;

CNA_GAMEPLAY_COMPONENT(Mover, "MovingCube.Mover")

void Mover::describe(ComponentType<Mover>& type)
{
    type.field("speed", &Mover::speed).range(0.0f, 20.0f).tooltip("Units per second");
}

void Mover::onUpdate(float elapsed)
{
    const Vector3 direction{input().axis("MoveX"), 0.0f, -input().axis("MoveY")};
    transform().translate(direction * (speed * elapsed));
}
