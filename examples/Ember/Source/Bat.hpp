// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief Sways where it hangs, and follows the hero for a while when it comes near. */
class Bat final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Bat>& type);
    float speed = 85.0f;
    float sight = 190.0f;

protected:
    void onStart() override;
    void onUpdate(float elapsed) override;
    void onCollisionEnter(const CNA::Gameplay::Collision& hit) override;

private:
    CNA::Gameplay::Vector3 home_;
    CNA::Gameplay::Vector3 place_;
    float age_ = 0.0f;
};
