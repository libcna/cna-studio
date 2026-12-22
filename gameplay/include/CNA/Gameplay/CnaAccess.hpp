// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/SceneView.hpp"

#include "Microsoft/Xna/Framework/Color.hpp"
#include "Microsoft/Xna/Framework/Matrix.hpp"
#include "Microsoft/Xna/Framework/Quaternion.hpp"
#include "Microsoft/Xna/Framework/Vector2.hpp"
#include "Microsoft/Xna/Framework/Vector3.hpp"

namespace Microsoft::Xna::Framework { class Game; }
namespace Microsoft::Xna::Framework::Graphics { class GraphicsDevice; class Texture2D; }

/**
 * @file
 * @brief The way from a behaviour to CNA itself.
 *
 * Nothing in CnaGameplay needs this header; including it is how a behaviour opts in to CNA.
 *
 *  - **When.** Behaviour callbacks run inside `Game::Update`. Creating and filling resources is fine
 *    there. Drawing is not: register a pass with `onDraw`, which runs inside `Game::Draw`, after the
 *    scene and with its camera.
 *  - **Thread.** The graphics device, the game and everything here belong to the main thread, which
 *    is the thread of every behaviour callback.
 *  - **Lifetime.** A behaviour owns what it creates and releases it in `onDestroy`; the device
 *    outlives every world. A texture from `texture()` is the renderer's: use it, do not keep it.
 *  - **State.** Blend, depth, rasterizer and the first five sampler states, the viewport and the
 *    render target are put back after a pass. Anything else a pass changes, it restores itself.
 */
namespace CNA::Gameplay
{
    [[nodiscard]] inline Microsoft::Xna::Framework::Vector2 toXna(const Vector2& v) { return {v.x, v.y}; }
    [[nodiscard]] inline Microsoft::Xna::Framework::Vector3 toXna(const Vector3& v) { return {v.x, v.y, v.z}; }
    [[nodiscard]] inline Microsoft::Xna::Framework::Quaternion toXna(const Quaternion& q) { return {q.x, q.y, q.z, q.w}; }
    [[nodiscard]] inline Microsoft::Xna::Framework::Color toXna(const Color& c)
    {
        return {static_cast<int>(c.r), static_cast<int>(c.g), static_cast<int>(c.b), static_cast<int>(c.a)};
    }
    [[nodiscard]] Microsoft::Xna::Framework::Matrix toXna(const Matrix& matrix);

    [[nodiscard]] inline Vector2 fromXna(const Microsoft::Xna::Framework::Vector2& v) { return {v.X, v.Y}; }
    [[nodiscard]] inline Vector3 fromXna(const Microsoft::Xna::Framework::Vector3& v) { return {v.X, v.Y, v.Z}; }
    [[nodiscard]] inline Quaternion fromXna(const Microsoft::Xna::Framework::Quaternion& q) { return {q.X, q.Y, q.Z, q.W}; }

    /** @brief What a world is running in. */
    class GameHost
    {
    public:
        virtual ~GameHost() = default;

        [[nodiscard]] virtual Microsoft::Xna::Framework::Game& game() = 0;
        [[nodiscard]] virtual Microsoft::Xna::Framework::Graphics::GraphicsDevice& graphicsDevice() = 0;
        /** @brief The renderer's texture for an asset, or null if it cannot be read. */
        [[nodiscard]] virtual Microsoft::Xna::Framework::Graphics::Texture2D* texture(const AssetRef& asset) = 0;

        using DrawPass = std::function<void(Microsoft::Xna::Framework::Graphics::GraphicsDevice&, const ViewCamera&)>;
        /** @brief Draws after the scene of @p owner's world, while @p owner is active. */
        virtual void onDraw(Behaviour& owner, DrawPass pass) = 0;
    };

    /** @brief The host of @p world; null in the editor's preview and in tests, which have none. */
    [[nodiscard]] inline GameHost* hostOf(const World& world) { return static_cast<GameHost*>(world.host()); }
}
