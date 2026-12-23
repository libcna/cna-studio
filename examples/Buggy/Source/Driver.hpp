#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief Drives the vehicle of its entity with the arrow keys or a gamepad, and lets sliding tyres smoke. */
class Driver final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Driver>& type);

    float steeringTime = 0.25f;

protected:
    void onUpdate(float elapsed) override;
};
