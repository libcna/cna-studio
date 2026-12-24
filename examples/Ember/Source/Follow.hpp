// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief A camera that keeps the hero in the picture and the picture in the level. */
class Follow final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Follow>& type);
    CNA::Gameplay::EntityRef target;
    CNA::Gameplay::Vector2 low;
    CNA::Gameplay::Vector2 high{10000.0f, 10000.0f};
    float quickness = 6.0f;

    void shake(float seconds) { shaking_ = seconds; }

protected:
    void onLateUpdate(float elapsed) override;

private:
    CNA::Gameplay::Vector3 place_;
    bool begun_ = false;
    float shaking_ = 0.0f;
    float age_ = 0.0f;
};
