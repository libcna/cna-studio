// SPDX-License-Identifier: MS-PL
#pragma once

#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "CNA/Studio/Core/ImageDiff.hpp"
#include "CNA/Studio/RuntimeBridge/PlayerProcess.hpp"

namespace CNA::Studio
{
    /**
     * @brief The same moment of the same game, drawn by several renderers.
     *
     * One executable holds them all, so it is started once for each. The games run in fixed steps and
     * end by themselves after the same number of them, each leaving a picture: what differs between the
     * pictures is the renderer's doing, unless the game itself asks a clock or a random number.
     *
     * BackendComparison is its 1.0 counterpart, for players that hold one renderer each.
     */
    class RendererComparison
    {
    public:
        struct Entry
        {
            std::string renderer;
            std::string path;             ///< Of the picture, once it is there.
            std::string problem;          ///< Why there is none.
            ImageBuffer picture;
            ImageDifference difference;   ///< From the first entry's picture; empty for that one.
            ImageBuffer differencePicture;
        };
        struct Request
        {
            std::string executable, project, scene;
            std::vector<std::string> renderers;  ///< The first is what the others are held against.
            std::string directory;               ///< Where the pictures go.
            int steps = 60;
            int width = 960, height = 540;
            std::chrono::seconds patience{60};
        };

        /** @return What is wrong, or an empty string. */
        std::string start(const Request& request);
        /** @brief Notices what happened. Once per frame. @return True once, when all have ended. */
        bool poll();
        void cancel();

        [[nodiscard]] bool isRunning() const { return !games_.empty(); }
        [[nodiscard]] const std::vector<Entry>& entries() const { return entries_; }

    private:
        void compare();

        std::vector<Entry> entries_;
        std::vector<std::unique_ptr<PlayerProcess>> games_;  ///< One for each entry; null when it did not start.
        std::chrono::steady_clock::time_point deadline_;
    };
}
