// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/SceneView.hpp"

#include <memory>
#include <string>

namespace CNA::Studio { class AssetDatabase; }
namespace Microsoft::Xna::Framework::Graphics { class GraphicsDevice; class Texture2D; }

namespace CNA::Gameplay
{
    struct SceneRenderStats
    {
        int meshes = 0;
        int sprites = 0;
        int triangles = 0;
        int drawCalls = 0;
        int lights = 0;
        int shadowCasters = 0;
    };

    /**
     * @brief Draws a world. The only code that does: the editor's view, Play and a shipped game.
     *
     * Meshes go through CNA Engine's forward renderer with its physically based materials, sprites
     * through one quad batch. Draws into the current render target and viewport, without clearing,
     * and puts the device state back.
     */
    class SceneRenderer
    {
    public:
        SceneRenderer(Microsoft::Xna::Framework::Graphics::GraphicsDevice& device, const Studio::AssetDatabase& assets);
        ~SceneRenderer();
        SceneRenderer(const SceneRenderer&) = delete;
        SceneRenderer& operator=(const SceneRenderer&) = delete;

        /** @brief Shadow maps need render targets, so they are drawn before the target is set and cleared. */
        void prepare(const World& world, const ViewCamera& camera);
        SceneRenderStats draw(const World& world, const ViewCamera& camera);

        /** @brief Forgets what was loaded for @p asset, so that it is read again. An invalid id forgets everything. */
        void invalidate(const Uuid& asset);

        [[nodiscard]] Microsoft::Xna::Framework::Graphics::Texture2D* texture(const Uuid& asset);
        [[nodiscard]] TextureSizeProvider textureSizes();
        /** @brief Imported geometry, as the importer left it: +Y down. */
        [[nodiscard]] Studio::MeshProvider meshes();

        /** @brief What could not be loaded or drawn as asked, once each. */
        [[nodiscard]] std::vector<std::string> takeProblems();

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}
