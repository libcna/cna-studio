// SPDX-License-Identifier: MS-PL
#pragma once

#include <functional>
#include <memory>
#include <string>

#include <CNAUI/cna/UiComponent.hpp>

#include "EditorWindow.hpp"
#include "ViewPainter.hpp"
#include "Microsoft/Xna/Framework/Game.hpp"
#include "Microsoft/Xna/Framework/GraphicsDeviceManager.hpp"

namespace CNA::Studio::Editor
{
    /** @brief The editor as a program: one window, one device, one loop. CNA draws the world, CNAUI all round it. */
    class EditorGame : public Microsoft::Xna::Framework::Game
    {
    public:
        EditorGame(EditorSession& session, int width, int height);
        ~EditorGame() override;

        [[nodiscard]] EditorSession& session() { return session_; }
        [[nodiscard]] SceneViewport& view() { return *view_; }
        [[nodiscard]] EditorWindow& window() { return *window_; }
        [[nodiscard]] cnaui::cna::UiComponent& ui() { return *ui_; }
        [[nodiscard]] const Gameplay::SceneRenderStats& drawn() const { return painter_->stats(); }

        /** @brief Called after every frame is drawn, before it is shown; for tests and screenshots. */
        std::function<void()> onFrame;
        /** @brief Writes the window's picture as PNG. @return What is wrong, or an empty string. */
        [[nodiscard]] std::string capture(const std::string& path);

    protected:
        void Initialize() override;
        void LoadContent() override;
        void UnloadContent() override;
        void Update(Microsoft::Xna::Framework::GameTime& time) override;
        void Draw(const Microsoft::Xna::Framework::GameTime& time) override;

    private:
        /** @brief The back buffer has the size of the window, whoever changed it. */
        void followWindowSize();

        EditorSession& session_;
        Microsoft::Xna::Framework::GraphicsDeviceManager graphics_;
        std::shared_ptr<cnaui::cna::UiComponent> ui_;
        double screenScale_ = 1.0;  ///< What the screen asks for; the user's own setting multiplies it.
        float userScale_ = 1.0f;
        std::unique_ptr<SceneViewport> view_;
        std::unique_ptr<EditorWindow> window_;
        std::unique_ptr<ViewPainter> painter_;
    };
}
