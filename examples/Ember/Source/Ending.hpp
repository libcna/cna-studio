// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief Tells what was gathered. The saved game is done with. */
class Ending final : public CNA::Gameplay::Behaviour
{
protected:
    void onStart() override;
    void onUpdate(float elapsed) override;

private:
    float shown_ = 0.0f;
};
