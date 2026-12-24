// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief The way to the next level. What was reached is saved here. */
class Gate final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Gate>& type);
    std::string next;

protected:
    void onCollisionEnter(const CNA::Gameplay::Collision& hit) override;

private:
    bool open_ = false;
};
