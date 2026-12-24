// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief The ember the player leads: walks, jumps, is hurt, comes back at the last lantern. */
class Hero final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Hero>& type);
    float speed = 190.0f;
    float jump = 610.0f;

    void hurt();
    void bounce();
    /** @brief Where it comes back to. */
    void rest(const CNA::Gameplay::Vector3& place) { spawn_ = place; }
    [[nodiscard]] bool isGone() const { return gone_ > 0.0f; }

protected:
    void onStart() override;
    void onUpdate(float elapsed) override;
    void onCollisionEnter(const CNA::Gameplay::Collision& hit) override;
    void onCollisionExit(const CNA::Gameplay::Collision& hit) override;

private:
    void show(std::vector<int> frames, float speed);
    void sound(const char* name);

    CNA::Gameplay::Vector3 spawn_;
    float sinceGround_ = 1.0f;  ///< Just off an edge it may still jump,
    float sinceAsked_ = 1.0f;   ///< and a jump asked for just before landing counts.
    float safe_ = 0.0f;         ///< Seconds in which nothing hurts.
    float gone_ = 0.0f;         ///< Seconds until it comes back.
    bool rising_ = false;
    int hazards_ = 0;           ///< How many it touches now: they still hurt when it is no longer safe.
};
