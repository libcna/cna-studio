// SPDX-License-Identifier: MS-PL
#pragma once

#include <memory>
#include <string>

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

        /**
         * @brief Draws the view's picture, if it is another than the last one. Changes the render target,
         *        so before the window is cleared.
         * @param revision Another number whenever the scene is another one.
         */
        void render(const SceneViewport& view, float pixelsPerUnit, std::uint64_t revision);
        /** @brief Draws the next picture whatever it is: an asset changed, or the device lost it. */
        void forget() { drawn_ = false; }
        /** @brief Writes the scene as the view shows it, without its lines and handles, as PNG. @return What is wrong, or an empty string. */
        [[nodiscard]] std::string capture(const SceneViewport& view, const std::string& path);
        /** @brief What the meshes are drawn as from now on. */
        void setMeshView(Gameplay::MeshView view);
        [[nodiscard]] int pictures() const { return pictures_; }
        /** @brief Puts the picture into the window. */
        void show(int x, int y);

    private:
        /** @param wide In pixels: a line of one is too thin where a unit has several. */
        void drawGuides(const Gameplay::ViewCamera& camera, int wide);

        Microsoft::Xna::Framework::Graphics::GraphicsDevice& device_;
        Gameplay::SceneRenderer scene_;
        Gameplay::SceneRenderStats stats_;
        // What the picture was made from.
        bool drawn_ = false;
        Gameplay::MeshView meshView_ = Gameplay::MeshView::Picture;
        std::uint64_t revision_ = 0;
        StudioMatrix view_, projection_;
        StudioColor background_;
        std::vector<GuideLine> guides_;
        int pictures_ = 0;
        std::unique_ptr<Microsoft::Xna::Framework::Graphics::RenderTarget2D> target_;
        std::unique_ptr<Microsoft::Xna::Framework::Graphics::BasicEffect> lines_;
        std::unique_ptr<Microsoft::Xna::Framework::Graphics::SpriteBatch> batch_;
    };
}
