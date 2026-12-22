// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/SceneView.hpp"

#include <memory>
#include <string>

namespace CNA::Studio { class AssetDatabase; }

namespace CNA::Gameplay
{
    /** @brief Plays a world's AudioSource components on CNA Engine's sound system. */
    class AudioPlayer
    {
    public:
        explicit AudioPlayer(const Studio::AssetDatabase& assets);
        ~AudioPlayer();

        /** @brief Starts, moves and stops voices to match @p world. Call once a frame. */
        void update(const World& world, const ViewCamera& camera, float seconds);
        void stopAll();
        void setPaused(bool paused);
        [[nodiscard]] std::vector<std::string> takeProblems();

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}
