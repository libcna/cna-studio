// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

class Ending final : public CNA::Gameplay::Behaviour
{
protected:
    void onStart() override;
    void onUpdate(float elapsed) override;
    void onUi(const CNA::Gameplay::UiEvent& event) override;

private:
    float shown_ = 0.0f;
};
