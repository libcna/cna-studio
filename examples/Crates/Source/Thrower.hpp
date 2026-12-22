#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief Fire throws a ball from here. MoveX walks along the crates. */
class Thrower final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Thrower>& type);

    float speed = 16.0f;
    float mass = 4.0f;

protected:
    void onUpdate(float elapsed) override;
};
