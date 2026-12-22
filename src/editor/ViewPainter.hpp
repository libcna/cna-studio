// SPDX-License-Identifier: MS-PL
#pragma once

#include <memory>

#include "CNA/Gameplay/SceneRenderer.hpp"
#include "CNA/Studio/Editor/SceneViewport.hpp"

namespace Microsoft::Xna::Framework::Graphics { class BasicEffect; class RenderTarget2D; class SpriteBatch; }

namespace CNA::Studio::Editor
{
    /**
     * @brief Draws the scene view with the runtime's renderer, and the editor's lines over it.
     *
     * Into a texture of its own size rather than into a part of the window: the renderer then needs
     * no knowledge of the window round it, and the picture is exactly as wide as the view.
     */
    class ViewPainter
    {
    public:
        ViewPainter(Microsoft::Xna::Framework::Graphics::GraphicsDevice& device, const AssetDatabase& assets);
        ~ViewPainter();

        [[nodiscard]] Gameplay::SceneRenderer& scene() { return scene_; }
        [[nodiscard]] const Gameplay::SceneRenderStats& stats() const { return stats_; }

        /** @brief Draws the view's picture. Changes the render target, so before the window is cleared. */
        void render(const SceneViewport& view, float pixelsPerUnit);
        /** @brief Puts the picture into the window. */
        void show(int x, int y);

    private:
        void drawGuides(const SceneViewport& view, const Gameplay::ViewCamera& camera);

        Microsoft::Xna::Framework::Graphics::GraphicsDevice& device_;
        Gameplay::SceneRenderer scene_;
        Gameplay::SceneRenderStats stats_;
        std::unique_ptr<Microsoft::Xna::Framework::Graphics::RenderTarget2D> target_;
        std::unique_ptr<Microsoft::Xna::Framework::Graphics::BasicEffect> lines_;
        std::unique_ptr<Microsoft::Xna::Framework::Graphics::SpriteBatch> batch_;
    };
}
