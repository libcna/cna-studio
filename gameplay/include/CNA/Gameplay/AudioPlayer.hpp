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
        /** @brief Reads what @p world begins with, and plays none of it: for the time in which nothing of the scene is seen yet. */
        void prepare(const World& world);
        void stopAll();
        /** @brief Stops what belongs to the scene that is gone, but for music that @p next begins with as well. */
        void changeScene(const World& next);
        void setPaused(bool paused);
        [[nodiscard]] std::vector<std::string> takeProblems();

        /** @brief Plays one sound by itself, for an editor. Call listen() once a frame while it plays. */
        void preview(const Uuid& clip, float volume = 1.0f, float pitch = 0.0f, float pan = 0.0f);
        void stopPreview();
        /** @return Whether the sound still plays. */
        bool listen(float seconds);

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}
