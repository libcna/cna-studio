#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief Walks where MoveX and MoveY point, waves when Fire is pressed, and otherwise stands about. */
class Walker final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Walker>& type);

    float speed = 1.6f;
    float turning = 8.0f;

protected:
    void onUpdate(float elapsed) override;

private:
    float heading_ = 0.0f;
};
