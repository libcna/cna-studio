// SPDX-License-Identifier: MS-PL
#include "EditorGame.hpp"

#include <algorithm>
#include <cmath>
#include <thread>

#include "CNA/GraphicsRendererSelection.hpp"
#include "CNA/GraphicsRendererType.hpp"
#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CnaEngine/Graphics/ScreenCapture.hpp"
#include "Microsoft/Xna/Framework/GameTime.hpp"
#include "Microsoft/Xna/Framework/GameWindow.hpp"
#include "Microsoft/Xna/Framework/Graphics/GraphicsProfile.hpp"
#include "Microsoft/Xna/Framework/Graphics/PresentationParameters.hpp"
#include "Microsoft/Xna/Framework/Input/Keyboard.hpp"
#include "Microsoft/Xna/Framework/Input/Mouse.hpp"

namespace CNA::Studio::Editor
{
    namespace xna = Microsoft::Xna::Framework;
    namespace gfx = Microsoft::Xna::Framework::Graphics;

    namespace { constexpr std::chrono::milliseconds kAwake{500}; }

    EditorGame::EditorGame(EditorSession& session, int width, int height, bool grows) : session_(session), graphics_(this), grows_(grows)
    {
        graphics_.setGraphicsProfileProperty(gfx::GraphicsProfile::HiDef);
        graphics_.setPreferredBackBufferWidthProperty(width);
        graphics_.setPreferredBackBufferHeightProperty(height);
        // The interface is laid out anew for every size of the window rather than scaled to it.
        graphics_.setPreferredPresentationModeProperty(xna::PresentationMode::NativeBackBuffer);
        setIsFixedTimeStepProperty(false);
        setIsMouseVisibleProperty(true);
        getWindowProperty().setTitleProperty("CNA Studio");
        getWindowProperty().setAllowUserResizingProperty(true);
    }

    EditorGame::~EditorGame()
    {
        // The window's nodes go while the interface they belong to is still there.
        events_.reset();
        if (ui_ != nullptr) { ui_->setScene(nullptr); }
        window_.reset();
    }

    void EditorGame::Initialize()
    {
        ui_ = cnaui::cna::UiComponent::attach(*this);
        screenScale_ = WindowEvents::screenScale();
        userScale_ = session_.preferences().uiScale;
        ui_->setUiScale(screenScale_ * userScale_);
        if (grows_) { WindowEvents::grow(screenScale_); }
        view_ = std::make_unique<SceneViewport>(session_);
        session_.extentOf = [this](const Uuid& entity) { return view_->extentOf(entity); };
        window_ = std::make_unique<EditorWindow>(session_, *view_, ui_->getStage());
        window_->onQuit = [this] { Exit(); };
        window_->onRaise = [this] { events_->raise(); };
        window_->renderer = CNA::getGraphicsRendererName(CNA::GraphicsRendererSelection::GetActive());
        for (const CNA::GraphicsRendererType type : CNA::GraphicsRendererSelection::GetAvailable()) { window_->renderers.emplace_back(CNA::getGraphicsRendererName(type)); }
        window_->onSavePicture = [this](const std::string& path) { return painter_->capture(*view_, path); };
        ui_->setScene(window_->scene());
        window_->scene()->addEventFilter(cnaui::event::Event::ANY, [this](cnaui::event::Event&) { awakeUntil_ = std::chrono::steady_clock::now() + kAwake; });
        ui_->getStage().titleProperty().subscribe([this] { getWindowProperty().setTitleProperty(ui_->getStage().getTitle()); });
        events_.emplace();
        Game::Initialize();
    }

    void EditorGame::LoadContent()
    {
        painter_ = std::make_unique<ViewPainter>(getGraphicsDeviceProperty(), session_.studio().getAssets());
        view_->setAssets(painter_->scene().meshes(), painter_->scene().textureSizes(), painter_->scene().texts());
        Game::LoadContent();
    }

    void EditorGame::UnloadContent()
    {
        view_->setAssets([](const Uuid&) { return nullptr; }, [](const Uuid&) { return Gameplay::Vector2{}; });
        painter_.reset();
        Game::UnloadContent();
    }

    void EditorGame::rest()
    {
        using namespace std::chrono;
        constexpr milliseconds kAwakeFrame{8}, kRestingFrame{10}, kRestingPicture{100};
        const auto now = steady_clock::now();
        // The scene sees what is typed and clicked in it; the states, what goes to dialogs and what is held.
        const auto mouse = xna::Input::Mouse::GetState();
        const auto keys = xna::Input::Keyboard::GetState();
        if (!(mouse == mouse_) || !(keys == keys_) || view_->isDragging()) { awakeUntil_ = now + kAwake; }
        mouse_ = mouse;
        keys_ = keys;
        const bool awake = alwaysDraw || now < awakeUntil_ || session_.game().state() == GameWorkflow::State::Building;
        if (!awake && now - lastDrawn_ < kRestingPicture) { SuppressDraw(); }
        else { lastDrawn_ = now; }
        std::this_thread::sleep_until(lastFrame_ + (awake ? kAwakeFrame : kRestingFrame));
        lastFrame_ = steady_clock::now();
    }

    void EditorGame::followWindowSize()
    {
        const xna::Rectangle client = getWindowProperty().getClientBoundsProperty();
        gfx::GraphicsDevice& device = getGraphicsDeviceProperty();
        gfx::PresentationParameters parameters = device.getPresentationParametersProperty().Clone();
        if (client.Width <= 0 || client.Height <= 0 || (client.Width == parameters.getBackBufferWidthProperty() && client.Height == parameters.getBackBufferHeightProperty())) { return; }
        graphics_.setPreferredBackBufferWidthProperty(client.Width);
        graphics_.setPreferredBackBufferHeightProperty(client.Height);
        parameters.setBackBufferWidthProperty(client.Width);
        parameters.setBackBufferHeightProperty(client.Height);
        // Not ApplyChanges(): that would also centre the window, away from the hand that sizes it.
        device.Reset(parameters);
        painter_->forget();
        awakeUntil_ = std::chrono::steady_clock::now() + kAwake;
    }

    void EditorGame::Update(xna::GameTime& time)
    {
        followWindowSize();
        // It may be moved to another screen.
        if (const double screen = WindowEvents::screenScale(); screen != screenScale_ || session_.preferences().uiScale != userScale_)
        {
            screenScale_ = screen;
            userScale_ = session_.preferences().uiScale;
            ui_->setUiScale(screenScale_ * userScale_);
        }
        if (events_->takeClose()) { awakeUntil_ = std::chrono::steady_clock::now() + kAwake; window_->close(); }
        if (const auto at = events_->takeDrop()) { awakeUntil_ = std::chrono::steady_clock::now() + kAwake; xna::Input::Mouse::SetPosition(at->first, at->second); }
        ui_->processInput();
        session_.poll();
        const std::uint64_t scene = session_.sceneRevision();
        window_->update(static_cast<float>(time.getElapsedGameTimeProperty().getTotalSecondsProperty()));
        if (scene != session_.sceneRevision()) { painter_->scene().invalidate({}); painter_->forget(); }
        for (const Uuid& asset : session_.takeChangedAssets()) { painter_->scene().invalidate(asset); painter_->forget(); }
        for (const std::string& problem : painter_->scene().takeProblems()) { session_.studio().log(LogSeverity::Warning, problem); }
        Game::Update(time);
        rest();
    }

    void EditorGame::Draw(const xna::GameTime& time)
    {
        gfx::GraphicsDevice& device = getGraphicsDeviceProperty();
        const cnaui::geometry::Bounds area = window_->viewArea();
        const float scale = static_cast<float>(ui_->getUiScale());
        const float width = static_cast<float>(area.getWidth()), height = static_cast<float>(area.getHeight());
        const bool shown = width >= 1.0f && height >= 1.0f;
        if (shown)
        {
            // The view counts in the interface's units, which the pointer has too; the picture in pixels.
            view_->setSize({std::floor(width), std::floor(height)});
            view_->refresh();
            if (view_->animate(static_cast<float>(time.getElapsedGameTimeProperty().getTotalSecondsProperty())))
            {
                painter_->forget();
                awakeUntil_ = std::max(awakeUntil_, std::chrono::steady_clock::now() + std::chrono::milliseconds{200});
            }
            painter_->setMeshView(window_->meshView());
            painter_->render(*view_, scale, session_.revision());
            const Gameplay::SceneRenderStats& drawn = painter_->stats();
            window_->setViewStatus(std::to_string(drawn.drawCalls) + " draws, " + std::to_string(drawn.triangles) + " triangles, " + std::to_string(drawn.lights) + " lights");
        }
        device.Clear(session_.preferences().theme == "light" ? xna::Color(201, 206, 213) : xna::Color(23, 25, 28));
        if (shown) { painter_->show(static_cast<int>(std::lround(area.getMinX() * scale)), static_cast<int>(std::lround(area.getMinY() * scale))); }
        Game::Draw(time);
        if (onFrame) { onFrame(); }
    }

    std::string EditorGame::capture(const std::string& path)
    {
        CnaEngine::Graphics::CaptureOptions options;
        options.path = path;
        options.opaque = true;
        const auto result = CnaEngine::Graphics::CaptureBackBuffer(getGraphicsDeviceProperty(), options);
        return result.success ? std::string{} : result.error.empty() ? "the frame could not be read" : result.error;
    }
}
