// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

class Menu final : public CNA::Gameplay::Behaviour
{
protected:
    void onStart() override;
    void onUi(const CNA::Gameplay::UiEvent& event) override;
};
