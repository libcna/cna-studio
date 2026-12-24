// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"
#include "CNA/Gameplay/Navigation.hpp"

/** @file People.hpp @brief Who and what the story hangs on: the keeper and the machine of the lamp. */
class Keeper final : public CNA::Gameplay::Behaviour
{
protected:
    void onUpdate(float elapsed) override;

private:
    void talk();
    float heading_ = 1.5707963f;
    bool leaves_ = false;  ///< For the lighthouse, once all the cells are found.
    CNA::Gameplay::PathWalk walk_;
};

class Machine final : public CNA::Gameplay::Behaviour
{
protected:
    void onUpdate(float elapsed) override;

private:
    float lit_ = -1.0f;
};
