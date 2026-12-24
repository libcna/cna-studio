// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief Looks over the shoulder of what it follows; the mouse, the arrow keys or the right stick turn it. */
class OrbitCamera final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<OrbitCamera>& type);
    CNA::Gameplay::EntityRef target;
    float distance = 4.6f;
    float height = 1.55f;

    /** @brief Radians: 0 looks along +Z. */
    [[nodiscard]] float heading() const { return heading_; }
    void lookAlong(float heading) { heading_ = heading; begun_ = false; }

protected:
    void onLateUpdate(float elapsed) override;

private:
    float heading_ = 3.14159265f;
    float down_ = 0.22f;
    float away_ = 4.6f;
    bool begun_ = false;
    CNA::Gameplay::Vector3 middle_;
};
