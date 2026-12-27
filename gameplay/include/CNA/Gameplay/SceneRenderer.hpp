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
        int mirrorDraws = 0;  ///< Those of the draw calls that were for what wet ground or water mirrors.
        int hidden = 0;  ///< Things that an `Occluder` hides, and that were not drawn for it.
        int lights = 0;
        int shadowCasters = 0;    ///< Drawn into the shadow map: those whose shadow can be in the picture.
        int shadowTriangles = 0;  ///< And of how many triangles they are.
        /** @brief Milliseconds the last `prepare` took to find what is seen, to choose its lights, and to draw the shadow map. */
        double collecting = 0.0, lighting = 0.0, shadowing = 0.0;
    };

    /** @brief Something else than the picture, to find out why it is as it is. A game leaves it alone. */
    enum class MeshView
    {
        Picture,
        Color,      ///< Without any light.
        Light,      ///< Everything white, so that only the light is seen.
        Metallic,   ///< The material's number as grey; what a map says is not shown.
        Roughness,  ///< The same.
        Nothing     ///< No meshes, for a wireframe.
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

        void setMeshView(MeshView view);
        /**
         * @brief Whether wet ground mirrors what stands on it, and water what stands round it. On by default.
         *
         * It costs a second drawing of what is near, half as wide and high, and only in a scene whose
         * `wetness` is not zero, or where water is in the picture and near. Needs a target with a stencil; without one nothing is mirrored.
         */
        void setReflections(bool on);

        /** @brief Shadow maps need render targets, so they are drawn before the target is set and cleared. */
        void prepare(const World& world, const ViewCamera& camera);
        /** @param interface Whether what lies on the window is drawn too, or left for `drawInterface`. */
        SceneRenderStats draw(const World& world, const ViewCamera& camera, bool interface = true);
        /** @brief What lies on the window, and nothing else: for a host that drew the scene smaller than the window. */
        void drawInterface(const World& world);
        /** @brief Which models the last picture cost most triangles for: so many of them, each with its triangles and draws. For whoever asks why a game is slow. */
        [[nodiscard]] std::string heaviest(std::size_t count, bool byDraws = false) const;
        /** @brief Draws a picture over all of what is drawn to now: a scene that was drawn smaller, as large as the window. */
        void stretch(Microsoft::Xna::Framework::Graphics::Texture2D& picture);

        /** @brief Forgets what was loaded for @p asset, so that it is read again. An invalid id forgets everything. */
        void invalidate(const Uuid& asset);

        [[nodiscard]] Microsoft::Xna::Framework::Graphics::Texture2D* texture(const Uuid& asset);
        [[nodiscard]] TextureSizeProvider textureSizes();
        [[nodiscard]] TextLayoutProvider texts();
        /** @brief Imported geometry, as the importer left it: +Y down. */
        [[nodiscard]] Studio::MeshProvider meshes();

        /** @brief What could not be loaded or drawn as asked, once each. */
        [[nodiscard]] std::vector<std::string> takeProblems();

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}
