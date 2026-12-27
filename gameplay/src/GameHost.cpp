// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/AudioPlayer.hpp"
#include "CNA/Gameplay/CnaAccess.hpp"
#include "CNA/Gameplay/ComponentMetadata.hpp"
#include "CNA/Gameplay/Game.hpp"
#include "CNA/Gameplay/PictureSize.hpp"
#include "CNA/Gameplay/PlaySession.hpp"
#include "CNA/Gameplay/SceneRenderer.hpp"
#include "CNA/Gameplay/Ui.hpp"
#include "CNA/Studio/Core/Json.hpp"
#include "CNA/Studio/Assets/ImageDecode.hpp"
#include "CNA/Studio/Core/StudioFileWrite.hpp"
#include "CNA/Studio/RuntimeBridge/MessageChannel.hpp"

#include "CNA/GraphicsRendererSelection.hpp"
#include "CNA/GraphicsRendererType.hpp"
#include "CnaEngine/Graphics/ScreenCapture.hpp"
// To ask an OpenGL driver its name: only where the window library's own headers are at hand and OpenGL draws at all.
// A game for Windows is drawn by Direct3D and built without them.
#if defined(CNA_PLATFORM_SDL3) && !defined(_WIN32) && __has_include(<SDL3/SDL_video.h>)
#    include <SDL3/SDL_messagebox.h>
#    include <SDL3/SDL_video.h>
#    define CNA_HOST_ASKS_OPENGL 1
#endif
#include "CnaEngine/Input/InputNames.hpp"
#include "Microsoft/Xna/Framework/Game.hpp"
#include "Microsoft/Xna/Framework/GameTime.hpp"
#include "Microsoft/Xna/Framework/GameWindow.hpp"
#include "Microsoft/Xna/Framework/Graphics/GraphicsAdapter.hpp"
#include "Microsoft/Xna/Framework/Graphics/GraphicsProfile.hpp"
#include "Microsoft/Xna/Framework/GraphicsDeviceManager.hpp"
#include "Microsoft/Xna/Framework/Input/GamePad.hpp"
#include "Microsoft/Xna/Framework/Input/GamePadState.hpp"
#include "Microsoft/Xna/Framework/Input/Keyboard.hpp"
#include "Microsoft/Xna/Framework/Input/KeyboardState.hpp"
#include "Microsoft/Xna/Framework/Input/Mouse.hpp"
#include "Microsoft/Xna/Framework/Input/MouseState.hpp"
#include "Microsoft/Xna/Framework/Input/TextInputEXT.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#    define WIN32_LEAN_AND_MEAN
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>
#elif defined(__EMSCRIPTEN__)
#    include <emscripten/html5.h>
#else
#    include <cerrno>
#    include <cstring>
#    include <unistd.h>
#endif

namespace CNA::Gameplay
{
    namespace xna = Microsoft::Xna::Framework;
    namespace gfx = Microsoft::Xna::Framework::Graphics;
    using Studio::StudioMessage;
    using Studio::StudioMessageType;

    namespace
    {
        constexpr int kExitUsage = 2;
        constexpr int kExitProject = 3;
        constexpr int kExitGraphics = 4;
        constexpr int kExitException = 5;
        constexpr int kExitScreenshot = 6;

        constexpr const char* kUsage =
            "options:\n"
            "  --project=PATH              the .cnaproject to run; by default the one the executable belongs to\n"
            "  --scene=PATH                a scene of the project instead of its startup scene\n"
            "  --graphics=NAME             the renderer to use, for example OPENGLES3 or SOFTWARE\n"
            "  --size=WxH                  the window's size\n"
            "  --studio-port=N             be controlled by CNA Studio on 127.0.0.1:N\n"
            "  --frames=N                  end after N frames\n"
            "  --lockstep                  every frame lasts one fixed step, whatever the clock says\n"
            "  --headless                  simulate without a window; needs --frames or --studio-port\n"
            "  --screenshot=FILE           write the last frame as PNG; needs --frames\n"
            "  --input-script=FILE         lines of 'FRAME +KEY', 'FRAME -KEY', 'FRAME @X,Y' for the pointer, 'FRAME ~X,Y'\n"
            "                              for the movement of a mouse the game holds, 'FRAME =TEXT', and 'FRAME %AXIS,VALUE'\n"
            "                              for a stick or a trigger of a gamepad\n"
            "  --save-directory=DIR        where the game keeps its settings and saved progress\n"
            "  --dump-world=FILE           write the world's state at the end as JSON\n"
            "  --describe-components=FILE  write the game's component types as JSON and exit\n"
            "  --help\n";

        struct Options
        {
            std::string project, scene, graphics, screenshot, inputScript, dumpWorld, describe, saves;
            std::string title;  ///< Of the window. Said by the game itself, not on the command line.
            int width = 1280, height = 720;
            int port = 0;
            int frames = 0;
            bool lockstep = false, headless = false, help = false;
            std::string error;
        };

        bool number(std::string_view text, int& out, int low, int high)
        {
            const auto [end, code] = std::from_chars(text.data(), text.data() + text.size(), out);
            return code == std::errc{} && end == text.data() + text.size() && out >= low && out <= high;
        }

        Options parse(int argc, char** argv)
        {
            Options options;
            for (int i = 1; i < argc && options.error.empty(); ++i)
            {
                const std::string_view argument{argv[i]};
                const std::size_t equals = argument.find('=');
                const std::string_view name = argument.substr(0, equals);
                const std::string value{equals == std::string_view::npos ? std::string_view{} : argument.substr(equals + 1)};
                const auto wrong = [&] { options.error = "'" + std::string{argument} + "' is not understood"; };
                if (argument == "--help" || argument == "-h") { options.help = true; }
                else if (argument == "--lockstep") { options.lockstep = true; }
                else if (argument == "--headless") { options.headless = true; }
                else if (value.empty()) { wrong(); }
                else if (name == "--project") { options.project = value; }
                else if (name == "--scene") { options.scene = value; }
                else if (name == "--graphics") { options.graphics = value; }
                else if (name == "--screenshot") { options.screenshot = value; }
                else if (name == "--input-script") { options.inputScript = value; }
                else if (name == "--dump-world") { options.dumpWorld = value; }
                else if (name == "--save-directory") { options.saves = value; }
                else if (name == "--describe-components") { options.describe = value; }
                else if (name == "--studio-port") { if (!number(value, options.port, 1, 65535)) { wrong(); } }
                else if (name == "--frames") { if (!number(value, options.frames, 1, 100'000'000)) { wrong(); } }
                else if (name == "--size")
                {
                    const std::size_t x = value.find('x');
                    if (x == std::string::npos || !number(std::string_view{value}.substr(0, x), options.width, 16, 16384)
                        || !number(std::string_view{value}.substr(x + 1), options.height, 16, 16384)) { wrong(); }
                }
                else { wrong(); }
            }
            if (options.error.empty() && !options.screenshot.empty() && (options.frames == 0 || options.headless))
            {
                options.error = "--screenshot needs --frames and a window";
            }
            if (options.error.empty() && options.headless && options.frames == 0 && options.port == 0)
            {
                options.error = "--headless needs --frames or --studio-port";
            }
            return options;
        }

        /**
         * @brief The project the game belongs to: beside the executable or in `Data` there, which is
         * how it ships; else the one whose build directory the executable is in.
         */
        std::string projectBeside(const char* self)
        {
            std::error_code ignored;
#if defined(_WIN32)
            std::wstring named(32768, L'\0');  // The longest path there is.
            named.resize(::GetModuleFileNameW(nullptr, named.data(), static_cast<DWORD>(named.size())));
            std::filesystem::path executable{named};
#else
            std::filesystem::path executable = std::filesystem::read_symlink("/proc/self/exe", ignored);
#endif
            if (ignored || executable.empty()) { executable = std::filesystem::absolute(self, ignored); }
            const std::filesystem::path home = executable.parent_path();
            std::vector<std::filesystem::path> places{home, home / "Data"};
            for (std::filesystem::path above = home.parent_path(); above.has_relative_path(); above = above.parent_path())
            {
                if (std::filesystem::exists(home / "cna-game.json", ignored)) { places.push_back(above); }
            }
            for (const std::filesystem::path& directory : places)
            {
                std::vector<std::string> found;
                for (const auto& entry : std::filesystem::directory_iterator{directory, ignored})
                {
                    if (entry.path().extension() == ".cnaproject") { found.push_back(entry.path().string()); }
                }
                if (found.size() == 1) { return found.front(); }
            }
            return {};
        }

        struct ScriptedKey { std::uint64_t frame; char what; std::string key; };

        std::string readScript(const std::string& path, std::vector<ScriptedKey>& out)
        {
            std::ifstream file{path};
            if (!file) { return "cannot read '" + path + "'"; }
            std::string line;
            for (int row = 1; std::getline(file, line); ++row)
            {
                if (line.empty() || line.front() == '#') { continue; }
                std::istringstream words{line};
                std::uint64_t frame = 0;
                std::string key;
                if (!(words >> frame >> std::ws) || !std::getline(words, key) || key.size() < 2 || !std::string_view{"+-@~=%"}.contains(key[0]) || ((key[0] == '@' || key[0] == '~' || key[0] == '%') && !key.contains(',')))
                {
                    return path + ":" + std::to_string(row) + ": expected 'FRAME +KEY', 'FRAME -KEY', 'FRAME @X,Y', 'FRAME ~X,Y', 'FRAME %AXIS,VALUE' or 'FRAME =TEXT'";
                }
                if (key[0] != '=') { while (!key.empty() && (key.back() == ' ' || key.back() == '\r')) { key.pop_back(); } }
                out.push_back({frame, key[0], key.substr(1)});
            }
            return {};
        }

        /**
         * @brief Seconds for which this thread has worked: what it waits for the graphics card, or for the screen, is not in it.
         *
         * Not the time the drawing takes by the clock: where a driver waits, at which call, is its own affair.
         */
        double threadSeconds()
        {
#if defined(CLOCK_THREAD_CPUTIME_ID)
            timespec spent{};
            if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &spent) == 0) { return static_cast<double>(spent.tv_sec) + static_cast<double>(spent.tv_nsec) * 1.0e-9; }
#endif
            return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        InputSnapshot readDevices(int& wheelBefore, bool& wheelKnown, Vector2& pointer)
        {
            namespace in = xna::Input;
            InputSnapshot snapshot;
            for (const in::Keys key : in::Keyboard::GetState().GetPressedKeys())
            {
                if (const std::string_view name = CnaEngine::Input::KeyName(key); !name.empty()) { snapshot.down.emplace(name); }
            }
            const in::MouseState mouse = in::Mouse::GetState();
            // Held, the mouse tells how far it went, and the pointer is where it was left.
            const Vector2 told{static_cast<float>(mouse.getXProperty()), static_cast<float>(mouse.getYProperty())};
            if (in::Mouse::getIsRelativeMouseModeEXTProperty()) { snapshot.moved = told; } else { pointer = told; }
            snapshot.pointer = pointer;
            if (mouse.getLeftButtonProperty() == in::ButtonState::Pressed) { snapshot.down.emplace("MouseLeft"); }
            if (mouse.getMiddleButtonProperty() == in::ButtonState::Pressed) { snapshot.down.emplace("MouseMiddle"); }
            if (mouse.getRightButtonProperty() == in::ButtonState::Pressed) { snapshot.down.emplace("MouseRight"); }
            const int wheel = mouse.getScrollWheelValueProperty();
            snapshot.wheel = wheelKnown ? static_cast<float>(wheel - wheelBefore) / 120.0f : 0.0f;
            wheelBefore = wheel;
            wheelKnown = true;

            const in::GamePadState pad = in::GamePad::GetState(xna::PlayerIndex::One);
            if (pad.getIsConnectedProperty())
            {
                using B = in::Buttons;
                static constexpr std::pair<B, const char*> kButtons[] = {
                    {B::A, "PadA"}, {B::B, "PadB"}, {B::X, "PadX"}, {B::Y, "PadY"}, {B::Start, "PadStart"}, {B::Back, "PadBack"},
                    {B::LeftShoulder, "PadLeftShoulder"}, {B::RightShoulder, "PadRightShoulder"}, {B::LeftStick, "PadLeftStick"}, {B::RightStick, "PadRightStick"},
                    {B::DPadUp, "PadDPadUp"}, {B::DPadDown, "PadDPadDown"}, {B::DPadLeft, "PadDPadLeft"}, {B::DPadRight, "PadDPadRight"}};
                for (const auto& [button, name] : kButtons) { if (pad.IsButtonDown(button)) { snapshot.down.emplace(name); } }
                snapshot.axes["PadLeftX"] = pad.getThumbSticksProperty().getLeftProperty().X;
                snapshot.axes["PadLeftY"] = pad.getThumbSticksProperty().getLeftProperty().Y;
                snapshot.axes["PadRightX"] = pad.getThumbSticksProperty().getRightProperty().X;
                snapshot.axes["PadRightY"] = pad.getThumbSticksProperty().getRightProperty().Y;
                snapshot.axes["PadLeftTrigger"] = pad.getTriggersProperty().getLeftProperty();
                snapshot.axes["PadRightTrigger"] = pad.getTriggersProperty().getRightProperty();
            }
            return snapshot;
        }

        /** @brief What the windowed and the headless loop share: Studio, scripted keys, the frame count. */
        class GameRun
        {
        public:
            GameRun(std::shared_ptr<const ComponentTypes> types, Options wanted) : options(std::move(wanted)), session(std::move(types))
            {
                session.setLogSink([this](LogLevel level, const std::string& text) { log(level, text); });
            }

            Options options;
            PlaySession session;
            std::uint64_t frames = 0;

            void log(LogLevel level, const std::string& text)
            {
                const char* severity = level == LogLevel::Error ? "error" : level == LogLevel::Warning ? "warn" : "info";
                (level == LogLevel::Info ? std::cout : std::cerr) << "[" << severity << "] " << text << std::endl;
                if (channel_.isConnected()) { channel_.send(StudioMessage::makeReportLog(severity, text)); }
                else if (options.port != 0) { early_.push_back(StudioMessage::makeReportLog(severity, text)); }
            }

            [[nodiscard]] std::string connect()
            {
                if (!options.inputScript.empty())
                {
                    if (std::string why = readScript(options.inputScript, script_); !why.empty()) { return why; }
                }
                session.setProfiling(options.port != 0);
                if (options.port != 0 && !channel_.connect(static_cast<std::uint16_t>(options.port))) { return channel_.getError(); }
                return {};
            }

            /** @brief Tells Studio a few times a second how the game runs. @p drawn is null without a window. */
            void reportStats(const SceneRenderStats* drawn)
            {
                const auto now = std::chrono::steady_clock::now();
                ++framesSince;
                measureFrame(now);
                const double seconds = std::chrono::duration<double>(now - statsSince).count();
                if (seconds < 0.25) { return; }
                StudioMessage message;
                message.type = StudioMessageType::ReportFrameStats;
                message.payload = Studio::JsonValue::makeObject();
                message.payload.set("framesPerSecond", Studio::JsonValue{static_cast<double>(framesSince) / seconds});
                message.payload.set("frame", Studio::JsonValue{static_cast<std::int64_t>(frames)});
                message.payload.set("entities", Studio::JsonValue{static_cast<std::int64_t>(session.world()->entityCount())});
                if (drawn != nullptr)
                {
                    message.payload.set("drawCalls", Studio::JsonValue{static_cast<std::int64_t>(drawn->drawCalls)});
                    message.payload.set("triangles", Studio::JsonValue{static_cast<std::int64_t>(drawn->triangles)});
                }
                message.payload.set("frames", std::exchange(costs, Studio::JsonValue::makeArray()));
                Studio::JsonValue behaviours = Studio::JsonValue::makeArray();
                for (const auto& [type, cost] : std::exchange(behaviourCosts, {}))
                {
                    Studio::JsonValue one = Studio::JsonValue::makeObject();
                    one.set("type", Studio::JsonValue{type});
                    one.set("milliseconds", Studio::JsonValue{rounded(cost.seconds)});
                    one.set("calls", Studio::JsonValue{static_cast<std::int64_t>(cost.calls)});
                    behaviours.append(std::move(one));
                }
                message.payload.set("behaviours", std::move(behaviours));
                send(message);
                framesSince = 0;
                statsSince = now;
            }

            static double rounded(double seconds) { return std::round(seconds * 1.0e6) / 1.0e3; }

            /** @brief Notes the frame that ends @p now: milliseconds of behaviours, physics, effects, drawing, all else, and in all. */
            void measureFrame(std::chrono::steady_clock::time_point now)
            {
                const double whole = std::chrono::duration<double>(now - std::exchange(frameEnded, now)).count();
                const double drawn = std::exchange(drawing, 0.0);
                if (options.port == 0 || session.world() == nullptr) { return; }
                const World::Profile profile = session.world()->takeProfile();
                double behaviours = 0.0;
                for (const auto& [type, cost] : profile.behaviours)
                {
                    behaviours += cost.seconds;
                    World::Cost& sum = behaviourCosts[type];
                    sum.seconds += cost.seconds;
                    sum.calls += cost.calls;
                }
                const double other = std::max(0.0, std::exchange(updating, 0.0) - behaviours - profile.physics - profile.effects);
                Studio::JsonValue one = Studio::JsonValue::makeArray();
                for (const double seconds : {behaviours, profile.physics, profile.effects, drawn, other, whole}) { one.append(Studio::JsonValue{rounded(seconds)}); }
                costs.append(std::move(one));
            }

            double updating = 0.0;  ///< Seconds of this frame, behaviours and physics included.
            double drawing = 0.0;
            std::chrono::steady_clock::time_point frameEnded = std::chrono::steady_clock::now();
            Studio::JsonValue costs = Studio::JsonValue::makeArray();
            std::map<std::string, World::Cost> behaviourCosts;

            int framesSince = 0;
            std::chrono::steady_clock::time_point statsSince = std::chrono::steady_clock::now();

            /** @return False when the game should end: Studio asked, or is gone. */
            bool pump(const std::string& renderer)
            {
                if (options.port == 0) { return !session.shouldQuit(); }
                const std::vector<StudioMessage> incoming = channel_.poll();
                if (channel_.isConnected() && !announced_)
                {
                    announced_ = true;
                    channel_.send(session.readyMessage(renderer));
                    for (const StudioMessage& message : std::exchange(early_, {})) { channel_.send(message); }
                }
                PlaySession::Outbox outbox;
                for (const StudioMessage& message : incoming) { session.handle(message, outbox); }
                for (const StudioMessage& message : outbox) { channel_.send(message); }
                if (channel_.getState() == Studio::ChannelState::Failed)
                {
                    std::cout << "[info] CNA Studio is gone; ending" << std::endl;
                    return false;
                }
                return !session.shouldQuit();
            }

            void addScript(InputSnapshot& snapshot)
            {
                for (const ScriptedKey& key : script_)
                {
                    if (key.frame != frames) { continue; }
                    if (key.what == '+') { held_.insert(key.key); }
                    else if (key.what == '-') { held_.erase(key.key); }
                    else if (key.what == '=') { snapshot.typed += key.key; }
                    else if (key.what == '%') { axes_[key.key.substr(0, key.key.find(','))] = std::strtof(key.key.c_str() + key.key.find(',') + 1, nullptr); }
                    else
                    {
                        const Vector2 place{std::strtof(key.key.c_str(), nullptr), std::strtof(key.key.c_str() + key.key.find(',') + 1, nullptr)};
                        if (key.what == '~') { snapshot.moved = place; } else { pointer_ = place; }
                    }
                }
                snapshot.down.insert(held_.begin(), held_.end());
                for (const auto& [axis, value] : axes_) { snapshot.axes[axis] = value; }
                if (pointer_) { snapshot.pointer = *pointer_; }
            }

            void send(const StudioMessage& message) { if (channel_.isConnected()) { channel_.send(message); } }

            void answerScreenshot(const PlaySession::ScreenshotRequest& request, const std::string& error)
            {
                StudioMessage reply;
                reply.type = StudioMessageType::ScreenshotReady;
                reply.requestId = request.id;
                reply.payload = Studio::JsonValue::makeObject();
                reply.payload.set("path", Studio::JsonValue{request.path});
                reply.payload.set("written", Studio::JsonValue{error.empty()});
                if (!error.empty()) { reply.payload.set("error", Studio::JsonValue{error}); }
                send(reply);
            }

            [[nodiscard]] bool isLastFrame() const { return options.frames > 0 && frames >= static_cast<std::uint64_t>(options.frames); }

            /** @return The exit code for what is left to write. */
            int finish()
            {
                if (options.dumpWorld.empty() || session.world() == nullptr) { return 0; }
                const std::string text = Studio::Json::write(describeWorld(*session.world()));
                std::ofstream file{options.dumpWorld, std::ios::binary};
                file << text << '\n';
                if (file.flush()) { return 0; }
                std::cerr << "[error] cannot write '" << options.dumpWorld << "'" << std::endl;
                return kExitProject;
            }

        private:
            Studio::MessageChannel channel_;
            std::vector<StudioMessage> early_;  ///< Said before Studio was listening.
            bool announced_ = false;
            std::vector<ScriptedKey> script_;
            std::map<std::string, float> axes_;  ///< Where a script has left the sticks and the triggers.
            std::set<std::string, std::less<>> held_;
            std::optional<Vector2> pointer_;
        };

        class SceneGame final : public xna::Game, public GameHost
        {
        public:
            explicit SceneGame(GameRun& run) : run_(run), graphics_(this)
            {
                // CNA keeps every picture and every mesh once more in memory, to give them to the graphics card again
                // should it lose them. OpenGL does not lose them; a page in a browser that does asks to be loaded anew;
                // and for a large game the copies are most of what it takes. Direct3D 9 does lose them.
                if (CNA::GraphicsRendererSelection::GetSelected() != CNA::GraphicsRendererType::DirectX9) { getGraphicsDeviceProperty().SetContextRecoveryEnabled(false); }
                graphics_.setGraphicsProfileProperty(gfx::GraphicsProfile::HiDef);
                graphics_.setPreferredDepthStencilFormatProperty(gfx::DepthFormat::Depth24Stencil8);  // For what wet ground mirrors.
                graphics_.setPreferredBackBufferWidthProperty(run.options.width);
                graphics_.setPreferredBackBufferHeightProperty(run.options.height);
                graphics_.setSynchronizeWithVerticalRetraceProperty(!run.options.lockstep);
                // The world has a fixed step of its own; the loop hands it the time that passed.
                setIsFixedTimeStepProperty(false);
                setIsMouseVisibleProperty(true);
                getWindowProperty().setTitleProperty(run.options.title.empty() ? run.session.projectName() : run.options.title);
                getWindowProperty().setAllowUserResizingProperty(true);
                run.session.setHost(static_cast<GameHost*>(this));
            }
            ~SceneGame() override
            {
                xna::Input::TextInputEXT::TextInput = nullptr;
                run_.session.setHost(nullptr);
            }

            int exitCode = 0;

            [[nodiscard]] xna::Game& game() override { return *this; }
            [[nodiscard]] gfx::GraphicsDevice& graphicsDevice() override { return getGraphicsDeviceProperty(); }
            [[nodiscard]] gfx::Texture2D* texture(const AssetRef& asset) override { return renderer_ ? renderer_->texture(asset.id) : nullptr; }
            void onDraw(Behaviour& owner, DrawPass pass) override { passes_.push_back({owner.entity().handle(), &owner, std::move(pass)}); }

        protected:
            void LoadContent() override
            {
                const std::string active{CNA::getGraphicsRendererName(CNA::GraphicsRendererSelection::GetActive())};
                if (!run_.options.graphics.empty() && active != run_.options.graphics)
                {
                    run_.log(LogLevel::Error, "asked for the renderer " + run_.options.graphics + " and got " + active);
                    fail(kExitGraphics);
                    return;
                }
                renderer_name_ = active;
                // Which driver draws: a game that is slow on a good machine is often drawn by none, on the processor.
                if (CNA::GraphicsRendererSelection::GetActive() != CNA::GraphicsRendererType::Software)
                {
                    // Asked of the driver itself, through the window's library: the renderer keeps its own table of OpenGL to itself.
                    std::string driver;
#if defined(CNA_HOST_ASKS_OPENGL)
                    using GetString = const unsigned char* (*)(unsigned int);
                    if (const auto ask = reinterpret_cast<GetString>(SDL_GL_GetProcAddress("glGetString")))
                    {
                        constexpr unsigned int kRenderer = 0x1F01;  // GL_RENDERER
                        if (const unsigned char* text = ask(kRenderer)) { driver = reinterpret_cast<const char*>(text); }
                    }
#endif
                    drawn_by_ = active + (driver.empty() ? std::string{} : ": " + driver);
                    run_.log(LogLevel::Info, "drawn by " + drawn_by_);
                    if (driver.find("llvmpipe") != std::string::npos || driver.find("softpipe") != std::string::npos || driver.find("SwiftShader") != std::string::npos)
                    {
                        run_.log(LogLevel::Warning, "no graphics card draws this: the driver named is one that draws on the processor, and the game will be slow");
                    }
                }
                else
                {
                    drawn_by_ = active + ", on the processor";
                    run_.log(LogLevel::Info, "drawn by " + drawn_by_);
                }
                showIcon();
                renderer_ = std::make_unique<SceneRenderer>(getGraphicsDeviceProperty(), run_.session.assets());
                run_.session.setModelProvider(renderer_->meshes());
                audio_ = std::make_unique<AudioPlayer>(run_.session.assets());
                // Here rather than before the window: a behaviour's onInitialize may create resources.
                if (const std::string why = run_.session.openScene(run_.options.scene); !why.empty())
                {
                    run_.log(LogLevel::Error, why);
                    fail(kExitProject);
                    return;
                }
                revision_ = run_.session.worldRevision();
                xna::Input::TextInputEXT::TextInput = [this](SharpRuntime::charcs unit) { write(static_cast<char16_t>(unit)); };
                Game::LoadContent();
            }

            void Update(xna::GameTime& time) override
            {
                const auto from = std::chrono::steady_clock::now();
                if (exitCode != 0 || !run_.pump(renderer_name_)) { Exit(); return; }
                for (const Uuid& asset : run_.session.takeReloadedAssets()) { renderer_->invalidate(asset); }

                InputSnapshot devices;
                // A script replaces the devices: what the machine's mouse does must not change a test.
                if (run_.options.inputScript.empty() && getIsActiveProperty()) { devices = readDevices(wheel_, wheelKnown_, pointer_); }
#if defined(__EMSCRIPTEN__)
                // SDL gives the movement in the window's own points, of which a page twice as wide as the window has half as many for
                // the same way of the mouse: on a large page one would turn slowly. As the page has it, it is the same everywhere.
                double wide = 0.0, high = 0.0;
                const xna::Rectangle window = getWindowProperty().getClientBoundsProperty();
                if (window.Width > 0 && window.Height > 0 && emscripten_get_element_css_size("#canvas", &wide, &high) == EMSCRIPTEN_RESULT_SUCCESS)
                {
                    devices.moved = {devices.moved.x * static_cast<float>(wide / window.Width), devices.moved.y * static_cast<float>(high / window.Height)};
                }
#endif
                moved_ = moved_ + devices.moved;
                devices.typed = std::exchange(typed_, {});
                run_.addScript(devices);
                const auto& surface = getGraphicsDeviceProperty().getViewportProperty();
                devices.surface = {static_cast<float>(surface.getWidthProperty()), static_cast<float>(surface.getHeightProperty())};
                const double elapsed = time.getElapsedGameTimeProperty().getTotalSecondsProperty();
                const float seconds = run_.options.lockstep ? World::kDefaultFixedStep : static_cast<float>(std::clamp(elapsed, 0.0, 0.25));
                run_.session.frame(seconds, std::move(devices));
                if (run_.session.worldRevision() != revision_)
                {
                    revision_ = run_.session.worldRevision();
                    seen_ = false;
                    passes_.clear();
                    audio_->changeScene(*run_.session.world());
                }
                // Asked for only while a text is written: on a telephone this brings the keyboard up.
                if (const bool typing = run_.session.world()->ui().isTyping(); typing != typing_)
                {
                    typing_ = typing;
                    if (typing) { xna::Input::TextInputEXT::StartTextInput(); } else { xna::Input::TextInputEXT::StopTextInput(); }
                }
                serveDevices(run_.session.world()->input());
                serveScreen(*run_.session.world());
                reportScreen();
                const auto& size = getGraphicsDeviceProperty().getViewportProperty();
                const ViewCamera camera = gameView(*run_.session.world(), aspectOf(size));
                audio_->setPaused(run_.session.isPaused());
                // The first picture of a scene waits for its models and textures, which may take seconds: nothing of the scene is
                // heard before it is seen. What is asked for until then is played with it, and music that goes on goes on.
                if (seen_) { audio_->update(*run_.session.world(), camera, seconds); }
                else { audio_->prepare(*run_.session.world()); }
                for (const std::string& text : renderer_->takeProblems()) { run_.log(LogLevel::Warning, text); }
                for (const std::string& text : audio_->takeProblems()) { run_.log(LogLevel::Warning, text); }
                Game::Update(time);
                run_.updating += std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
            }

            /**
             * @brief Fills the screen when the player's setting "fullscreen" says so, and lets F11 and Alt+Enter change it.
             *
             * The whole screen as the desktop has it, without changing the mode of the display. Not where a script
             * plays: a test keeps the size it asked for.
             */
            void serveScreen(World& world)
            {
                if (!run_.options.inputScript.empty() || run_.options.screenshot.size() > 0) { return; }
                const Input& input = world.input();
                const bool alt = input.raw().down.contains("LeftAlt") || input.raw().down.contains("RightAlt");
                const bool asked = (input.raw().down.contains("F11") && !input.rawBefore().down.contains("F11"))
                                   || (alt && input.raw().down.contains("Enter") && !input.rawBefore().down.contains("Enter"));
                Progress& settings = world.settings();
                if (asked)
                {
                    settings.set("fullscreen", Studio::JsonValue{!settings.flag("fullscreen")});
                    (void)settings.save();
                }
                const bool wanted = settings.flag("fullscreen");
#if defined(_WIN32)
                // A window without a frame over the whole desktop, and not Direct3D 9's exclusive mode: that one changes the
                // window behind the back of the library that owns it. Under Wine the window then stayed as small as it was,
                // while everybody took it for the whole screen, the pointer too.
                const bool now = getWindowProperty().getIsBorderlessEXTProperty();
#else
                const bool now = graphics_.getIsFullScreenProperty();
#endif
                if (wanted == now) { return; }
                int wide = run_.options.width, high = run_.options.height;
                if (wanted)
                {
                    const gfx::DisplayMode desktop = gfx::GraphicsAdapter::getDefaultAdapterProperty().getCurrentDisplayModeProperty();
                    if (desktop.getWidthProperty() > 0 && desktop.getHeightProperty() > 0) { wide = desktop.getWidthProperty(); high = desktop.getHeightProperty(); }
                }
                graphics_.setPreferredBackBufferWidthProperty(wide);
                graphics_.setPreferredBackBufferHeightProperty(high);
#if defined(_WIN32)
                getWindowProperty().setIsBorderlessEXTProperty(wanted);
#else
                graphics_.setIsFullScreenProperty(wanted);
#endif
                graphics_.ApplyChanges();
            }

            /**
             * @brief For whoever asks why the pointer or the whole screen is wrong on a machine: with CNA_GAME_SCREEN_STATS=N
             * in the environment, every N frames how large the window, the picture and the desktop are, where the pointer is, and how far
             * the mouse has gone in all while the game held it.
             */
            void reportScreen()
            {
                static const int every = [] { const char* asked = std::getenv("CNA_GAME_SCREEN_STATS"); return asked != nullptr ? std::atoi(asked) : 0; }();
                if (every <= 0 || run_.frames % every != 0) { return; }
                const auto by = [](int wide, int high) { return std::to_string(wide) + "x" + std::to_string(high); };
                const xna::Rectangle window = getWindowProperty().getClientBoundsProperty();
                const auto& view = getGraphicsDeviceProperty().getViewportProperty();
                const auto& buffer = getGraphicsDeviceProperty().getPresentationParametersProperty();
                const gfx::DisplayMode desktop = gfx::GraphicsAdapter::getDefaultAdapterProperty().getCurrentDisplayModeProperty();
                run_.log(LogLevel::Info, "frame " + std::to_string(run_.frames) + ": window " + by(window.Width, window.Height) + ", back buffer " + by(buffer.getBackBufferWidthProperty(), buffer.getBackBufferHeightProperty())
                                             + ", viewport " + by(view.getWidthProperty(), view.getHeightProperty()) + ", desktop " + by(desktop.getWidthProperty(), desktop.getHeightProperty())
                                             + (run_.session.world()->settings().flag("fullscreen") ? ", fullscreen" : ", in a window") + (getIsActiveProperty() ? "" : ", not active")
                                             + ", pointer " + std::to_string(static_cast<int>(pointer_.x)) + "," + std::to_string(static_cast<int>(pointer_.y))
                                             + ", held mouse moved " + std::to_string(static_cast<int>(moved_.x)) + "," + std::to_string(static_cast<int>(moved_.y)));
            }

            /** @brief Holds the pointer and shakes the gamepad as the game wants. Studio's pause, and another window, get both back. */
            void serveDevices(Input& input)
            {
                namespace in = xna::Input;
                const bool mine = getIsActiveProperty() && !run_.session.isPaused() && run_.options.inputScript.empty();
                if (const bool hold = mine && input.holdsPointer(); hold != in::Mouse::getIsRelativeMouseModeEXTProperty()) { in::Mouse::setIsRelativeMouseModeEXTProperty(hold); }
                const auto now = std::chrono::steady_clock::now();
                if (const auto wanted = input.takeRumble(); wanted && mine)
                {
                    (void)in::GamePad::SetVibration(xna::PlayerIndex::One, wanted->heavy, wanted->light);
                    stillAt_ = now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<float>{wanted->seconds});
                }
                if (stillAt_ && (now >= *stillAt_ || !mine))
                {
                    (void)in::GamePad::SetVibration(xna::PlayerIndex::One, 0.0f, 0.0f);
                    stillAt_.reset();
                }
            }

            void Draw(const xna::GameTime& time) override
            {
                if (exitCode != 0 || run_.session.world() == nullptr) { return; }
                const auto from = std::chrono::steady_clock::now();
                const World& world = *run_.session.world();
                gfx::GraphicsDevice& device = getGraphicsDeviceProperty();
                const ViewCamera camera = gameView(world, aspectOf(device.getViewportProperty()));
                // The player's setting "reflections": 0 spares the second drawing that wet streets ask for.
                renderer_->setReflections(run_.session.world()->settings().integer("reflections", 1) != 0);
                renderer_->prepare(world, camera);
                const auto prepared = std::chrono::steady_clock::now();
                // The player's setting "renderScale": below one the scene is drawn that much smaller and stretched over
                // the window, and what lies on the window is drawn afterwards as sharp as ever. A machine whose graphics
                // card is slow at filling a large screen gains with the square of it. At 0 it is found out from how the card keeps up.
                const float asked = static_cast<float>(run_.session.world()->settings().number("renderScale", 1.0));
                const float scale = asked > 0.0f ? std::clamp(asked, 0.3f, 1.0f) : fittingScale();
                if (scale < 0.99f)
                {
                    const gfx::Viewport whole = device.getViewportProperty();
                    const int wide = std::max(static_cast<int>(static_cast<float>(whole.getWidthProperty()) * scale), 64), high = std::max(static_cast<int>(static_cast<float>(whole.getHeightProperty()) * scale), 36);
                    if (!small_ || small_->getWidthProperty() != wide || small_->getHeightProperty() != high)
                    {
                        small_ = std::make_unique<gfx::RenderTarget2D>(device, wide, high, false, gfx::SurfaceFormat::Color, gfx::DepthFormat::Depth24Stencil8);
                    }
                    device.SetRenderTarget(small_.get());
                    device.Clear(toXna(camera.clearColor));
                    stats_ = renderer_->draw(world, camera, false);
                    device.SetRenderTarget(static_cast<gfx::RenderTarget2D*>(nullptr));
                    renderer_->stretch(*small_);
                    renderer_->drawInterface(world);
                }
                else
                {
                    device.Clear(toXna(camera.clearColor));
                    stats_ = renderer_->draw(world, camera);
                }
                drawPasses(world, camera);
                const auto drawn = std::chrono::steady_clock::now();
                run_.drawing += std::chrono::duration<double>(drawn - from).count();
                if (run_.session.world()->drawnBy().empty()) { run_.session.world()->setDrawnBy(drawn_by_); }
                run_.session.world()->noteDrawing(std::chrono::duration<double>(drawn - from).count(), stats_.drawCalls, stats_.triangles);
                // For whoever asks why a game is slow: with CNA_GAME_FRAME_STATS=N in the environment, every N frames what
                // the last one cost to get ready and to draw, and how much there was of it. It costs nothing unasked.
                static const int every = [] { const char* asked = std::getenv("CNA_GAME_FRAME_STATS"); return asked != nullptr ? std::atoi(asked) : 0; }();
                if (every > 0 && run_.frames % every == 0)
                {
                    const auto ms = [](auto span) { char text[16]; std::snprintf(text, sizeof text, "%.2f", std::chrono::duration<double, std::milli>(span).count()); return std::string{text}; };
                    run_.log(LogLevel::Info, "frame " + std::to_string(run_.frames) + " at " + std::to_string(static_cast<int>(std::lround(scale * 100.0f))) + " %: ready in " + ms(prepared - from) + " ms, drawn in " + ms(drawn - prepared) + " ms; " + std::to_string(stats_.drawCalls) + " draw calls (" + std::to_string(stats_.mirrorDraws) + " for what is mirrored), "
                                                 + std::to_string(stats_.meshes) + " meshes, " + std::to_string(stats_.hidden) + " more hidden by walls, " + std::to_string(stats_.triangles) + " triangles, " + std::to_string(stats_.lights) + " lights, " + std::to_string(stats_.shadowCasters) + " shadow casters of " + std::to_string(stats_.shadowTriangles) + " triangles; of getting ready, finding what is seen "
                                                 + std::to_string(stats_.collecting).substr(0, 5) + " ms, lights " + std::to_string(stats_.lighting).substr(0, 5) + " ms, shadows " + std::to_string(stats_.shadowing).substr(0, 5) + " ms");
                    run_.log(LogLevel::Info, "most triangles: " + renderer_->heaviest(12));
                    run_.log(LogLevel::Info, "most draws: " + renderer_->heaviest(400, true));
                }

                ++run_.frames;
                seen_ = true;
                for (const PlaySession::ScreenshotRequest& request : run_.session.takeScreenshotRequests())
                {
                    run_.answerScreenshot(request, capture(request.path));
                }
                run_.reportStats(&stats_);
                if (run_.isLastFrame())
                {
                    if (!run_.options.screenshot.empty())
                    {
                        if (const std::string why = capture(run_.options.screenshot); !why.empty())
                        {
                            run_.log(LogLevel::Error, "no screenshot: " + why);
                            fail(kExitScreenshot);
                        }
                    }
                    Exit();
                }
                Game::Draw(time);
            }

        private:
            struct Pass { EntityHandle entity; const Behaviour* owner; DrawPass draw; };

            /** @brief How large a picture this machine draws in time. A run whose time is not the clock's always has the whole of it. */
            float fittingScale()
            {
                if (run_.options.lockstep) { return 1.0f; }
                const auto now = std::chrono::steady_clock::now();
                const double busy = threadSeconds();
                if (pictureAt_ != std::chrono::steady_clock::time_point{}) { pictureSize_.took(std::chrono::duration<double>(now - pictureAt_).count(), busy - busyAt_); }
                pictureAt_ = now;
                busyAt_ = busy;
                return pictureSize_.scale();
            }

            static float aspectOf(const gfx::Viewport& view)
            {
                return view.getHeightProperty() > 0 ? static_cast<float>(view.getWidthProperty()) / static_cast<float>(view.getHeightProperty()) : 1.0f;
            }

            void fail(int code) { exitCode = code; Exit(); }

            /** @brief Gives the window the picture that lies beside the project, if there is one. A game for Windows has it in its program. */
            void showIcon()
            {
#if defined(CNA_HOST_ASKS_OPENGL) && !defined(__EMSCRIPTEN__)
                std::filesystem::path beside{run_.options.project};
                if (!std::filesystem::is_directory(beside)) { beside = beside.parent_path(); }
                const std::filesystem::path file = beside / "Icon.png";
                if (std::error_code none; !std::filesystem::is_regular_file(file, none)) { return; }
                Studio::StudioImageDecodeResult read = Studio::studioDecodeImageFile(file.string());
                int count = 0;
                SDL_Window** windows = SDL_GetWindows(&count);
                SDL_Surface* picture = read.error.empty()
                    ? SDL_CreateSurfaceFrom(static_cast<int>(read.image.width), static_cast<int>(read.image.height), SDL_PIXELFORMAT_RGBA32, read.image.pixels.data(), static_cast<int>(read.image.width * Studio::StudioDecodedImage::kChannels))
                    : nullptr;
                if (picture == nullptr) { run_.log(LogLevel::Warning, "the window has no icon: " + (read.error.empty() ? std::string{SDL_GetError()} : read.error)); }
                for (int i = 0; picture != nullptr && windows != nullptr && i < count; ++i) { (void)SDL_SetWindowIcon(windows[i], picture); }
                SDL_DestroySurface(picture);
                SDL_free(windows);
#endif
            }

            /** @brief Adds a unit of UTF-16 to what was typed, in UTF-8. */
            void write(char16_t unit)
            {
                char32_t character = unit;
                if (unit >= 0xD800 && unit < 0xDC00) { surrogate_ = unit; return; }
                if (unit >= 0xDC00 && unit < 0xE000)
                {
                    if (surrogate_ == 0) { return; }
                    character = 0x10000 + ((static_cast<char32_t>(surrogate_) - 0xD800) << 10) + (static_cast<char32_t>(unit) - 0xDC00);
                }
                surrogate_ = 0;
                const auto more = [&](int shift) { typed_ += static_cast<char>(0x80 | ((character >> shift) & 0x3F)); };
                if (character < 0x80) { typed_ += static_cast<char>(character); }
                else if (character < 0x800) { typed_ += static_cast<char>(0xC0 | (character >> 6)); more(0); }
                else if (character < 0x10000) { typed_ += static_cast<char>(0xE0 | (character >> 12)); more(6); more(0); }
                else { typed_ += static_cast<char>(0xF0 | (character >> 18)); more(12); more(6); more(0); }
            }

            void drawPasses(const World& world, const ViewCamera& camera)
            {
                std::erase_if(passes_, [&](const Pass& pass) {
                    const Entity* entity = world.find(pass.entity);
                    return entity == nullptr || std::ranges::none_of(entity->components(), [&](const auto& component) { return component.get() == pass.owner; });
                });
                gfx::GraphicsDevice& device = getGraphicsDeviceProperty();
                for (const Pass& pass : passes_)
                {
                    if (!pass.owner->isActive()) { continue; }
                    const gfx::BlendState blend = device.getBlendStateProperty();
                    const gfx::DepthStencilState depth = device.getDepthStencilStateProperty();
                    const gfx::RasterizerState rasterizer = device.getRasterizerStateProperty();
                    const gfx::Viewport viewport = device.getViewportProperty();
                    std::vector<gfx::SamplerState> samplers;
                    for (int i = 0; i < 5; ++i) { samplers.push_back(device.getSamplerStatesProperty()[i]); }
                    try { pass.draw(device, camera); }
                    catch (const std::exception& error)
                    {
                        run_.log(LogLevel::Error, "a draw pass of '" + pass.owner->entity().name() + "' failed: " + error.what());
                    }
                    device.SetRenderTarget(static_cast<gfx::RenderTarget2D*>(nullptr));
                    device.setViewportProperty(viewport);
                    device.setBlendStateProperty(blend);
                    device.setDepthStencilStateProperty(depth);
                    device.setRasterizerStateProperty(rasterizer);
                    for (int i = 0; i < 5; ++i) { device.getSamplerStatesProperty()[i] = samplers[static_cast<std::size_t>(i)]; }
                }
            }

            std::string capture(const std::string& path)
            {
                CnaEngine::Graphics::CaptureOptions options;
                options.path = path;
                options.opaque = true;
                // The picture is written from the copy a texture keeps in memory, which this host has told the device
                // to do without: for this one texture it is kept.
                gfx::GraphicsDevice& device = getGraphicsDeviceProperty();
#if !defined(_WIN32)
                device.SetContextRecoveryEnabled(true);
#endif
                const auto result = CnaEngine::Graphics::CaptureBackBuffer(device, options);
#if !defined(_WIN32)
                device.SetContextRecoveryEnabled(false);
#endif
                return result.success ? std::string{} : result.error.empty() ? "the frame could not be read" : result.error;
            }

            GameRun& run_;
            xna::GraphicsDeviceManager graphics_;
            std::string renderer_name_;
            std::string drawn_by_;  ///< The renderer and the driver's name, for the world to tell the game.
            std::unique_ptr<SceneRenderer> renderer_;
            std::unique_ptr<AudioPlayer> audio_;
            std::vector<Pass> passes_;
            std::uint64_t revision_ = 0;
            bool seen_ = false;  ///< Whether a picture of the scene has been drawn.
            SceneRenderStats stats_;
            std::unique_ptr<gfx::RenderTarget2D> small_;  ///< What the scene is drawn into when the player asked for it smaller than the window.
            std::string typed_;
            char16_t surrogate_ = 0;
            bool typing_ = false;
            Vector2 pointer_;
            Vector2 moved_;  ///< How far the mouse has gone in all while the game held it: for `reportScreen`.
            PictureSize pictureSize_;
            std::chrono::steady_clock::time_point pictureAt_;
            double busyAt_ = 0.0;
            std::optional<std::chrono::steady_clock::time_point> stillAt_;  ///< When the gamepad is to be still again.
            int wheel_ = 0;
            bool wheelKnown_ = false;
        };

        /**
         * @brief Starts this program anew with a renderer that works anywhere, as one that was chosen cannot be changed.
         * @return What it ended with; nothing when it could not be started.
         */
        std::optional<int> startAgainWith([[maybe_unused]] const std::string& renderer, [[maybe_unused]] char** argv)
        {
#if defined(__EMSCRIPTEN__)
            return std::nullopt;
#elif defined(_WIN32)
            std::wstring command = std::wstring{::GetCommandLineW()} + L" --graphics=" + std::wstring{renderer.begin(), renderer.end()};
            STARTUPINFOW how{};
            how.cb = sizeof how;
            PROCESS_INFORMATION made{};
            if (::CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &how, &made) == 0) { return std::nullopt; }
            ::CloseHandle(made.hThread);
            ::WaitForSingleObject(made.hProcess, INFINITE);
            DWORD code = 1;
            ::GetExitCodeProcess(made.hProcess, &code);
            ::CloseHandle(made.hProcess);
            return static_cast<int>(code);
#else
            std::vector<char*> arguments;
            for (char** argument = argv; *argument != nullptr; ++argument) { arguments.push_back(*argument); }
            std::string chosen = "--graphics=" + renderer;
            arguments.push_back(chosen.data());
            arguments.push_back(nullptr);
            // The same process from here on, if it comes back it did not work.
            ::execv("/proc/self/exe", arguments.data());
            std::cerr << "[error] " << std::strerror(errno) << std::endl;
            return std::nullopt;
#endif
        }

        /**
         * @brief Another renderer of this build that shows what it draws, for where the one that was chosen cannot draw.
         * @return Its name; nothing when the build has no other.
         */
        std::string otherRendererWithAWindow()
        {
            using Type = CNA::GraphicsRendererType;
            const Type tried = CNA::GraphicsRendererSelection::IsLatched() ? CNA::GraphicsRendererSelection::GetActive() : CNA::GraphicsRendererSelection::GetSelected();
            for (const Type type : CNA::GraphicsRendererSelection::GetAvailable())
            {
                // These three draw into memory or not at all: with them a game is heard and never seen.
                if (type != tried && type != Type::Software && type != Type::Headless && type != Type::Stub) { return std::string{CNA::getGraphicsRendererName(type)}; }
            }
            return {};
        }

        /** @brief Says why there is no game in a window of its own: whoever started it with a click has no console to read. */
        void tellPlayer([[maybe_unused]] const std::string& title, [[maybe_unused]] const std::string& text)
        {
#if defined(_WIN32)
            const auto wide = [](const std::string& utf8) {
                std::wstring out(static_cast<std::size_t>(::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0)), L'\0');
                ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), static_cast<int>(out.size()));
                return out;
            };
            ::MessageBoxW(nullptr, wide(text).c_str(), wide(title).c_str(), MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
#elif defined(CNA_HOST_ASKS_OPENGL)
            (void)SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), text.c_str(), nullptr);
#endif
        }

        int runHeadless(GameRun& run)
        {
            if (const std::string why = run.session.openScene(run.options.scene); !why.empty())
            {
                run.log(LogLevel::Error, why);
                return kExitProject;
            }
            auto last = std::chrono::steady_clock::now();
            while (run.pump("none") && !run.isLastFrame())
            {
                for (const PlaySession::ScreenshotRequest& request : run.session.takeScreenshotRequests())
                {
                    run.answerScreenshot(request, "the game runs without a window");
                }
                InputSnapshot devices;
                run.addScript(devices);
                const auto now = std::chrono::steady_clock::now();
                const float measured = std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.25f);
                last = now;
                run.session.frame(run.options.lockstep ? World::kDefaultFixedStep : measured, std::move(devices));
                run.updating += std::chrono::duration<double>(std::chrono::steady_clock::now() - now).count();
                ++run.frames;
                run.reportStats(nullptr);
                if (!run.options.lockstep) { std::this_thread::sleep_for(std::chrono::milliseconds{8}); }
            }
            return run.finish();
        }
    }

    int runGame(std::shared_ptr<const ComponentTypes> types, int argc, char** argv, const GameInfo& info)
    {
        Options options = parse(argc, argv);
        options.title = info.title;
        if (options.help) { std::cout << kUsage; return 0; }
        if (!options.error.empty()) { std::cerr << options.error << "\n" << kUsage; return kExitUsage; }

        if (!options.describe.empty())
        {
            for (const std::string& problem : types->problems()) { std::cerr << "[error] " << problem << "\n"; }
            if (!types->problems().empty()) { return kExitProject; }
            std::ofstream file{options.describe, std::ios::binary};
            file << Studio::Json::write(componentMetadataToJson(*types)) << '\n';
            if (file.flush()) { return 0; }
            std::cerr << "[error] cannot write '" << options.describe << "'\n";
            return kExitProject;
        }

        if (options.project.empty()) { options.project = projectBeside(argv[0]); }
        if (options.project.empty())
        {
            std::cerr << "no project: no .cnaproject beside the executable or above its build directory, and no --project\n";
            return kExitProject;
        }

        GameRun run{std::move(types), std::move(options)};
        if (!run.options.saves.empty()) { run.session.setSaveDirectory(std::filesystem::absolute(run.options.saves)); }
        try
        {
            if (const std::string why = run.connect(); !why.empty()) { std::cerr << "[error] " << why << "\n"; return kExitUsage; }
            if (const std::string why = run.session.openProject(run.options.project); !why.empty())
            {
                run.log(LogLevel::Error, why);
                (void)run.pump("none");
                return kExitProject;
            }
            if (run.options.headless) { return runHeadless(run); }

            if (!run.options.graphics.empty())
            {
                CNA::GraphicsRendererType wanted{};
                if (!CNA::tryParseGraphicsRendererName(run.options.graphics, wanted) || !CNA::GraphicsRendererSelection::IsAvailable(wanted))
                {
                    std::string available;
                    for (const CNA::GraphicsRendererType type : CNA::GraphicsRendererSelection::GetAvailable()) { available += " " + std::string{CNA::getGraphicsRendererName(type)}; }
                    run.log(LogLevel::Error, "this game has no renderer '" + run.options.graphics + "'; it has:" + available);
                    return kExitGraphics;
                }
                CNA::GraphicsRendererSelection::SetPreferred(wanted);
            }
            SceneGame game{run};
            game.Run();
            const int written = run.finish();
            return game.exitCode != 0 ? game.exitCode : written;
        }
        catch (const std::exception& error)
        {
            // Before the first picture it is the machine's graphics that failed: a driver without OpenGL, or one that
            // refuses a kind of texture. A player who chose nothing gets the game drawn by what else this build has. In
            // Studio, and where somebody asked for a renderer, the reason is worth more.
            const bool early = run.frames == 0 && !run.options.headless && run.options.port == 0;
            // Somebody who plays, and no test: nothing was scripted and nothing is to be written.
            const bool played = run.options.inputScript.empty() && run.options.screenshot.empty() && run.options.frames == 0;
            if (early && run.options.graphics.empty())
            {
                std::string other = otherRendererWithAWindow();
                // The renderer SOFTWARE needs no driver and opens no window: for a picture that is written to a file, not for
                // somebody who would hear a game and never see it.
                if (other.empty() && !played && CNA::GraphicsRendererSelection::IsAvailable(CNA::GraphicsRendererType::Software)) { other = "SOFTWARE"; }
                if (!other.empty())
                {
                    std::cerr << "[warn] " << error.what() << "\n[warn] going on with the renderer " << other << std::endl;
                    if (const std::optional<int> ended = startAgainWith(other, argv)) { return *ended; }
                }
            }
            if (early && played)
            {
                tellPlayer(run.options.title.empty() ? run.session.projectName() : run.options.title,
                           "The graphics of this computer cannot draw the game:\n\n" + std::string{error.what()} + "\n\nA newer driver for the graphics card may help.");
            }
            StudioMessage message;
            message.type = StudioMessageType::ReportException;
            message.payload = Studio::JsonValue::makeObject();
            message.payload.set("message", Studio::JsonValue{std::string{error.what()}});
            run.send(message);
            std::cerr << "[error] " << error.what() << std::endl;
            return kExitException;
        }
    }
}
