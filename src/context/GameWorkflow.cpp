// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/GameWorkflow.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>

#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/StudioContext.hpp"

namespace CNA::Studio
{
    namespace
    {
        /** @brief Enough for any build worth reading; a game's log is a few kilobytes. */
        constexpr std::size_t kLogLines = 4000;
    }

    bool GameWorkflow::isAvailable() const
    {
        return context_.hasProject() && context_.getProject().getKind() == ProjectKind::CnaGameplay
            && context_.getLanguage() != nullptr;
    }

    StudioNewBehaviourResult GameWorkflow::createBehaviour(const std::string& name, const Uuid& entity)
    {
        StudioNewBehaviourResult result;
        if (!isAvailable())
        {
            result.problem = "The open project does not use the gameplay runtime, so it cannot have behaviours.";
            return result;
        }
        result = context_.getLanguage()->createBehaviour(context_.getProject(), StudioNewBehaviour{name, context_.getScene().getCoordinates() == SceneCoordinates::YDown});
        if (!result.succeeded())
        {
            context_.log(LogSeverity::Error, "New behaviour: " + result.problem);
            return result;
        }
        for (const std::string& file : result.writtenFiles) { context_.log(LogSeverity::Info, "Created " + file); }

        context_.announceGameComponent(result.componentId, name);
        if (entity.isValid())
        {
            auto command = std::make_unique<AddComponentCommand>(context_.getScene(), context_.getComponentRegistry(),
                                                                 entity, result.componentId);
            if (command->isValid()) { context_.execute(std::move(command)); }
        }
        return result;
    }

    bool GameWorkflow::build(StudioBuildKind kind)
    {
        if (state_ == State::Building) { return false; }
        if (!isAvailable())
        {
            context_.log(LogSeverity::Error, "The open project is not one whose game Studio can build.");
            return false;
        }
        // The running game holds its own executable; on some systems the linker could not replace it.
        if (state_ != State::Idle) { stop(); }

        const StudioLanguageAdapter& language = *context_.getLanguage();
        const StudioToolchainReport toolchain = language.probeToolchain({});
        std::string problem = toolchain.available ? language.describeBuildProblem(context_.getProject(), toolchain) : toolchain.problem;
        diagnostics_ = {};
        lastBuild_.reset();
        if (problem.empty())
        {
            StudioBuildJob job = language.planBuild(context_.getProject(), toolchain, kind);
            buildDirectory_ = job.buildDirectory;
            for (BuildStep& step : job.steps)
            {
                const auto parallel = std::find(step.arguments.begin(), step.arguments.end(), "--parallel");
                if (buildJobs_ > 0 && parallel != step.arguments.end() && parallel + 1 != step.arguments.end()) { *(parallel + 1) = std::to_string(buildJobs_); }
            }
            if (!build_.start(job, &problem) && problem.empty()) { problem = "the build did not start"; }
        }
        if (!problem.empty())
        {
            context_.log(LogSeverity::Error, "Cannot build: " + problem);
            lastBuild_ = false;
            return false;
        }
        state_ = State::Building;
        context_.log(LogSeverity::Info, "Building '" + context_.getProject().getName() + "'...");
        return true;
    }

    bool GameWorkflow::play()
    {
        if (state_ == State::Building) { playAfterBuild_ = true; return true; }
        if (context_.getScenePath().empty())
        {
            context_.log(LogSeverity::Warning, "Save the scene before playing: the game reads it from disk.");
            return false;
        }
        if (context_.getHistory().isDirty() && !context_.saveScene()) { return false; }
        playAfterBuild_ = build();
        return playAfterBuild_;
    }

    bool GameWorkflow::package()
    {
        if (state_ == State::Building) { return false; }
        if (context_.getHistory().isDirty() && !context_.saveScene()) { return false; }
        packaging_ = build(StudioBuildKind::Package);
        return packaging_;
    }

    void GameWorkflow::stop()
    {
        playAfterBuild_ = false;
        packaging_ = false;
        if (state_ == State::Building)
        {
            build_.cancel();
            lastBuild_ = false;
            context_.log(LogSeverity::Info, "Cancelled the build.");
        }
        else if (state_ != State::Idle)
        {
            player_.stop();
            context_.log(LogSeverity::Info, "Stopped the game.");
        }
        state_ = State::Idle;
    }

    bool GameWorkflow::setPaused(bool paused)
    {
        if (state_ != (paused ? State::Playing : State::Paused)) { return false; }
        StudioMessage message;
        message.type = paused ? StudioMessageType::Pause : StudioMessageType::Resume;
        message.payload = JsonValue::makeObject();
        if (!player_.send(message)) { return false; }
        state_ = paused ? State::Paused : State::Playing;
        return true;
    }

    bool GameWorkflow::stepFrame()
    {
        if (state_ != State::Paused) { return false; }
        StudioMessage message;
        message.type = StudioMessageType::StepFrame;
        message.payload = JsonValue::makeObject();
        return player_.send(message);
    }

    bool GameWorkflow::mirrorEdit(const Uuid& entity, const std::string& component, const std::string& property,
                                  const PropertyValue& value)
    {
        return send(StudioMessage::makeSetProperty(entity, component, property, value));
    }

    bool GameWorkflow::reloadScene()
    {
        if (state_ != State::Playing && state_ != State::Paused) { return false; }
        if (context_.getHistory().isDirty() && !context_.saveScene()) { return false; }
        return send(StudioMessage::makeLoadScene(relativeScenePath()));
    }

    bool GameWorkflow::send(const StudioMessage& message)
    {
        return (state_ == State::Playing || state_ == State::Paused) && player_.send(message);
    }

    std::string GameWorkflow::relativeScenePath() const
    {
        std::error_code code;
        const std::filesystem::path relative =
            std::filesystem::relative(context_.getScenePath(), context_.getProject().getRootPath(), code);
        return code ? std::string{} : relative.generic_string();
    }

    std::string GameWorkflow::pathInProject(const std::string& reported) const
    {
        namespace fs = std::filesystem;
        if (reported.empty()) { return reported; }
        const fs::path full = (fs::path{buildDirectory_} / reported).lexically_normal();
        const fs::path inside = full.lexically_relative(fs::path{context_.getProject().getRootPath()}.lexically_normal());
        return inside.empty() || *inside.begin() == ".." ? full.generic_string() : inside.generic_string();
    }

    void GameWorkflow::finishBuild()
    {
        std::string log;
        for (const std::string& line : build_.readLogTail(kLogLines)) { log += line + "\n"; }
        diagnostics_ = studioParseBuildDiagnostics(log);
        for (BuildDiagnostic& entry : diagnostics_.entries)
        {
            entry.file = pathInProject(entry.file);
            for (BuildDiagnostic& note : entry.notes) { note.file = pathInProject(note.file); }
        }
        lastBuild_ = build_.getState() == BuildState::Succeeded;
        state_ = State::Idle;
        const bool packaged = std::exchange(packaging_, false);

        if (!*lastBuild_)
        {
            playAfterBuild_ = false;
            context_.log(LogSeverity::Error, "The build failed with " + std::to_string(diagnostics_.errorCount())
                                                 + " error(s). Log: " + build_.getLogPath());
            for (const BuildDiagnostic& entry : diagnostics_.entries)
            {
                if (entry.severity == BuildDiagnosticSeverity::Error) { context_.log(LogSeverity::Error, entry.toRowText()); }
            }
            return;
        }
        context_.log(LogSeverity::Info, "The build succeeded.");
        if (packaged) { context_.log(LogSeverity::Info, "The game is in " + (std::filesystem::path{context_.getProject().getRootPath()} / "dist").string() + ". It runs without CNA Studio."); }
        context_.refreshGameComponents();
        if (std::exchange(playAfterBuild_, false)) { (void)launch(); }
    }

    bool GameWorkflow::launch()
    {
        const StudioBuiltGame game = context_.getLanguage()->builtGame(context_.getProject());
        failure_.clear();
        stats_ = JsonValue::makeObject();
        PlayerBuild player;
        player.backend = context_.getProject().getDefaultGraphicsBackend();
        player.executablePath = game.executable;
        player.arguments = arguments_;
        if (game.executable.empty()) { failure_ = "the build left no executable"; }
        else if (!player_.start(player, context_.getProject().getFilePath(), relativeScenePath())) { failure_ = player_.getError(); }
        if (!failure_.empty())
        {
            context_.log(LogSeverity::Error, "Cannot start the game: " + failure_);
            return false;
        }
        state_ = State::Playing;
        context_.log(LogSeverity::Info, "Playing '" + context_.getProject().getName() + "'.");
        return true;
    }

    void GameWorkflow::poll()
    {
        if (state_ == State::Building)
        {
            build_.poll();
            if (build_.getState() != BuildState::Running) { finishBuild(); }
            return;
        }
        if (state_ == State::Idle) { return; }

        for (const StudioMessage& message : player_.poll())
        {
            switch (message.type)
            {
                case StudioMessageType::ReportLog:
                {
                    const std::string word = message.payload["severity"].asString();
                    const LogSeverity severity = word == "error" ? LogSeverity::Error
                                               : word.rfind("warn", 0) == 0 ? LogSeverity::Warning
                                                                            : LogSeverity::Info;
                    context_.log(severity, "[game] " + message.payload["text"].asString());
                    break;
                }
                case StudioMessageType::ReportException:
                    failure_ = message.payload["message"].asString("an exception");
                    context_.log(LogSeverity::Error, "[game] " + failure_);
                    break;
                case StudioMessageType::ReportFrameStats: stats_ = message.payload; break;
                case StudioMessageType::ScreenshotReady:
                    if (message.payload["written"].asBoolean(false)) { context_.log(LogSeverity::Info, "Saved the picture " + message.payload["path"].asString() + "."); }
                    else { context_.log(LogSeverity::Error, "The game saved no picture: " + message.payload["error"].asString("no reason given")); }
                    break;
                case StudioMessageType::Ready:
                    context_.log(LogSeverity::Info, "The game runs on " + player_.getReportedBackend() + ".");
                    break;
                default: break;
            }
        }
        if (player_.isRunning()) { return; }

        state_ = State::Idle;
        if (player_.getExitReason() == PlayerExitReason::Crashed)
        {
            const std::string ending = player_.describeEnding();
            if (failure_.empty()) { failure_ = ending.empty() ? "it ended without a reason" : ending; }
            context_.log(LogSeverity::Error, "The game ended unexpectedly: " + failure_);
        }
        else { context_.log(LogSeverity::Info, "The game ended."); }
    }
}
