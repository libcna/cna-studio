// SPDX-License-Identifier: MS-PL
#include "EditorGame.hpp"

#include <algorithm>
#include <cmath>

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CnaEngine/Graphics/ScreenCapture.hpp"
#include "Microsoft/Xna/Framework/GameTime.hpp"
#include "Microsoft/Xna/Framework/GameWindow.hpp"
#include "Microsoft/Xna/Framework/Graphics/GraphicsProfile.hpp"
#include "Microsoft/Xna/Framework/Graphics/PresentationParameters.hpp"

namespace CNA::Studio::Editor
{
    namespace xna = Microsoft::Xna::Framework;
    namespace gfx = Microsoft::Xna::Framework::Graphics;

    EditorGame::EditorGame(EditorSession& session, int width, int height) : session_(session), graphics_(this)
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
        if (ui_ != nullptr) { ui_->setScene(nullptr); }
        window_.reset();
    }

    void EditorGame::Initialize()
    {
        ui_ = cnaui::cna::UiComponent::attach(*this);
        screenScale_ = ui_->getUiScale();
        view_ = std::make_unique<SceneViewport>(session_);
        window_ = std::make_unique<EditorWindow>(session_, *view_, ui_->getStage());
        window_->onQuit = [this] { Exit(); };
        ui_->setScene(window_->scene());
        ui_->getStage().titleProperty().subscribe([this] { getWindowProperty().setTitleProperty(ui_->getStage().getTitle()); });
        Game::Initialize();
    }

    void EditorGame::LoadContent()
    {
        painter_ = std::make_unique<ViewPainter>(getGraphicsDeviceProperty(), session_.studio().getAssets());
        view_->setAssets(painter_->scene().meshes(), painter_->scene().textureSizes());
        Game::LoadContent();
    }

    void EditorGame::UnloadContent()
    {
        view_->setAssets([](const Uuid&) { return nullptr; }, [](const Uuid&) { return Gameplay::Vector2{}; });
        painter_.reset();
        Game::UnloadContent();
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
    }

    void EditorGame::Update(xna::GameTime& time)
    {
        followWindowSize();
        if (const float wanted = session_.preferences().uiScale; wanted != userScale_) { userScale_ = wanted; ui_->setUiScale(screenScale_ * wanted); }
        ui_->processInput();
        session_.poll();
        const std::uint64_t scene = session_.sceneRevision();
        window_->update(static_cast<float>(time.getElapsedGameTimeProperty().getTotalSecondsProperty()));
        if (scene != session_.sceneRevision()) { painter_->scene().invalidate({}); }
        for (const Uuid& asset : session_.takeChangedAssets()) { painter_->scene().invalidate(asset); }
        for (const std::string& problem : painter_->scene().takeProblems()) { session_.studio().log(LogSeverity::Warning, problem); }
        Game::Update(time);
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
            painter_->render(*view_, scale);
            const Gameplay::SceneRenderStats& drawn = painter_->stats();
            window_->setViewStatus(std::to_string(drawn.drawCalls) + " draws, " + std::to_string(drawn.triangles) + " triangles, " + std::to_string(drawn.lights) + " lights");
        }
        device.Clear(xna::Color(23, 25, 28));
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
