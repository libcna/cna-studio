// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file PlaySession.hpp
 * @brief A running game without its window: the project, the current world, and Studio's requests.
 *
 * The shipped game and Play use this one class. What differs is only whether a Studio is connected.
 */

#include "CNA/Gameplay/SceneInstance.hpp"
#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Assets/MeshCache.hpp"
#include "CNA/Studio/RuntimeBridge/StudioProtocol.hpp"

#include <optional>

namespace CNA::Gameplay
{
    class PlaySession
    {
    public:
        explicit PlaySession(std::shared_ptr<const ComponentTypes> types);

        /** @brief Reads the `.cnaproject`, its input map and its asset list. Returns why not, or "". */
        [[nodiscard]] std::string openProject(const std::string& projectFile);
        /** @brief Starts a scene by project-relative path; the startup scene when empty. */
        [[nodiscard]] std::string openScene(const std::string& relativePath = {});

        [[nodiscard]] World* world() const { return world_.get(); }
        [[nodiscard]] const Studio::AssetDatabase& assets() const { return assets_; }
        [[nodiscard]] const std::string& projectName() const { return projectName_; }
        [[nodiscard]] const std::string& scenePath() const { return scenePath_; }
        /** @brief Grows whenever `world()` is a new object. */
        [[nodiscard]] std::uint64_t worldRevision() const { return worldRevision_; }

        /** @brief One frame of the program; a paused session simulates only requested steps. */
        void frame(float elapsedSeconds, InputSnapshot devices);
        [[nodiscard]] bool isPaused() const { return paused_; }
        [[nodiscard]] bool shouldQuit() const { return quit_ || (world_ && world_->quitRequested()); }

        // -- Studio's side ----------------------------------------------------------------------
        using Outbox = std::vector<Studio::StudioMessage>;
        void handle(const Studio::StudioMessage& message, Outbox& outbox);
        [[nodiscard]] Studio::StudioMessage readyMessage(const std::string& renderer) const;
        struct ScreenshotRequest { std::uint64_t id; std::string path; };
        [[nodiscard]] std::vector<ScreenshotRequest> takeScreenshotRequests() { return std::exchange(screenshots_, {}); }
        [[nodiscard]] std::vector<Uuid> takeReloadedAssets() { return std::exchange(reloaded_, {}); }

        using LogSink = World::LogSink;
        void setLogSink(LogSink sink) { log_ = std::move(sink); }
        void setHost(void* host) { host_ = host; }
        /** @brief Where the game saves. To be said before `openProject`; else it is a directory of the user's. */
        void setSaveDirectory(std::filesystem::path directory) { saveDirectory_ = std::move(directory); }
        /** @brief Shares the models of a renderer; without it they are read once more when something asks for them. */
        void setModelProvider(Studio::MeshProvider provider) { models_ = std::move(provider); }
        /** @brief Lets every world measure where its time goes. */
        void setProfiling(bool profiling) { profiling_ = profiling; if (world_) { world_->setProfiling(profiling); } }

    private:
        void report(LogLevel level, const std::string& message) const;

        std::shared_ptr<const ComponentTypes> types_;
        std::string projectRoot_;
        std::string projectName_;
        std::string startupScene_;
        std::vector<std::string> layers_;
        std::vector<std::pair<std::string, std::string>> separateLayers_;
        std::string assetDirectory_ = "Assets";
        std::string scenePath_;
        Studio::AssetDatabase assets_;
        InputMap inputMap_ = InputMap::defaults();
        World::SceneReader scenes_;
        std::unique_ptr<World> world_;
        std::uint64_t worldRevision_ = 0;
        std::filesystem::path saveDirectory_;
        std::shared_ptr<Progress> progress_ = std::make_shared<Progress>();
        std::shared_ptr<Progress> settings_ = std::make_shared<Progress>();
        struct Fade { std::string scene; float seconds = 0.0f; float passed = 0.0f; bool opens = false; bool closed = false; };
        std::optional<Fade> fade_;
        bool paused_ = false;
        int pendingSteps_ = 0;
        bool quit_ = false;
        std::optional<InputSnapshot> remoteInput_;
        std::vector<ScreenshotRequest> screenshots_;
        std::vector<Uuid> reloaded_;
        LogSink log_;
        void* host_ = nullptr;
        bool profiling_ = false;
        Studio::MeshProvider models_;
        Studio::MeshCache readModels_;
    };
}
