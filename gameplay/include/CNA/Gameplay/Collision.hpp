// SPDX-License-Identifier: MS-PL
#pragma once

/** @file Collision.hpp @brief Which `BoxCollider`s touch. Detection only; nothing is pushed apart. */

#include "CNA/Gameplay/World.hpp"

namespace CNA::Gameplay
{
    /** @brief Pairs of entities whose boxes overlap, each pair once with the lower UUID first. */
    [[nodiscard]] std::set<std::pair<Uuid, Uuid>> overlappingEntities(const World& world);
}
