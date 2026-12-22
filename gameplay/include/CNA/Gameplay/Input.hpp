// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file Input.hpp
 * @brief Named actions and axes over keyboard, mouse and gamepad.
 *
 * Behaviours ask for "Jump" or "MoveX"; which keys those are is data, stored in the project's
 * `Settings/Input.json`. Keys use the names of `Microsoft::Xna::Framework::Input::Keys` ("W",
 * "Left", "Space"). Mouse buttons are "MouseLeft", "MouseRight", "MouseMiddle"; gamepad buttons are
 * "PadA", "PadStart", ... and gamepad axes "PadLeftX", "PadLeftY", "PadRightX", "PadRightY".
 */

#include "CNA/Gameplay/Math.hpp"
#include "CNA/Studio/Core/Json.hpp"

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace CNA::Gameplay
{
    /** @brief What the devices report, gathered by the host once a frame. */
    struct InputSnapshot
    {
        std::set<std::string, std::less<>> down;  ///< Names of keys and buttons held.
        std::map<std::string, float, std::less<>> axes;
        Vector2 pointer;                           ///< In pixels of the game's surface.
        float wheel = 0.0f;                       ///< Notches since the last frame.
    };

    struct ActionBinding
    {
        std::string name;
        std::vector<std::string> buttons;
    };

    struct AxisBinding
    {
        std::string name;
        std::vector<std::string> negative;
        std::vector<std::string> positive;
        std::vector<std::string> axes;  ///< Gamepad axes added on top.
    };

    class InputMap
    {
    public:
        static constexpr int kFormatVersion = 1;
        std::vector<ActionBinding> actions;
        std::vector<AxisBinding> axes;

        /** @brief MoveX, MoveY (WASD, arrows, left stick), Jump and Fire. */
        [[nodiscard]] static InputMap defaults();
        [[nodiscard]] Studio::JsonValue toJson() const;
        /** @brief Returns why @p json is not an input map, or an empty string. */
        [[nodiscard]] std::string loadFromJson(const Studio::JsonValue& json);
    };

    class Input
    {
    public:
        [[nodiscard]] const InputMap& map() const { return map_; }
        void setMap(InputMap map) { map_ = std::move(map); }

        /** @brief -1 to 1. Zero for a name that is not bound; see `isBound`. */
        [[nodiscard]] float axis(std::string_view name) const;
        [[nodiscard]] bool isDown(std::string_view action) const;
        /** @brief Went down since the previous frame. */
        [[nodiscard]] bool wasPressed(std::string_view action) const;
        [[nodiscard]] bool wasReleased(std::string_view action) const;
        [[nodiscard]] bool isBound(std::string_view name) const;

        /** @brief A key or button by its own name, past the map. */
        [[nodiscard]] bool isKeyDown(std::string_view key) const { return current_.down.contains(key); }
        [[nodiscard]] Vector2 pointer() const { return current_.pointer; }
        [[nodiscard]] Vector2 pointerDelta() const { return current_.pointer - previous_.pointer; }
        [[nodiscard]] float wheel() const { return current_.wheel; }

        /** @brief Called by the host before each frame. */
        void update(InputSnapshot snapshot);

    private:
        [[nodiscard]] bool held(const InputSnapshot& state, std::string_view action) const;
        InputMap map_ = InputMap::defaults();
        InputSnapshot current_;
        InputSnapshot previous_;
    };
}
