// SPDX-License-Identifier: MS-PL
#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <CNAUI/cna/UiComponent.hpp>

#include "WindowEvents.hpp"
#include "EditorWindow.hpp"
#include "ViewPainter.hpp"
#include "Microsoft/Xna/Framework/Game.hpp"
#include "Microsoft/Xna/Framework/GraphicsDeviceManager.hpp"
#include "Microsoft/Xna/Framework/Input/KeyboardState.hpp"
#include "Microsoft/Xna/Framework/Input/MouseState.hpp"

namespace CNA::Studio::Editor
{
    /** @brief The editor as a program: one window, one device, one loop. CNA draws the world, CNAUI all round it. */
    class EditorGame : public Microsoft::Xna::Framework::Game
    {
    public:
        /** @param grows The size is for a screen of 100 %, and on others the window is larger. */
        EditorGame(EditorSession& session, int width, int height, bool grows = false);
        ~EditorGame() override;

        [[nodiscard]] EditorSession& session() { return session_; }
        [[nodiscard]] SceneViewport& view() { return *view_; }
        [[nodiscard]] EditorWindow& window() { return *window_; }
        [[nodiscard]] cnaui::cna::UiComponent& ui() { return *ui_; }
        [[nodiscard]] const Gameplay::SceneRenderStats& drawn() const { return painter_->stats(); }
        /** @brief How often the picture of the scene was drawn. */
        [[nodiscard]] int pictures() const { return painter_->pictures(); }

        /** @brief Called after every frame is drawn, before it is shown; for tests and screenshots. */
        std::function<void()> onFrame;
        /** @brief Every frame is drawn, also when nothing happens: for a run of so many frames. */
        bool alwaysDraw = false;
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
        /**
         * @brief Waits, and leaves out drawing, when nothing happens.
         *
         * For half a second after any input, and while a build writes, every frame is drawn, up to 120 a
         * second. Otherwise ten are, which is enough for a caret and for news of the game. Input is looked
         * for a hundred times a second either way.
         */
        void rest();

        EditorSession& session_;
        Microsoft::Xna::Framework::GraphicsDeviceManager graphics_;
        std::shared_ptr<cnaui::cna::UiComponent> ui_;
        double screenScale_ = 1.0;  ///< What the screen asks for; the user's own setting multiplies it.
        float userScale_ = 1.0f;
        bool grows_ = false;
        Microsoft::Xna::Framework::Input::MouseState mouse_;
        Microsoft::Xna::Framework::Input::KeyboardState keys_;
        std::chrono::steady_clock::time_point awakeUntil_{}, lastFrame_{}, lastDrawn_{};
        std::unique_ptr<SceneViewport> view_;
        std::unique_ptr<EditorWindow> window_;
        std::unique_ptr<ViewPainter> painter_;
        std::optional<WindowEvents> events_;
    };
}
