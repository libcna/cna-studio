// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

#include <string>
#include <vector>

/** @brief What lies over the game: the goal, the cells, what can be used, what somebody says, and the pause. */
class Hud final : public CNA::Gameplay::Behaviour
{
public:
    /** @brief Shows @p lines one after the other; the player goes on with the key that uses things. */
    void say(std::string who, std::vector<std::string> lines);
    [[nodiscard]] bool isTalking() const { return !lines_.empty() || quiet_ > 0.0f; }

protected:
    void onStart() override;
    void onUpdate(float elapsed) override;
    void onUi(const CNA::Gameplay::UiEvent& event) override;

private:
    void pause(bool paused);
    void showLine();
    void listenForKey();
    void showJumpKey();
    std::string who_;
    std::vector<std::string> lines_;
    float quiet_ = 0.0f;  ///< So that the key that ended a talk does not begin the next.
    bool listening_ = false;
    bool asked_ = false;  ///< In this frame, by a key that is not the answer.
};
