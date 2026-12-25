// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file Input.hpp
 * @brief Named actions and axes over keyboard, mouse and gamepad.
 *
 * Behaviours ask for "Jump" or "MoveX"; which keys those are is data, stored in the project's
 * `Settings/Input.json`. Keys use the names of `Microsoft::Xna::Framework::Input::Keys` ("W",
 * "Left", "Space"). Mouse buttons are "MouseLeft", "MouseRight", "MouseMiddle"; gamepad buttons are
 * "PadA", "PadStart", ... and gamepad axes "PadLeftX", "PadLeftY", "PadRightX", "PadRightY", "PadLeftTrigger",
 * "PadRightTrigger". A trigger is a button of the same name as well, down when it is pulled a third of its way.
 */

#include "CNA/Gameplay/Math.hpp"
#include "CNA/Studio/Core/Json.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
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
        Vector2 surface;                          ///< Its size in pixels; zero when nobody knows.
        Vector2 moved;                            ///< Of the mouse since the last frame, while the game holds the pointer.
        std::string typed;                        ///< UTF-8 written since the last frame, while the game asks for text.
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
        std::vector<std::string> axes;  ///< Gamepad axes added on top; "-PadLeftTrigger" is taken away.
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
        [[nodiscard]] Vector2 pointerDelta() const { return hold_ ? current_.moved : current_.pointer - previous_.pointer; }
        /**
         * @brief Hides the pointer and keeps it in the window, for looking about with the mouse.
         *
         * `pointerDelta()` tells then how far the mouse moved, without an edge of the screen to stop it, and the
         * interface leaves the pointer alone. A paused session and a new scene let it go.
         */
        void holdPointer(bool hold) { hold_ = hold; }
        [[nodiscard]] bool holdsPointer() const { return hold_; }

        /** @brief Shakes the gamepad, 0 to 1 for the heavy and the light motor. A later call takes the place of this one. */
        void rumble(float heavy, float light, float seconds) { rumble_ = Rumble{std::clamp(heavy, 0.0f, 1.0f), std::clamp(light, 0.0f, 1.0f), std::max(seconds, 0.0f)}; }

        // -- keys the player chooses ------------------------------------------------------------
        /** @brief What does @p name now. An axis has two sides: "MoveX+" and "MoveX-". Empty for a name that is not bound. */
        [[nodiscard]] std::vector<std::string> keysOf(std::string_view name) const;
        /** @brief Until the scene changes; `World::rebind` also remembers it. @return False for a name that is not bound. */
        bool rebind(std::string_view name, std::vector<std::string> keys);
        /** @brief A key or button that went down in this frame, whoever took it. Empty when none did.
         *
         * For a menu that asks for a key: ask from the frame after the click on, or the key that clicked is the answer. */
        [[nodiscard]] std::string pressedKey() const;
        [[nodiscard]] float wheel() const { return current_.wheel; }
        /** @brief Whether the gamepad was used last, and not the keyboard or the mouse: for what the game says about its keys. */
        [[nodiscard]] bool byGamepad() const { return byGamepad_; }

        struct Rumble { float heavy = 0.0f, light = 0.0f, seconds = 0.0f; };
        /** @brief What `rumble` asked for since this was last asked. */
        [[nodiscard]] std::optional<Rumble> takeRumble() { return std::exchange(rumble_, std::nullopt); }

        /** @brief Called by the host before each frame. */
        void update(InputSnapshot snapshot);

        // -- what the interface takes for itself ------------------------------------------------
        /** @brief What the devices say, with what was swallowed. */
        [[nodiscard]] const InputSnapshot& raw() const { return raw_; }
        [[nodiscard]] const InputSnapshot& rawBefore() const { return rawBefore_; }
        /** @brief Hides a key or button from the game until it is let go. */
        void swallow(std::string_view name);
        /** @brief All that are down, but for the mouse's buttons. */
        void swallowKeys();
        /** @brief The sticks, for this frame. */
        void swallowAxes() { current_.axes.clear(); }

    private:
        [[nodiscard]] bool held(const InputSnapshot& state, std::string_view action) const;
        InputMap map_ = InputMap::defaults();
        InputSnapshot current_;
        InputSnapshot previous_;
        InputSnapshot raw_;
        InputSnapshot rawBefore_;
        std::set<std::string, std::less<>> swallowed_;
        std::optional<Rumble> rumble_;
        bool byGamepad_ = false;
        bool hold_ = false;
    };
}
