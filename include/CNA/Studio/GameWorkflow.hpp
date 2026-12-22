#pragma once

/**
 * @file GameWorkflow.hpp
 * @brief Write a behaviour, build the game, play it: the cycle, without any user interface.
 *
 * The user's code only ever runs in the game's own process. Whatever it does -- fail to compile,
 * crash, hang -- arrives here as a state, a diagnostic or a line in the log.
 *
 * Nothing blocks. The owner calls @ref poll once a frame.
 *
 * SPDX-License-Identifier: MS-PL
 */

#include <optional>
#include <string>
#include <vector>

#include "CNA/Studio/Project/BuildDiagnostics.hpp"
#include "CNA/Studio/Project/BuildRunner.hpp"
#include "CNA/Studio/Project/LanguageAdapter.hpp"
#include "CNA/Studio/RuntimeBridge/PlayerProcess.hpp"

namespace CNA::Studio
{
    class StudioContext;

    class GameWorkflow
    {
    public:
        enum class State
        {
            Idle,
            Building,
            Playing,
            Paused
        };

        explicit GameWorkflow(StudioContext& context) : context_(context) {}
        GameWorkflow(const GameWorkflow&) = delete;
        GameWorkflow& operator=(const GameWorkflow&) = delete;

        /** @brief How many files are compiled at once; 0 leaves it to Studio, which keeps to a few. */
        void setBuildJobs(int jobs) { buildJobs_ = jobs; }
        [[nodiscard]] State state() const { return state_; }
        /** @brief Whether the open project is a game with behaviours. */
        [[nodiscard]] bool isAvailable() const;
        /** @brief Whether there is something to build and play. */
        [[nodiscard]] bool canPlay() const;
        /** @brief Whether the open project is one of 1.0 with scenes: no behaviours, and Play builds nothing. */
        [[nodiscard]] bool isScenesOnly() const;
        /** @brief The program that plays such a project, or empty. Lies beside Studio. */
        [[nodiscard]] static std::string scenePlayer();
        /**
         * @brief Makes a 1.0 project a game with behaviours: gives it the files such a game is built with.
         *
         * A file in the way is not lost: it stays beside the new one, with `.studio-1.0` after its
         * name. Scenes and assets are not touched. The project has to be opened again afterwards.
         * @return What is wrong, or an empty string; then nothing was changed.
         */
        std::string adoptGameplay();

        /**
         * @brief Writes a new behaviour and, given an entity, adds it there as one undoable step.
         *
         * The files are not part of undo: they are the user's from here on. Until the next build the
         * component has no fields.
         */
        StudioNewBehaviourResult createBehaviour(const std::string& name, const Uuid& entity = {});

        /** @brief Starts a build. False, with the reason in the log, when it cannot start. */
        bool build(StudioBuildKind kind = StudioBuildKind::Incremental);
        /** @brief What build() would run, a command to a line, for a terminal. */
        [[nodiscard]] std::string buildCommands() const;
        /** @brief Saves the scene, builds, and starts the game when the build succeeds. */
        bool play();
        /** @brief Saves the scene, builds, and writes a game that runs without Studio to the project's `dist`. */
        bool package();
        /** @brief Ends whatever runs: the build or the game. The scene in the editor is untouched. */
        void stop();
        bool setPaused(bool paused);
        bool stepFrame();
        /** @brief Shows an edit in the running game. The document is the caller's business. */
        bool mirrorEdit(const Uuid& entity, const std::string& component, const std::string& property,
                        const PropertyValue& value);
        /** @brief Saves the scene and has the game start it anew. */
        bool reloadScene();
        bool send(const StudioMessage& message);

        /** @brief Notices what happened since the last call. */
        void poll();

        /** @brief Of the last build. */
        [[nodiscard]] const BuildDiagnostics& diagnostics() const { return diagnostics_; }
        /** @brief Of the last build; nothing while one runs and before the first. */
        [[nodiscard]] std::optional<bool> lastBuildSucceeded() const { return lastBuild_; }
        [[nodiscard]] const BuildProcess& buildProcess() const { return build_; }
        [[nodiscard]] const PlayerProcess& player() const { return player_; }
        /** @brief What ended the last game, or empty when it ended as asked. */
        [[nodiscard]] const std::string& lastFailure() const { return failure_; }
        /** @brief The newest frame statistics the game sent; an empty object before the first. */
        [[nodiscard]] const JsonValue& frameStats() const { return stats_; }

        /** @brief Further arguments for the game, for tests and special launches. */
        void setGameArguments(std::vector<std::string> arguments) { arguments_ = std::move(arguments); }

    private:
        [[nodiscard]] StudioBuildJob plan(StudioBuildKind kind, std::string& problem) const;
        void finishBuild();
        bool launch(const std::string& executable);
        [[nodiscard]] std::string relativeScenePath() const;
        /** @brief Compilers name files as the build tool passed them, mostly relative to its directory. */
        [[nodiscard]] std::string pathInProject(const std::string& reported) const;

        StudioContext& context_;
        BuildProcess build_;
        PlayerProcess player_;
        State state_ = State::Idle;
        bool playAfterBuild_ = false;
        bool packaging_ = false;
        std::string buildDirectory_;
        int buildJobs_ = 0;
        BuildDiagnostics diagnostics_;
        std::optional<bool> lastBuild_;
        std::string failure_;
        JsonValue stats_ = JsonValue::makeObject();
        std::vector<std::string> arguments_;
    };
}
