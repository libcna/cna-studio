// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief Is lit by the hero, who comes back here from then on. */
class Lantern final : public CNA::Gameplay::Behaviour
{
protected:
    void onCollisionEnter(const CNA::Gameplay::Collision& hit) override;

private:
    bool lit_ = false;
};
