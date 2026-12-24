// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief The first picture of the game. */
class Menu final : public CNA::Gameplay::Behaviour
{
protected:
    void onStart() override;
    void onUi(const CNA::Gameplay::UiEvent& event) override;

private:
    void showSettingsPanel(bool shown);
};
