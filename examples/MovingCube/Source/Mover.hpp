#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief Moves its entity over the ground with the MoveX and MoveY axes. */
class Mover final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Mover>& type);

    float speed = 3.0f;

protected:
    void onUpdate(float elapsed) override;
};
