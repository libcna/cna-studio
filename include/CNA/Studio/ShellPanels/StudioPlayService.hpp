// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file CNA/Studio/ShellPanels/StudioPlayService.hpp
 * @brief Everything about the game Studio launches: the process, its state and its messages.
 *
 * `plan.md` STUDIO-02050, STUDIO-02054.
 *
 * ### Why this is a service and most things are not
 *
 * `StudioShellPanels` had grown to hold play control, build control, packaging, preferences,
 * recovery, the renderer comparison, plugin polling, notifications, viewport state and the binding
 * of every panel. That is the shape an application object takes on just before it stops being
 * reviewable, and the way it happens is that each addition is individually reasonable.
 *
 * The decomposition is deliberately not "one class per noun". A service earns its own type by
 * owning **state with a lifetime**, **operations with rules**, and a **failure mode of its own**.
 * Play has all three: a child process that outlives any frame, six operations with real
 * preconditions, and half a dozen ways to go wrong that are nothing like a build failing or a
 * preference not saving. Extracting it makes those rules testable without a shell, a device or a
 * panel — which they were not, because reaching them meant constructing the object that binds
 * every panel in Studio.
 *
 * ### Dependencies are arguments, never a locator
 *
 * The context it saves through, the log it reports to and the sink it raises notifications on are
 * constructor arguments. There is no registry to ask, which means a test constructs one with two
 * doubles and a lambda, and the set of things play control can reach is the set visible in its
 * constructor.
 *
 * ### What stayed behind, and why
 *
 * The renderer comparison launches players too and is **not** here. It launches several, in
 * sequence, over half an hour, to answer a question about renderers rather than to play the game —
 * it has its own state machine, its own report and its own failure modes, and folding it in would
 * have made this type "things that start processes" rather than "the game the user pressed Play
 * on". It stops the running player through this service, which is the only overlap there is.
 */

#include "CNA/Studio/Core/PropertyValue.hpp"
#include "CNA/Studio/RuntimeBridge/PlayerProcess.hpp"
#include "CNA/Studio/Ui/StudioLog.hpp"
#include "CNA/Studio/UiCore/StudioNotifications.hpp"

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace CNA::Studio
{
    class StudioContext;

    /**
     * @brief Maps the severity word a player uses onto the editor's own.
     *
     * Accepts both spellings of the two that have them (`warning`/`warn`, `trace`/`debug`), because
     * the wire carries whatever the game's own logger calls them.
     *
     * An unknown word reads as `Info` rather than being dropped: a player from a newer revision
     * using a word this build does not know is still a player saying something, and silence would
     * be the worst of the three answers — the same reasoning `MessageStreamDecoder` applies to a
     * line it cannot parse.
     */
    [[nodiscard]] LogSeverity studioPlayerLogSeverity(const std::string& word);

    /**
     * @brief Whether a game launched from the editor is running, paused, or not running.
     *
     * Declared here rather than reusing the prototype's `PlayMode`, which lives in the Dear ImGui
     * panel headers that `STUDIO-07030` deletes. The native module must not depend on them, and the
     * alternative -- moving the prototype's enum somewhere shared -- would be rearranging code that
     * is on its way out.
     */
    enum class StudioPlayState
    {
        Stopped,
        Playing,
        Paused
    };

    /** @brief Launches, drives and reports on the game Studio plays. */
    class StudioPlayService
    {
    public:
        /**
         * @brief Creates the service.
         *
         * @param context The open project and scene. Play saves through it before launching.
         * @param log Where every start, stop and player message is reported.
         * @param notify Raised for the failures a user must see even with the log docked away.
         *        A crash is the only one today; it is a sink rather than a direct call so that a
         *        test can read what was raised without a shell to raise it on.
         */
        StudioPlayService(StudioContext& context, StudioLog& log,
                          std::function<void(StudioNotification)> notify);

        StudioPlayService(const StudioPlayService&) = delete;
        StudioPlayService& operator=(const StudioPlayService&) = delete;

        /**
         * @brief Replaces the list of player binaries this Studio found beside itself.
         *
         * An override naming a build that is no longer installed is dropped, so what a panel shows
         * is what Play will do.
         *
         * @param builds The installed players.
         */
        void setBuilds(std::vector<PlayerBuild> builds);

        /** @brief The installed players. */
        [[nodiscard]] const std::vector<PlayerBuild>& builds() const { return builds_; }

        /**
         * @brief Chooses the renderer Play uses for this session.
         * @param backend A renderer naming an installed build, or empty to clear the override.
         * @return False when no installed build has that renderer; nothing changes then.
         */
        bool selectBuild(const std::string& backend);

        /**
         * @brief The renderer chosen for this session, or empty.
         *
         * Not persisted, deliberately. The project's renderer is what the game ships on; this is a
         * thing somebody did to one session to look at something, and a Studio that remembered it
         * across restarts would quietly ship a different answer from the one in the project.
         */
        [[nodiscard]] const std::string& buildOverride() const { return override_; }

        /** @brief Which build a Play now would launch, or null when none is installed. */
        [[nodiscard]] const PlayerBuild* chooseBuild() const;

        /** @brief Whether the player process is alive. */
        [[nodiscard]] bool isRunning() const { return player_.isRunning(); }

        /** @brief Whether the game is playing, paused, or not running. */
        [[nodiscard]] StudioPlayState state() const { return state_; }

        /** @brief Saves the scene if needed and launches the player. Reports every refusal. */
        void start();

        /** @brief Stops the player, if one is running. */
        void stop();

        /**
         * @brief Stops and starts.
         *
         * Rather than a message asking the game to reload itself: the player reads the scene from
         * disk when it starts, so a restart is how the user sees the edits made since — which is
         * what they mean by it.
         */
        void restart();

        /**
         * @brief Pauses or resumes the running game.
         * @param paused The state to move to.
         * @return Whether the request reached the player and the state changed.
         */
        bool setPaused(bool paused);

        /**
         * @brief Advances a paused game by one frame.
         * @return Whether the request was sent. False unless the game is paused.
         */
        bool stepFrame();

        /**
         * @brief Sends the editor's pointer and keys to the running game.
         *
         * Only on a change, and a wheel notch always counts as one: sixty identical snapshots a
         * second would be sixty round trips that told the player nothing, and the player answers
         * every one, so the waste would be doubled.
         *
         * @param snapshot What the viewport saw.
         * @return Whether anything was sent.
         */
        bool forwardInput(const PlayerInputSnapshot& snapshot);

        /** @brief The last snapshot actually sent. */
        [[nodiscard]] const PlayerInputSnapshot& lastForwardedInput() const
        {
            return lastForwarded_;
        }

        /**
         * @brief Tells a running game that one of its assets changed on disk.
         *
         * `STUDIO-07051`. Only while a game is actually running: sending to a stopped player is
         * not merely useless — there is no process to send to, and the failure would be reported
         * as a broken bridge, which is a bug report about the wrong thing.
         *
         * @param assetId The asset to reload.
         * @return Whether a message was sent.
         */
        bool reloadAsset(const Uuid& assetId);

        /**
         * @brief Hands the running game the scene as it now stands, without restarting it.
         *
         * `plan.md` STUDIO-16006. Beside Restart rather than instead of it, because they answer
         * different questions: Restart begins the game again from the top, and this lets it *carry
         * on* — which is what a level designer wants when the thing they are tuning is thirty
         * seconds in and they have just moved a platform.
         *
         * It is also the bigger hammer that `mirrorEdit` cannot be. A property edit mirrors as a
         * property; an entity added, deleted or reparented has no such message, so the only way to
         * show a running game a *structural* change is to hand it the document.
         *
         * **The player reads the scene from disk**, so this saves first, on the same bargain
         * `start()` strikes: a scene with no path is refused rather than saved somewhere the user
         * did not choose, and a dirty scene with one is written, because a user who asked for this
         * asked for what is on their screen.
         *
         * @param problem Filled in with the reason when this does not happen. Optional.
         * @return Whether the running game was given the scene.
         */
        bool reloadScene(std::string* problem = nullptr);

        /**
         * @brief Asks the running game to write a frame to a file.
         *
         * `plan.md` STUDIO-16010. The mechanism has existed since the backend comparison needed it
         * — the player queues the request for its graphics half rather than answering on the spot,
         * because a frame can only be read where a frame is being drawn — and nothing let a *user*
         * ask for one.
         *
         * **Into the project, not the user's state directory.** A screenshot of your own game is
         * something you keep, attach to an issue or paste into a message; derived data is the thing
         * nobody keeps (`STUDIO-09015`). It is the one exception to that rule and it is an
         * exception because it is not derived: nothing can regenerate the frame the game was
         * showing when you pressed the button.
         *
         * The reply arrives later, as a `ScreenshotReady` the poll reports, so a caller learns
         * whether the *request* went out rather than whether the file exists.
         *
         * @param path Where to write it. Empty asks for a timestamped name under the project's
         *             `Captures/` folder.
         * @param problem Filled in with the reason when the request does not go out. Optional.
         * @return Whether the request reached the player.
         */
        bool captureScreenshot(const std::string& path = {}, std::string* problem = nullptr);

        /** @brief Where a capture with no path of its own goes, for @p projectFilePath. */
        [[nodiscard]] static std::string captureDirectory(const std::string& projectFilePath);

        /**
         * @brief Tells a running game that one of its own entities' properties just changed.
         *
         * The document's own value at @p entityId / @p componentTypeId / @p propertyName, not a
         * copy handed in by the caller: after an undo the edit that produced this call is not the
         * value that is actually live any more, and the document is the only thing that is right
         * both ways. Only while a game is running, for the same reason `reloadAsset` checks it.
         *
         * @param entityId The entity whose property changed.
         * @param componentTypeId Which of its components.
         * @param propertyName Which property on that component.
         * @param value The document's current value of that property.
         * @return Whether a message was sent.
         */
        bool mirrorEdit(const Uuid& entityId, const std::string& componentTypeId,
                        const std::string& propertyName, const PropertyValue& value);

        /**
         * @brief Drains the player's messages and notices an ending exactly once.
         * @return How many messages were read, for the panel counts.
         */
        std::size_t poll();

        /** @brief The process itself, for the comparison run that has to stop it. */
        [[nodiscard]] PlayerProcess& process() { return player_; }

    private:
        StudioContext& context_;
        StudioLog& log_;
        std::function<void(StudioNotification)> notify_;

        PlayerProcess player_;
        std::vector<PlayerBuild> builds_;
        std::string override_;
        /** @brief The open project's own executable, when it is one that Studio plays. */
        mutable PlayerBuild game_;
        StudioPlayState state_ = StudioPlayState::Stopped;

        /** @brief Whether the player was running when it was last polled. See poll(). */
        bool wasRunning_ = false;

        /** @brief The last snapshot sent to the player, so identical ones are not re-sent. */
        PlayerInputSnapshot lastForwarded_;
    };
} // namespace CNA::Studio
