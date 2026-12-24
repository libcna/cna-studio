// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/**
 * @file Story.hpp
 * @brief What has happened, and what is to be done next. Everything is in the saved game, so every scene can ask.
 */
#include "CNA/Gameplay/World.hpp"

#include <array>

inline constexpr std::array<const char*, 3> kCells{"shore", "cave", "keeper"};

inline int cellsFound(const CNA::Gameplay::World& world)
{
    int found = 0;
    for (const char* kind : kCells) { found += world.progress().flag(std::string{"cell."} + kind) ? 1 : 0; }
    return found;
}

inline std::string nextGoal(const CNA::Gameplay::World& world)
{
    const CNA::Gameplay::Progress& story = world.progress();
    if (!story.flag("met")) { return "Find out why the lighthouse is dark: talk to the keeper in the west"; }
    if (cellsFound(world) == 3) { return "Bring the power cells up to the lamp of the lighthouse"; }
    if (story.flag("can") && !story.flag("cell.keeper")) { return "Bring the keeper the oil can"; }
    return "Find the three power cells: at the beach, in the cave, and the keeper's own";
}

