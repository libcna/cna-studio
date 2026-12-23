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

#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include "CNA/Studio/Code/Breakpoints.hpp"
#include "CNA/Studio/Code/DebugAdapter.hpp"
#include "CNA/Studio/GameProfile.hpp"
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

        explicit GameWorkflow(StudioContext& context);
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
        /** @brief The same under a debugger, with a build made for one. */
        bool debug();
        [[nodiscard]] bool canDebug() const { return canPlay() && !isScenesOnly(); }
        /**
         * @brief Saves the scene, builds, and writes a game that runs without Studio to the project's `dist`;
         * as StudioBuildKind::Web a page to `dist-web`, as StudioBuildKind::Windows a game for it to `dist-windows`.
         */
        bool package(StudioBuildKind kind = StudioBuildKind::Package);
        /** @brief Ends whatever runs: the build or the game. The scene in the editor is untouched. */
        void stop();
        bool setPaused(bool paused);
        bool stepFrame();
        /** @brief The debugger the game runs under, if it does. */
        [[nodiscard]] DebugAdapter& debugger() { return debugger_; }
        [[nodiscard]] const DebugAdapter& debugger() const { return debugger_; }
        /** @brief Where a debugged game stops. They may change while it runs. */
        [[nodiscard]] Breakpoints& breakpoints() { return breakpoints_; }
        /** @brief The debuggers to try, as commands; those on the PATH unless this says otherwise. */
        std::optional<std::vector<std::vector<std::string>>> debuggers;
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
        /** @brief False when the game connected and then said nothing for some seconds: a behaviour never comes back, most likely. */
        [[nodiscard]] bool isAnswering() const { return !silent_; }
        /** @brief What ended the last game, or empty when it ended as asked. */
        [[nodiscard]] const std::string& lastFailure() const { return failure_; }
        /** @brief The newest frame statistics the game sent; an empty object before the first. */
        [[nodiscard]] const JsonValue& frameStats() const { return stats_; }
        /** @brief Where the time of the game went, also after it has ended. */
        [[nodiscard]] const GameProfile& profile() const { return profile_; }

        /** @brief Further arguments for the game, for tests and special launches. */
        void setGameArguments(std::vector<std::string> arguments) { arguments_ = std::move(arguments); }

    private:
        [[nodiscard]] StudioBuildJob plan(StudioBuildKind kind, std::string& problem) const;
        void finishBuild();
        bool launch(const std::string& executable);
        bool playOrDebug(bool debug);
        void hear(const std::string& output);
        [[nodiscard]] std::string relativeScenePath() const;
        /** @brief Compilers name files as the build tool passed them, mostly relative to its directory. */
        [[nodiscard]] std::string pathInProject(const std::string& reported) const;

        StudioContext& context_;
        BuildProcess build_;
        /** @brief Has the debugger start the game that PlayerProcess talks to. */
        class DebuggedGame final : public PlayerRunner
        {
        public:
            explicit DebuggedGame(GameWorkflow& game) : game_(game) {}
            std::string start(const std::string& executable, const std::vector<std::string>& arguments) override;
            [[nodiscard]] bool isAlive() override;
            void terminate() override;
            [[nodiscard]] std::pair<int, std::string> ending() const override;

        private:
            GameWorkflow& game_;
        };

        Breakpoints breakpoints_;
        std::uint64_t breakpointsSent_ = 0;
        DebugAdapter debugger_;
        DebuggedGame debugged_{*this};
        std::string heard_;  ///< The line the debugged game has begun to print.
        bool debugging_ = false;
        PlayerProcess player_;  ///< After the debugger, for it ends the game when it goes.
        State state_ = State::Idle;
        bool playAfterBuild_ = false;
        bool packaging_ = false;
        StudioBuildKind packaged_ = StudioBuildKind::Package;  ///< What the last package() was for.
        std::string buildDirectory_;
        int buildJobs_ = 0;
        BuildDiagnostics diagnostics_;
        std::optional<bool> lastBuild_;
        std::string failure_;
        std::optional<std::chrono::steady_clock::time_point> heardAt_;  ///< Nothing before it connects, which a program of its own never does.
        bool silent_ = false;
        JsonValue stats_ = JsonValue::makeObject();
        GameProfile profile_;
        std::vector<std::string> arguments_;
    };
}
