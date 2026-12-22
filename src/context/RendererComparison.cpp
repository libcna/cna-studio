// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/RendererComparison.hpp"

#include <filesystem>

#include "CNA/Studio/Assets/ImageDecode.hpp"

namespace CNA::Studio
{
    std::string RendererComparison::start(const Request& request)
    {
        cancel();
        entries_.clear();
        if (request.renderers.size() < 2) { return "The game was built with one renderer only."; }
        std::error_code failed;
        if (!std::filesystem::is_regular_file(request.executable, failed)) { return "The game is not built."; }
        std::filesystem::create_directories(request.directory, failed);
        if (failed) { return "Cannot make '" + request.directory + "': " + failed.message(); }

        for (const std::string& renderer : request.renderers)
        {
            Entry entry;
            entry.renderer = renderer;
            entry.path = (std::filesystem::path{request.directory} / (renderer + ".png")).string();
            // A picture of an earlier comparison must not pass for one of this.
            std::filesystem::remove(entry.path, failed);
            PlayerBuild game;
            game.backend = renderer;
            game.executablePath = request.executable;
            game.arguments = {"--lockstep", "--frames=" + std::to_string(request.steps), "--size=" + std::to_string(request.width) + "x" + std::to_string(request.height),
                              "--screenshot=" + entry.path};
            auto process = std::make_unique<PlayerProcess>();
            if (!process->start(game, request.project, request.scene))
            {
                entry.problem = process->getError();
                process.reset();
            }
            entries_.push_back(std::move(entry));
            games_.push_back(std::move(process));
        }
        deadline_ = std::chrono::steady_clock::now() + request.patience;
        return {};
    }

    bool RendererComparison::poll()
    {
        if (games_.empty()) { return false; }
        const bool late = std::chrono::steady_clock::now() > deadline_;
        bool running = false;
        for (std::size_t i = 0; i < games_.size(); ++i)
        {
            PlayerProcess* game = games_[i].get();
            if (game == nullptr) { continue; }
            for (const StudioMessage& message : game->poll())
            {
                if (message.type == StudioMessageType::ReportException) { entries_[i].problem = message.payload["message"].asString(); }
            }
            if (game->isRunning())
            {
                if (!late) { running = true; continue; }
                game->stop();
                entries_[i].problem = "it did not end in time";
            }
            else if (game->getExitReason() != PlayerExitReason::Exited && entries_[i].problem.empty()) { entries_[i].problem = game->describeEnding(); }
            games_[i].reset();
        }
        if (running) { return false; }
        games_.clear();
        compare();
        return true;
    }

    void RendererComparison::compare()
    {
        for (Entry& entry : entries_)
        {
            if (!entry.problem.empty()) { continue; }
            const StudioImageDecodeResult read = studioDecodeImageFile(entry.path);
            if (read.image.isEmpty()) { entry.problem = "it left no picture"; continue; }
            entry.picture = {static_cast<int>(read.image.width), static_cast<int>(read.image.height), read.image.pixels};
        }
        for (std::size_t i = 1; i < entries_.size(); ++i)
        {
            entries_[i].difference = compareImages(entries_.front().picture, entries_[i].picture);
            if (entries_[i].difference.comparable) { entries_[i].differencePicture = makeDifferenceImage(entries_.front().picture, entries_[i].picture); }
        }
    }

    void RendererComparison::cancel()
    {
        for (const auto& game : games_) { if (game != nullptr) { game->stop(); } }
        games_.clear();
    }
}
