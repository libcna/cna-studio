// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

#include <utility>

/** @brief Something the explorer can do something with. Behaviours beside it ask whether it was used. */
class Usable final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Usable>& type);
    std::string prompt;
    float reach = 2.0f;

    void use() { used_ = true; }
    /** @brief Once for each time it was used. */
    [[nodiscard]] bool wasUsed() { return std::exchange(used_, false); }

private:
    bool used_ = false;
};
