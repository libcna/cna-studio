// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/PlaySession.hpp"

#include "CNA/Studio/Scene/BuiltinComponents.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace CNA::Gameplay
{
    using Studio::JsonValue;
    using Studio::StudioMessage;
    using Studio::StudioMessageType;

    namespace
    {
        std::string readJson(const std::filesystem::path& path, JsonValue& out)
        {
            std::ifstream stream{path, std::ios::binary};
            if (!stream) { return "cannot read '" + path.generic_string() + "'"; }
            std::ostringstream text;
            text << stream.rdbuf();
            Studio::JsonParseResult parsed = Studio::Json::parse(text.str());
            if (!parsed.succeeded) { return "'" + path.generic_string() + "': " + Studio::Json::describeFailure(text.str(), parsed); }
            out = std::move(parsed.value);
            return {};
        }

        InputSnapshot fromProtocol(const Studio::PlayerInputSnapshot& sent)
        {
            InputSnapshot snapshot;
            snapshot.down.insert(sent.keys.begin(), sent.keys.end());
            if (sent.leftButton) { snapshot.down.insert("MouseLeft"); }
            if (sent.middleButton) { snapshot.down.insert("MouseMiddle"); }
            if (sent.rightButton) { snapshot.down.insert("MouseRight"); }
            snapshot.pointer = {sent.mouseX, sent.mouseY};
            snapshot.wheel = sent.wheel;
            return snapshot;
        }
    }

    PlaySession::PlaySession(std::shared_ptr<const ComponentTypes> types) : types_(std::move(types)) {}

    void PlaySession::report(LogLevel level, const std::string& message) const
    {
        if (log_) { log_(level, message); }
    }

    std::string PlaySession::openProject(const std::string& projectFile)
    {
        JsonValue json;
        const std::filesystem::path path = std::filesystem::absolute(projectFile);
        if (std::string why = readJson(path, json); !why.empty()) { return why; }
        if (!json.isObject()) { return "'" + projectFile + "' is not a project"; }
        projectRoot_ = path.parent_path().generic_string();
        scenes_ = sceneReaderFor(projectRoot_, types_);
        projectName_ = json["name"].asString(path.stem().generic_string());
        startupScene_ = json["startupScene"].asString();
        assetDirectory_ = json["assetDirectory"].asString("Assets");
        layers_.clear();
        for (const JsonValue& layer : json["layers"].getElements()) { layers_.push_back(layer.asString()); }
        separateLayers_.clear();
        for (const JsonValue& pair : json["separateLayers"].getElements())
        {
            if (pair.getElements().size() == 2) { separateLayers_.emplace_back(pair.getElements()[0].asString(), pair.getElements()[1].asString()); }
        }

        if (saveDirectory_.empty()) { saveDirectory_ = saveDirectory(projectName_); }
        progress_ = std::make_shared<Progress>(saveDirectory_);
        settings_ = std::make_shared<Progress>(saveDirectory_, "settings");
        if (settings_->isSaved())
        {
            // Not a reason to refuse the game: it begins with the settings it was made with.
            if (const std::string why = settings_->load(); !why.empty()) { report(LogLevel::Warning, "the settings were not read: " + why); }
        }

        for (const std::string& problem : types_->problems()) { report(LogLevel::Error, problem); }

        assets_.setProjectRoot(projectRoot_);
        const Studio::AssetScanResult scanned = assets_.scan(assetDirectory_, false);
        if (!scanned.succeeded) { return scanned.errorMessage; }
        for (const std::string& warning : scanned.warnings) { report(LogLevel::Warning, warning); }

        const std::filesystem::path inputFile = std::filesystem::path{projectRoot_} / "Settings" / "Input.json";
        if (std::filesystem::exists(inputFile))
        {
            JsonValue input;
            std::string why = readJson(inputFile, input);
            if (why.empty()) { why = inputMap_.loadFromJson(input); }
            if (!why.empty()) { return why; }
        }
        return {};
    }

    std::string PlaySession::openScene(const std::string& relativePath)
    {
        const std::string wanted = relativePath.empty() ? startupScene_ : relativePath;
        if (wanted.empty()) { return "the project has no startup scene"; }

        Studio::ComponentRegistry registry;
        Studio::registerBuiltinComponents(registry);
        for (const ComponentTypeInfo* type : types_->all())
        {
            if (!type->builtIn) { registry.registerComponent(type->descriptor); }
        }
        Studio::SceneDocument scene;
        const std::filesystem::path path = std::filesystem::path{projectRoot_} / wanted;
        const Studio::SceneLoadResult loaded = scene.loadFromFile(path.generic_string(), registry);
        if (!loaded.succeeded) { return "cannot load scene: " + loaded.errorMessage; }

        // What is held stays held: a key that ended one scene is not pressed anew in the next.
        Input input = world_ ? std::move(world_->input()) : Input{};
        world_.reset();
        world_ = std::make_unique<World>(types_, scene.getCoordinates());
        world_->setLogSink(log_);
        world_->setHost(host_);
        world_->setProfiling(profiling_);
        world_->setModelProvider([this](const Uuid& id) { return models_ ? models_(id) : readModels_.get(assets_, id); });
        if (!layers_.empty()) { world_->setDefaultLayer(layers_.front()); }
        for (const auto& [one, other] : separateLayers_) { world_->setLayersCollide(one, other, false); }
        input.setMap(inputMap_);
        input.holdPointer(false);
        world_->input() = std::move(input);
        world_->keepValuesIn(progress_, settings_);
        world_->applyBindings();
        world_->setPrefabFactory(prefabFactoryFor(assets_));
        world_->setSceneReader(scenes_);
        const SceneInstance made = instantiateScene(*world_, scene);
        for (const SceneProblem& problem : made.problems)
        {
            report(problem.kind == SceneProblem::Kind::MissingType ? LogLevel::Error : LogLevel::Warning, problem.message);
        }
        scenePath_ = wanted;
        ++worldRevision_;
        world_->start();
        report(LogLevel::Info, "loaded scene '" + scene.getName() + "' with " + std::to_string(world_->entityCount()) + " entities");
        return {};
    }

    void PlaySession::frame(float elapsedSeconds, InputSnapshot devices)
    {
        if (!world_) { return; }
        if (paused_)
        {
            if (pendingSteps_ <= 0) { return; }
            --pendingSteps_;
            // A step is always the same length, however long the pause was.
            elapsedSeconds = world_->fixedStep();
        }
        if (remoteInput_)
        {
            // What Studio sends is held in addition to the devices, until it sends something else.
            devices.down.insert(remoteInput_->down.begin(), remoteInput_->down.end());
            if (remoteInput_->pointer != Vector2{}) { devices.pointer = remoteInput_->pointer; }
            devices.wheel += std::exchange(remoteInput_->wheel, 0.0f);
        }
        world_->input().update(std::move(devices));
        world_->advance(elapsedSeconds);
        const auto go = [this](const std::string& scene) { if (const std::string why = openScene(scene); !why.empty()) { report(LogLevel::Error, why); } };
        if (std::string next = world_->takeRequestedScene(); !next.empty())
        {
            if (world_->requestedFade() > 0.0f) { if (!fade_ || fade_->opens) { fade_ = Fade{std::move(next), world_->requestedFade()}; } }
            else { fade_.reset(); go(next); }
        }
        if (!fade_) { return; }
        fade_->passed += elapsedSeconds;
        const float share = std::min(fade_->passed / fade_->seconds, 1.0f);
        world_->setCurtain(fade_->opens ? 1.0f - share : share);
        if (share < 1.0f) { return; }
        if (fade_->opens) { fade_.reset(); return; }
        // One picture is shown with the curtain closed before the scene is read: that is the picture that stays on the
        // window while the reading lasts, with whatever the game has put over the curtain.
        if (!fade_->closed) { fade_->closed = true; return; }
        go(fade_->scene);
        fade_->opens = true;
        fade_->passed = 0.0f;
        world_->setCurtain(1.0f);
    }

    StudioMessage PlaySession::readyMessage(const std::string& renderer) const
    {
        StudioMessage message;
        message.type = StudioMessageType::Ready;
        message.payload = JsonValue::makeObject();
        message.payload.set("protocolVersion", JsonValue{Studio::kStudioProtocolVersion});
        message.payload.set("backend", JsonValue{renderer});
        message.payload.set("project", JsonValue{projectName_});
        message.payload.set("scene", JsonValue{scenePath_});
        message.payload.set("entityCount", JsonValue{static_cast<std::int64_t>(world_ ? world_->entityCount() : 0)});
        return message;
    }

    void PlaySession::handle(const StudioMessage& message, Outbox& outbox)
    {
        const auto answer = [&](const char* severity, const std::string& text) {
            outbox.push_back(StudioMessage::makeReportLog(severity, text));
        };
        const JsonValue& payload = message.payload;
        switch (message.type)
        {
            case StudioMessageType::Hello:
                if (const int version = payload["protocolVersion"].asInt(0); version != Studio::kStudioProtocolVersion)
                {
                    answer("error", "this game speaks protocol version " + std::to_string(Studio::kStudioProtocolVersion)
                                        + " and Studio version " + std::to_string(version) + "; rebuild the game");
                }
                break;
            case StudioMessageType::LoadScene:
                if (const std::string why = openScene(payload["scenePath"].asString()); !why.empty()) { answer("error", why); }
                break;
            case StudioMessageType::SetProperty:
            {
                if (!world_) { break; }
                const PropertyType type = Studio::parsePropertyType(payload["valueType"].asString());
                const std::string why = setLiveProperty(*world_, Uuid::parse(payload["entityId"].asString()),
                                                        payload["component"].asString(), payload["property"].asString(),
                                                        PropertyValue::fromJson(payload["value"], type));
                if (!why.empty()) { answer("warn", why); }
                break;
            }
            case StudioMessageType::ReloadAsset:
            {
                const Studio::AssetScanResult scanned = assets_.scan(assetDirectory_, false);
                if (!scanned.succeeded) { answer("error", scanned.errorMessage); break; }
                const Uuid id = Uuid::parse(payload["assetId"].asString());
                readModels_.invalidate(id);
                if (id.isValid() && std::ranges::find(reloaded_, id) == reloaded_.end()) { reloaded_.push_back(id); }
                break;
            }
            case StudioMessageType::Pause: paused_ = true; pendingSteps_ = 0; break;
            case StudioMessageType::Resume: paused_ = false; pendingSteps_ = 0; break;
            case StudioMessageType::StepFrame: if (paused_) { ++pendingSteps_; } break;
            case StudioMessageType::Input: remoteInput_ = fromProtocol(Studio::PlayerInputSnapshot::fromJson(payload)); break;
            case StudioMessageType::Screenshot: screenshots_.push_back({message.requestId, payload["path"].asString()}); break;
            case StudioMessageType::Quit: quit_ = true; break;
            case StudioMessageType::SelectEntity: break;  // Highlighting is the editor's; a game has no overlay.
            default: answer("warn", std::string{"unexpected message '"} + Studio::toString(message.type) + "'"); break;
        }
    }
}
