// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/Fonts.hpp"
#include "CNA/Gameplay/World.hpp"
#include "CNA/Studio/Core/MeshData.hpp"
#include "CNA/Studio/Core/StudioMatrix.hpp"

#include <array>
#include <optional>

/**
 * @file
 * @brief How a world is looked at: one interpretation for the editor, Play and the shipped game.
 *
 * Everything here is in *render space*: right-handed, +Y up, the camera looking along -Z, front faces
 * clockwise. Worlds with +Y down are mirrored into it (M = diag(1, -1, 1), W' = M W M), so that no
 * renderer, picker or light has to know which kind of scene it is drawing. docs/COORDINATES.md has
 * the derivation. No graphics device is involved, so the rules are tested without one.
 */
namespace CNA::Gameplay
{
    /** @name Between world and render space. Each is its own inverse. */
    ///@{
    [[nodiscard]] inline Vector3 toRender(const World& world, const Vector3& v)
    {
        return world.isYUp() ? v : Vector3{v.x, -v.y, v.z};
    }
    [[nodiscard]] inline Quaternion toRender(const World& world, const Quaternion& q)
    {
        return world.isYUp() ? q : Quaternion{-q.x, q.y, -q.z, q.w};
    }
    ///@}

    /** @brief The matrix that places @p entity's model in render space. */
    [[nodiscard]] Matrix renderMatrix(const Entity& entity);

    struct ViewCamera
    {
        Vector3 position;
        Matrix view;
        Matrix projection;
        bool orthographic = false;
        Color clearColor{100, 149, 237, 255};
        const Entity* entity = nullptr;  ///< The camera's entity; null for a default or editor camera.
    };

    /** @brief What @p camera sees on a surface of the given width / height. */
    [[nodiscard]] ViewCamera viewFrom(const Camera& camera, float aspectRatio);

    /**
     * @brief The view a game draws: the first primary camera, else the first camera, else a default.
     *
     * The default shows a +Y down scene as a 2D game would, 600 units high around the origin, and
     * looks at a +Y up scene from in front and above.
     */
    [[nodiscard]] ViewCamera gameView(const World& world, float aspectRatio);

    /** @brief A look-at view that stays defined when the direction is parallel to @p up. */
    [[nodiscard]] Matrix lookAlong(const Vector3& eye, const Vector3& direction, const Vector3& up);

    struct Ray
    {
        Vector3 origin;
        Vector3 direction;  ///< Unit length.
    };

    /** @brief The ray under @p pointer, in pixels from the top left of a surface of @p size. */
    [[nodiscard]] Ray pointerRay(const ViewCamera& camera, Vector2 pointer, Vector2 size);

    /** @brief Where @p point appears, in pixels; nothing if it is behind the camera. */
    [[nodiscard]] std::optional<Vector2> project(const ViewCamera& camera, const Vector3& point, Vector2 size);

    /** @brief Pixel size of a texture, or zero if it cannot be read. */
    using TextureSizeProvider = std::function<Vector2(const Uuid&)>;

    /** @brief One textured quad: a sprite, an animation frame or a tile; or the box of a text. */
    struct SpriteQuad
    {
        Entity* entity = nullptr;
        Uuid texture;                    ///< Invalid, or unreadable, draws as the missing-texture quad.
        bool missing = false;
        std::array<Vector3, 4> corners;  ///< Render space: top left, top right, bottom right, bottom left.
        std::array<Vector2, 4> uv;
        Color tint;
        float layerDepth = 0.0f;
        const Text* text = nullptr;      ///< With `layout`: draw these characters, not the quad.
        TextLayout layout;
        bool plain = false;              ///< Without a picture: only `tint`.
        std::optional<std::array<Vector3, 2>> cut;  ///< Of a text: nothing left of or above the first, right of or below the second.
        const ParticleEmitter* emitter = nullptr;  ///< Draw its particles instead; the corners are where it is.
    };

    /**
     * @brief Adds four corners for each particle: render space, turned to @p camera, the furthest first.
     *
     * In the order of `SpriteQuad::corners`. The colours are one for each particle.
     */
    void addParticles(const ParticleEmitter& emitter, const ViewCamera& camera, std::vector<Vector3>& corners, std::vector<Color>& colors);

    /**
     * @brief Every quad that is in the scene, in the order they are drawn.
     *
     * Larger layerDepth first (further back), then ascending sort order, then the scene's order. One
     * texel is one unit before the entity's scale. The quad lies in the entity's XY plane.
     */
    [[nodiscard]] std::vector<SpriteQuad> spriteQuads(const World& world, const TextureSizeProvider& sizes, const TextLayoutProvider& texts = {});

    /** @brief The elements of the interface, in the order they are drawn; see `Ui.hpp`. */
    [[nodiscard]] std::vector<SpriteQuad> uiQuads(const World& world, float aspectRatio, const TextureSizeProvider& sizes, const TextLayoutProvider& texts = {});
    /** @brief What `OnScreen` puts on a window of the given width / height, and the interface over it, as screenCamera() sees them. */
    [[nodiscard]] std::vector<SpriteQuad> screenQuads(const World& world, float aspectRatio, const TextureSizeProvider& sizes, const TextLayoutProvider& texts = {});
    [[nodiscard]] ViewCamera screenCamera(float aspectRatio);
    /** @return The nearest OnScreen that is on, of @p entity or what it is in. */
    [[nodiscard]] const OnScreen* onScreen(const Entity& entity);

    struct PickHit
    {
        Entity* entity = nullptr;
        float distance = 0.0f;
        Vector3 point;  ///< In render space.
    };

    /** @brief Which of @p quads @p ray hits, first the one drawn last. */
    [[nodiscard]] std::vector<PickHit> pickQuads(const std::vector<SpriteQuad>& quads, const Ray& ray);

    /**
     * @brief What in the scene @p ray hits, first the one that is seen: sprites are drawn over meshes in an
     *        orthographic view, and by distance otherwise.
     */
    [[nodiscard]] std::vector<PickHit> pick(const World& world, const ViewCamera& camera, const Ray& ray,
                                            const Studio::MeshProvider& meshes, const TextureSizeProvider& sizes, const TextLayoutProvider& texts = {});

    /** @brief A light in render space, with its colour already multiplied by the intensity. */
    struct ViewLight
    {
        LightKind kind = LightKind::Directional;
        Vector3 position;
        Vector3 direction;  ///< The way the light travels.
        Vector3 color;
        float range = 0.0f;
        float innerAngle = 0.0f;  ///< Half-angles in radians.
        float outerAngle = 0.0f;
        float drawDistance = 0.0f;  ///< Of the camera; 0: always.
    };
    [[nodiscard]] std::vector<ViewLight> collectLights(const World& world);
}
