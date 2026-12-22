// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file Components.hpp
 * @brief The components every game has. Their type ids and fields are those of `.cnascene`.
 *
 * They are data: the renderer and the audio player read them, and none has a callback of its own,
 * except that `World` advances `SpriteAnimation`.
 */

#include "CNA/Gameplay/ComponentType.hpp"

namespace CNA::Gameplay
{
    enum class ProjectionKind { Orthographic, Perspective };

    class Camera final : public Component
    {
    public:
        static void describe(ComponentType<Camera>& type);
        ProjectionKind projection = ProjectionKind::Orthographic;
        float orthographicSize = 600.0f;  ///< Visible height in world units.
        float fieldOfView = 45.0f;        ///< Vertical, in degrees.
        float nearPlane = 0.1f;
        float farPlane = 1000.0f;
        Color clearColor{100, 149, 237, 255};
        bool isPrimary = true;
    };

    enum class LightKind { Directional, Point, Spot };

    class Light final : public Component
    {
    public:
        static void describe(ComponentType<Light>& type);
        LightKind kind = LightKind::Directional;
        Color color;
        float intensity = 1.0f;
        float range = 10.0f;
        float innerAngle = 25.0f;  ///< Half-angles, in degrees.
        float outerAngle = 35.0f;
    };

    /** @brief The simple solids that need no asset. All have a size of 1 and are centred, except that `Plane` lies flat. */
    enum class PrimitiveShape { Box, Sphere, Cylinder, Plane };

    class MeshRenderer final : public Component
    {
    public:
        static void describe(ComponentType<MeshRenderer>& type);
        PrimitiveShape shape = PrimitiveShape::Box;
        Color color;
        AssetRef material;  ///< Replaces everything but `color`, which multiplies it.
        bool castShadows = true;
    };

    class ModelRenderer final : public Component
    {
    public:
        static void describe(ComponentType<ModelRenderer>& type);
        AssetRef model;
        AssetRef material;
        /** @brief Overrides for single parts, by the part's name. */
        std::vector<std::pair<std::string, AssetRef>> partMaterials;
        bool castShadows = true;
        bool receiveShadows = true;
    };

    enum class SpriteFlip { None, Horizontal, Vertical, Both };

    class SpriteRenderer final : public Component
    {
    public:
        static void describe(ComponentType<SpriteRenderer>& type);
        AssetRef texture;
        Rectangle sourceRectangle;  ///< Empty means the whole texture.
        Color tint;
        Vector2 origin;             ///< In texels, from the top left corner.
        float layerDepth = 0.0f;    ///< 0 is in front.
        SpriteFlip flip = SpriteFlip::None;
    };

    class SpriteAnimation final : public Component
    {
    public:
        static void describe(ComponentType<SpriteAnimation>& type);
        AssetRef sheet;
        int frameWidth = 32;
        int frameHeight = 32;
        int sheetColumns = 8;
        std::vector<int> frames;
        std::vector<float> frameDurations;
        float framesPerSecond = 12.0f;
        bool loop = true;

        [[nodiscard]] std::size_t position() const { return position_; }
        [[nodiscard]] bool isPlaying() const { return playing_; }
        void restart() { position_ = 0; elapsed_ = 0.0f; playing_ = true; }
        void advance(float seconds);
        [[nodiscard]] Rectangle frameRectangle() const;

    private:
        [[nodiscard]] float duration(std::size_t position) const;
        std::size_t position_ = 0;
        float elapsed_ = 0.0f;
        bool playing_ = true;
    };

    class Tilemap final : public Component
    {
    public:
        static void describe(ComponentType<Tilemap>& type);
        AssetRef tileSet;
        int tileWidth = 32;
        int tileHeight = 32;
        int sheetColumns = 8;
        int columns = 16;
        int rows = 16;
        std::vector<int> tiles;  ///< Row by row; -1 is empty.
    };

    class AudioSource final : public Component
    {
    public:
        static void describe(ComponentType<AudioSource>& type);
        AssetRef clip;
        bool playOnAwake = false;
        bool loop = false;
        float volume = 1.0f;
        float pan = 0.0f;
        float pitch = 0.0f;
        bool is3D = false;

        void play() { ++playRequests; }
        void stop() { ++stopRequests; }
        // Counted rather than flagged: the audio player compares them with what it has done.
        std::uint32_t playRequests = 0;
        std::uint32_t stopRequests = 0;
    };

    class AudioListener final : public Component
    {
    public:
        static void describe(ComponentType<AudioListener>& type);
        Vector3 velocity;
        float dopplerScale = 1.0f;
    };

    class Tags final : public Component
    {
    public:
        static void describe(ComponentType<Tags>& type);
        std::vector<std::string> tags;
        [[nodiscard]] bool has(std::string_view tag) const;
    };

    class Layer final : public Component
    {
    public:
        std::string layer = "Default";
    };

    /**
     * @brief A box that reports touching other boxes. It moves nothing.
     *
     * Overlap is tested between the world-axis-aligned bounds of the transformed boxes, after each
     * fixed step.
     */
    class BoxCollider final : public Component
    {
    public:
        static void describe(ComponentType<BoxCollider>& type);
        Vector3 size{1.0f, 1.0f, 1.0f};
        Vector3 center;
    };

    void registerLibraryComponents(ComponentTypes& types);
}
