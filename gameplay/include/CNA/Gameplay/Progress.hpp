// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file Progress.hpp
 * @brief Values that outlive a scene, and with `save` the game.
 *
 * A scene that is loaded begins with what is in its file. What the player has reached is kept here:
 * `world().progress()` for the points and the level, `world().settings()` for the volume and the keys. The settings
 * are read when the game begins and written by `settings().save()`; progress is read and written by slots.
 */

#include "CNA/Studio/Core/Json.hpp"

#include <filesystem>
#include <string>
#include <string_view>

namespace CNA::Gameplay
{
    /** @brief A directory of this user's for the game of that name. Empty when the system names none. */
    [[nodiscard]] std::filesystem::path saveDirectory(const std::string& game);

    class Progress
    {
    public:
        /** @param directory Where slots are. Empty: nothing can be saved, everything else works. */
        explicit Progress(std::filesystem::path directory = {}, std::string slot = "save")
            : directory_(std::move(directory)), slot_(std::move(slot)) {}

        [[nodiscard]] double number(std::string_view name, double otherwise = 0.0) const { return values_[name].asNumber(otherwise); }
        [[nodiscard]] int integer(std::string_view name, int otherwise = 0) const { return values_[name].asInt(otherwise); }
        [[nodiscard]] bool flag(std::string_view name, bool otherwise = false) const { return values_[name].asBoolean(otherwise); }
        [[nodiscard]] std::string text(std::string_view name, std::string otherwise = {}) const { return values_.contains(name) ? values_[name].asString() : otherwise; }
        /** @brief As it was set; null for a name nobody set. */
        [[nodiscard]] const Studio::JsonValue& value(std::string_view name) const { return values_[name]; }
        [[nodiscard]] bool has(std::string_view name) const { return values_.contains(name); }
        /** @brief A number, a flag, a text, or a list or an object of those. */
        void set(std::string name, Studio::JsonValue value) { values_.set(std::move(name), std::move(value)); }
        void remove(std::string_view name) { (void)values_.remove(name); }
        void clear() { values_ = Studio::JsonValue::makeObject(); }

        /**
         * @brief Writes all of it. What was saved before stays whole when this fails.
         * @param slot Letters, digits, '-' and '_'. The one it was made with when empty.
         * @return Why not, or an empty text.
         */
        [[nodiscard]] std::string save(const std::string& slot = {}) const;
        /** @brief Takes what was saved in place of what is here, which stays when this fails. @return Why not, or an empty text. */
        [[nodiscard]] std::string load(const std::string& slot = {});
        [[nodiscard]] bool isSaved(const std::string& slot = {}) const;
        void erase(const std::string& slot = {}) const;

    private:
        [[nodiscard]] std::string file(const std::string& slot) const;
        std::filesystem::path directory_;
        std::string slot_;
        Studio::JsonValue values_ = Studio::JsonValue::makeObject();
    };
}
