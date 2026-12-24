// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief Is gathered. */
class Spark final : public CNA::Gameplay::Behaviour
{
protected:
    void onCollisionEnter(const CNA::Gameplay::Collision& hit) override;
};
