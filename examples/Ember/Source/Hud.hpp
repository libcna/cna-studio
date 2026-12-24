// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief What lies over a level: hearts, sparks, the pause and the end of the last life. */
class Hud final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Hud>& type);
    std::string title;

protected:
    void onStart() override;
    void onUpdate(float elapsed) override;
    void onUi(const CNA::Gameplay::UiEvent& event) override;

private:
    void pause(bool paused);
    [[nodiscard]] CNA::Gameplay::Entity* part(const char* name) const;
    float shown_ = 0.0f;
    float over_ = 0.0f;
};
