// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief A beetle that goes to and fro on what it stands on. A jump on its back is the end of it. */
class Crawler final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Crawler>& type);
    float speed = 45.0f;
    [[nodiscard]] bool isFlat() const { return flat_ > 0.0f; }
    void flatten();

protected:
    void onUpdate(float elapsed) override;

private:
    float way_ = -1.0f;
    float flat_ = 0.0f;
};
