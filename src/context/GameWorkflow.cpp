// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/GameWorkflow.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>

#include "CNA/Studio/Core/StudioFileWrite.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/StudioContext.hpp"

namespace CNA::Studio
{
    namespace
    {
        /** @brief Enough for any build worth reading; a game's log is a few kilobytes. */
        constexpr std::size_t kLogLines = 4000;
    }

    GameWorkflow::GameWorkflow(StudioContext& context) : context_(context)
    {
        debugger_.onOutput = [this](const std::string& text) { hear(text); };
    }

    std::string GameWorkflow::DebuggedGame::start(const std::string& executable, const std::vector<std::string>& arguments)
    {
        std::error_code code;
        game_.heard_.clear();
        game_.breakpointsSent_ = game_.breakpoints_.revision();
        const bool started = game_.debugger_.start(game_.debuggers ? *game_.debuggers : findDebuggers(),
                                                   {executable, arguments, std::filesystem::current_path(code).string()}, game_.breakpoints_);
        return started ? std::string{} : game_.debugger_.problem();
    }

    bool GameWorkflow::DebuggedGame::isAlive()
    {
        game_.debugger_.poll();
        return game_.debugger_.isActive();
    }

    void GameWorkflow::DebuggedGame::terminate() { game_.debugger_.stop(); }

    std::pair<int, std::string> GameWorkflow::DebuggedGame::ending() const
    {
        const DebugAdapter& debugger = game_.debugger_;
        if (debugger.state() == DebugAdapter::State::Failed) { return {0, debugger.problem()}; }
        return {debugger.exitCode(), debugger.endedBy().empty() ? std::string{} : "killed by " + debugger.endedBy()};
    }

    void GameWorkflow::hear(const std::string& output)
    {
        heard_ += output;
        for (std::size_t end = heard_.find('\n'); end != std::string::npos; end = heard_.find('\n'))
        {
            std::string line = heard_.substr(0, end);
            heard_.erase(0, end + 1);
            if (line.ends_with('\r')) { line.pop_back(); }
            // What GDB says of its own doing among what the game prints, and what the game told Studio itself.
            const auto own = [&line](std::string_view beginning) { return line.starts_with(beginning); };
            if (line.empty() || own("[New Thread ") || own("[Thread ") || own("[Switching to ") || own("No source file named ") || own("Breakpoint ") || own("Make breakpoint pending")
                || own("[info] ") || own("[warn] ") || own("[error] ")) { continue; }
            context_.log(LogSeverity::Info, "[game] " + line);
        }
    }

    bool GameWorkflow::isAvailable() const
    {
        return context_.hasProject() && context_.getProject().getKind() == ProjectKind::CnaGameplay
            && context_.getLanguage() != nullptr;
    }

    bool GameWorkflow::canPlay() const { return context_.hasProject() && (isScenesOnly() || context_.getLanguage() != nullptr); }

    bool GameWorkflow::isScenesOnly() const { return context_.hasProject() && context_.getProject().getKind() == ProjectKind::CnaNative; }

    std::string GameWorkflow::scenePlayer()
    {
        namespace fs = std::filesystem;
        std::error_code code;
        const fs::path self = fs::read_symlink("/proc/self/exe", code);
        if (code) { return {}; }
        for (const fs::path& directory : {self.parent_path(), self.parent_path().parent_path()})
        {
            if (const fs::path player = directory / "cna-scene-player"; fs::is_regular_file(player, code)) { return player.string(); }
        }
        return {};
    }

    std::string GameWorkflow::adoptGameplay()
    {
        namespace fs = std::filesystem;
        if (!isScenesOnly() || context_.getLanguage() == nullptr) { return "Only a project of Studio 1.0 with scenes can be made a game with behaviours."; }
        if (state_ != State::Idle) { return "Something is being built or played."; }
        Project& project = context_.getProject();
        const fs::path root{project.getRootPath()};
        StudioProjectScaffold scaffold;
        scaffold.projectName = project.getName();
        scaffold.kind = ProjectKind::CnaGameplay;
        scaffold.startupScene = project.getStartupScene();
        scaffold.sceneDirectory = project.getSceneDirectory();
        scaffold.assetDirectory = project.getAssetDirectory();
        const std::vector<StudioProjectFile> files = context_.getLanguage()->projectFiles(scaffold);

        // 1.0's main program would be a second one.
        std::vector<std::string> aside{"CMakeLists.txt", "Source/Main.cpp"};
        std::error_code code;
        std::erase_if(aside, [&](const std::string& name) { return !fs::exists(root / name, code); });
        for (const std::string& name : aside)
        {
            if (fs::exists(root / (name + ".studio-1.0"), code)) { return name + ".studio-1.0 is there already; move it away first."; }
        }

        // All or nothing: what was done is taken back when a step fails.
        std::vector<fs::path> written;
        std::size_t moved = 0;
        std::string problem;
        for (; moved < aside.size() && problem.empty(); ++moved)
        {
            fs::rename(root / aside[moved], root / (aside[moved] + ".studio-1.0"), code);
            if (code) { problem = "Cannot rename " + aside[moved] + ": " + code.message(); break; }
        }
        for (const StudioProjectFile& file : files)
        {
            const fs::path path = root / file.pathInProject;
            if (!problem.empty()) { break; }
            if (fs::exists(path, code)) { continue; }  // A README or a .gitignore is the user's.
            fs::create_directories(path.parent_path(), code);
            written.push_back(path);
            if (const StudioFileWriteResult result = studioWriteFileAtomically(path, file.contents); !result.succeeded) { problem = "Cannot write " + path.string() + ": " + result.error; }
        }
        if (problem.empty())
        {
            project.setKind(ProjectKind::CnaGameplay);
            if (!project.saveToFile({}, &problem)) { project.setKind(ProjectKind::CnaNative); if (problem.empty()) { problem = "The project cannot be written."; } }
        }
        if (!problem.empty())
        {
            for (const fs::path& path : written) { fs::remove(path, code); }
            for (std::size_t i = 0; i < moved; ++i) { fs::rename(root / (aside[i] + ".studio-1.0"), root / aside[i], code); }
            return problem;
        }
        for (const std::string& name : aside) { context_.log(LogSeverity::Info, name + " is now " + name + ".studio-1.0; the game no longer uses it."); }
        context_.log(LogSeverity::Info, "'" + project.getName() + "' is now a game with C++ behaviours.");
        return {};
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

    StudioBuildJob GameWorkflow::plan(StudioBuildKind kind, std::string& problem) const
    {
        const StudioLanguageAdapter& language = *context_.getLanguage();
        const StudioToolchainReport toolchain = language.probeToolchain({});
        problem = toolchain.available ? language.describeBuildProblem(context_.getProject(), toolchain) : toolchain.problem;
        if (!problem.empty()) { return {}; }
        StudioBuildJob job = language.planBuild(context_.getProject(), toolchain, kind, buildJobs_);
        problem = job.problem;
        return job;
    }

    std::string GameWorkflow::buildCommands() const
    {
        if (!context_.hasProject() || context_.getLanguage() == nullptr) { return {}; }
        std::string problem, text;
        for (const BuildStep& step : plan(StudioBuildKind::Incremental, problem).steps) { text += step.toCommandLine() + "\n"; }
        return problem.empty() ? text : "# " + problem + "\n";
    }

    bool GameWorkflow::build(StudioBuildKind kind)
    {
        if (state_ == State::Building) { return false; }
        if (!context_.hasProject() || context_.getLanguage() == nullptr)
        {
            context_.log(LogSeverity::Error, "The open project is not one whose game Studio can build.");
            return false;
        }
        // The running game holds its own executable; on some systems the linker could not replace it.
        if (state_ != State::Idle) { stop(); }

        std::string problem;
        const StudioBuildJob job = plan(kind, problem);
        debugging_ = kind == StudioBuildKind::Debug;
        diagnostics_ = {};
        lastBuild_.reset();
        if (problem.empty())
        {
            buildDirectory_ = job.buildDirectory;
            if (!build_.start(job, &problem) && problem.empty()) { problem = "the build did not start"; }
        }
        if (!problem.empty())
        {
            context_.log(LogSeverity::Error, "Cannot build: " + problem);
            if (isScenesOnly()) { context_.log(LogSeverity::Info, "Play shows this project's scenes without a build. Game > Make It a C++ Game lets it have code."); }
            lastBuild_ = false;
            return false;
        }
        state_ = State::Building;
        context_.log(LogSeverity::Info, "Building '" + context_.getProject().getName() + "'...");
        return true;
    }

    bool GameWorkflow::play() { return playOrDebug(false); }
    bool GameWorkflow::debug() { return playOrDebug(true); }

    bool GameWorkflow::playOrDebug(bool debug)
    {
        if (state_ == State::Building)
        {
            // The build for the one is not that for the other.
            if (debug != debugging_) { return false; }
            playAfterBuild_ = true;
            return true;
        }
        if (debug && !canDebug())
        {
            context_.log(LogSeverity::Error, "Only a game with C++ code can be debugged.");
            return false;
        }
        // A game that is a program of its own has no scenes.
        const bool scenes = context_.hasProject() && context_.getProject().getKind() != ProjectKind::XnaCompatible;
        if (scenes && context_.getScenePath().empty())
        {
            context_.log(LogSeverity::Warning, "Save the scene before playing: the game reads it from disk.");
            return false;
        }
        if (scenes && context_.getHistory().isDirty() && !context_.saveScene()) { return false; }
        if (isScenesOnly())
        {
            if (state_ != State::Idle) { stop(); }
            const std::string player = scenePlayer();
            if (player.empty()) { context_.log(LogSeverity::Error, "Cannot play: cna-scene-player is not beside Studio."); return false; }
            debugging_ = false;
            return launch(player);
        }
        playAfterBuild_ = build(debug ? StudioBuildKind::Debug : StudioBuildKind::Incremental);
        return playAfterBuild_;
    }

    bool GameWorkflow::package(StudioBuildKind kind)
    {
        if (state_ == State::Building) { return false; }
        if (!isAvailable())
        {
            context_.log(LogSeverity::Error, isScenesOnly() ? "Only a game with C++ behaviours can be finished here. Game > Make It a C++ Game makes this project one."
                                                            : "This project's own CMakeLists.txt says how it is installed; Studio does not know.");
            return false;
        }
        if (context_.getHistory().isDirty() && !context_.saveScene()) { return false; }
        packaging_ = build(kind);
        packaged_ = kind;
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
            // One that a debugger holds cannot hear that it is to end.
            if (debugger_.isHalted()) { debugger_.stop(); }
            player_.stop();
            debugger_.stop();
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
        const fs::path root{context_.getProject().getRootPath()};
        fs::path full = (fs::path{buildDirectory_} / reported).lexically_normal();
        // CMake itself names them from the project.
        if (std::error_code unknown; !fs::exists(full, unknown) && fs::exists(root / reported, unknown)) { full = (root / reported).lexically_normal(); }
        const fs::path inside = full.lexically_relative(root.lexically_normal());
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
        if (packaged && packaged_ != StudioBuildKind::Package)
        {
            // Such a build says nothing of components.
            const std::string page = (std::filesystem::path{context_.getProject().getRootPath()} / (packaged_ == StudioBuildKind::Web ? "dist-web" : "dist-windows")).string();
            if (packaged_ == StudioBuildKind::Windows) { context_.log(LogSeverity::Info, "The game for Windows is in " + page + ". It runs there without CNA Studio."); return; }
            context_.log(LogSeverity::Info, "The page is in " + page + ". Any web server can give it out; a browser does not open it from the disk. To try it: python3 -m http.server -d \"" + page + "\"");
            return;
        }
        if (packaged) { context_.log(LogSeverity::Info, "The game is in " + (std::filesystem::path{context_.getProject().getRootPath()} / "dist").string() + ". It runs without CNA Studio."); }
        context_.refreshGameComponents();
        if (std::exchange(playAfterBuild_, false)) { (void)launch(context_.getLanguage()->builtGame(context_.getProject(), debugging_ ? StudioBuildKind::Debug : StudioBuildKind::Incremental).executable); }
    }

    bool GameWorkflow::launch(const std::string& executable)
    {
        failure_.clear();
        silent_ = false;
        heardAt_.reset();
        stats_ = JsonValue::makeObject();
        profile_.clear();
        PlayerBuild player;
        // An old project may name a renderer this Studio has not got; its program would refuse to start.
        player.backend = isAvailable() ? context_.getProject().getDefaultGraphicsBackend() : std::string{"default"};
        player.executablePath = executable;
        player.arguments = arguments_;
        if (executable.empty()) { failure_ = "the build left no executable"; }
        else if (!player_.start(player, context_.getProject().getFilePath(), context_.getScenePath().empty() ? std::string{} : relativeScenePath(), debugging_ ? &debugged_ : nullptr)) { failure_ = player_.getError(); }
        if (!failure_.empty())
        {
            context_.log(LogSeverity::Error, "Cannot start the game: " + failure_);
            return false;
        }
        state_ = State::Playing;
        context_.log(LogSeverity::Info, (debugging_ ? "Debugging '" : "Playing '") + context_.getProject().getName() + "'.");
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
        if (debugger_.isActive() && breakpointsSent_ != breakpoints_.revision())
        {
            breakpointsSent_ = breakpoints_.revision();
            debugger_.setBreakpoints(breakpoints_);
        }

        const auto now = std::chrono::steady_clock::now();
        // What a debugger holds is silent by right.
        if (heardAt_ && (state_ != State::Playing || debugger_.isHalted())) { heardAt_ = now; }
        for (const StudioMessage& message : player_.poll())
        {
            heardAt_ = now;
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
                case StudioMessageType::ReportFrameStats:
                    stats_ = message.payload;
                    profile_.add(stats_);
                    break;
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
        if (player_.isRunning())
        {
            // It tells of its frames four times a second. Before the first it may have much to load.
            if (!heardAt_ && player_.hasConnected()) { heardAt_ = now; }
            const bool silent = heardAt_ && now - *heardAt_ > std::chrono::seconds{stats_["frame"].isNull() ? 10 : 5};
            if (silent == silent_) { return; }
            silent_ = silent;
            if (silent) { context_.log(LogSeverity::Warning, "The game does not answer. It is busy, or a behaviour never comes back. Stop ends it; Debug and Halt show where it is."); }
            else { context_.log(LogSeverity::Info, "The game answers again."); }
            return;
        }

        silent_ = false;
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
