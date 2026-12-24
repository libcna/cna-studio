// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief The player: walks where the camera looks, jumps, uses what is near, comes back when it fell into the water. */
class Usable;

class Explorer final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Explorer>& type);
    float speed = 3.4f;
    float jump = 4.9f;

    /** @brief What it would use now, or null. */
    [[nodiscard]] Usable* within() const;
    void playSound(const char* name) const;

protected:
    void onStart() override;
    void onUpdate(float elapsed) override;

private:
    CNA::Gameplay::Vector3 safe_;
    CNA::Gameplay::EntityHandle near_;
    float heading_ = 0.0f;
    float walked_ = 0.0f;
    float firm_ = 0.0f;
};
