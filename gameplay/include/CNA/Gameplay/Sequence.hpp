// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file Sequence.hpp
 * @brief Things that happen one after another, written as lines: a cutscene, a tutorial, the course of a mission.
 *
 * A `Sequence` runs its script from the top, a line at a time; a line that takes time holds the others back.
 *
 *     # The gate opens, and somebody says so.
 *     camera GateCamera
 *     move Gate to GateOpen in 2
 *     say "Guard" "It is open." 2.5
 *     wait for inside
 *     scene Scenes/Yard.cnascene 0.5
 *
 * Words are separated by blanks; "one with blanks in it" is in quotes. An entity is named as in the Hierarchy.
 *
 * | Line | What it does |
 * |------|--------------|
 * | `wait SECONDS` | Nothing, for so long. |
 * | `wait for SIGNAL` | Nothing, until `Sequence::signal` or a `Trigger` says so. One that was said before counts. |
 * | `signal NAME` | Says it. |
 * | `enable ENTITY`, `disable ENTITY` | |
 * | `move ENTITY to OTHER [in SECONDS]` | To where the other is and as it is turned; softly at both ends. Holds the script. |
 * | `turn ENTITY to OTHER [in SECONDS]` | Only turns it to look as the other does. |
 * | `camera ENTITY` | Shows the picture of that camera from now on. |
 * | `play ENTITY CLIP [once]` | Its `ModelAnimation`. With `once` the script goes on when the clip is over. |
 * | `sound ENTITY`, `silence ENTITY` | Its `AudioSource`. |
 * | `text ENTITY "WORDS"` | Its `Text`. |
 * | `say "WHO" "WORDS" [SECONDS] [ENTITY]` | Shows the words in the `Text` of the entity named Subtitle for so long, 0.06 s a letter when no time is said, and plays the sound of the entity when one is named. |
 * | `fade out [SECONDS]`, `fade in [SECONDS]` | The picture goes dark, or comes back. |
 * | `scene PATH [FADE]` | Another scene. |
 * | `set NAME VALUE` | In `World::progress()`: a number, `true`, `false` or a text. |
 * | `if NAME [is VALUE] goto LABEL`, `unless NAME [is VALUE] goto LABEL` | |
 * | `label NAME`, `goto NAME` | |
 * | `speed TIMES` | `World::setTimeScale`. |
 * | `save` | `Progress::save`. |
 * | `stop` | Ends the script here. |
 *
 * Any other first word is looked for among the commands the game has added with `Sequence::addCommand`.
 */

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

#include <functional>
#include <set>

namespace CNA::Gameplay
{
    class Sequence final : public Behaviour
    {
    public:
        static void describe(ComponentType<Sequence>& type);
        std::string script;
        bool autoStart = true;  ///< Begins with the scene. Otherwise somebody calls `run`.

        /** @brief Begins at the top, or at a label. */
        void run(std::string_view label = {});
        void stop() { line_ = lines_.size(); busy_.reset(); }
        [[nodiscard]] bool isRunning() const { return running_ && line_ < lines_.size(); }
        /** @brief Leaves the line that holds the script, as a player does who has seen a scene before. */
        void skip() { skipped_ = true; }

        /**
         * @brief A line of the game's own: called each frame with the words after the first until it says true.
         *
         * `first` is true when the line begins. For all sequences of the world, until the world ends.
         */
        using Command = std::function<bool(Sequence& sequence, const std::vector<std::string>& words, bool first, float elapsed)>;
        static void addCommand(World& world, std::string name, Command command);
        /** @brief What `wait for` waits for. It stays said. */
        static void signal(World& world, const std::string& name);
        static void withdraw(World& world, const std::string& name);
        [[nodiscard]] static bool isSaid(const World& world, const std::string& name);
        /** @brief Lets go of what was said and added for a world that ends. The world sees to it. */
        static void forget(const World& world);

        /** @brief What is wrong with a script, line by line; nothing when it can be run. For Studio. */
        [[nodiscard]] static std::vector<std::string> check(std::string_view script);

    protected:
        void onStart() override;
        void onUpdate(float elapsed) override;

    private:
        /** What a line that takes time does each frame, and what it does when it is skipped, so that it ends where it would have. */
        struct Busy { std::function<bool(float)> go; std::function<void()> end = {}; };
        [[nodiscard]] bool begin(const std::vector<std::string>& words);
        void complain(const std::string& why) const;
        [[nodiscard]] Entity* named(const std::string& name) const;

        std::vector<std::vector<std::string>> lines_;
        std::size_t line_ = 0;
        bool running_ = false, skipped_ = false, read_ = false;
        std::optional<Busy> busy_;
    };

    /**
     * @brief Says a signal when something comes into the trigger collider beside it, and withdraws it when all have left.
     *
     * For `wait for` in a `Sequence`, and for behaviours that ask `Sequence::isSaid`.
     */
    class Trigger final : public Behaviour
    {
    public:
        static void describe(ComponentType<Trigger>& type);
        std::string signal;
        std::string tag;      ///< Only what has this tag counts; empty for everything.
        bool once = false;    ///< It stays said when they have left.

    protected:
        void onCollisionEnter(const Collision& collision) override;
        void onCollisionExit(const Collision& collision) override;

    private:
        int inside_ = 0;
    };
}
