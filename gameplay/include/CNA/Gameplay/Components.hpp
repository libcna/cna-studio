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

    enum class TextAlignment { Left, Center, Right };
    enum class TextOrigin { Top, Middle, Bottom };

    /** @brief Words in a font of the project. They lie in the entity's XY plane, as a sprite does. */
    class Text final : public Component
    {
    public:
        static void describe(ComponentType<Text>& type);
        std::string text = "Text";  ///< UTF-8; lines end with "\n".
        AssetRef font;
        float size = 24.0f;         ///< Of the font, in units of the scene.
        Color color;
        TextAlignment alignment = TextAlignment::Left;  ///< What of the text is at the entity: its left, its middle...
        TextOrigin origin = TextOrigin::Top;            ///< and the same from top to bottom.
        float layerDepth = 0.0f;                        ///< Among the sprites; 0 is in front.
    };

    /** @brief A place at the edge or in the middle of the window. */
    enum class ScreenAnchor { TopLeft, Top, TopRight, Left, Center, Right, BottomLeft, Bottom, BottomRight };

    /**
     * @brief Shows the sprites and texts of its entity, and of those inside it, on the window instead of
     *        in the scene: a score, a row of hearts.
     *
     * The window counts as kScreenHeight units high whatever its size, and the entity's position is
     * counted from the anchor. Its Y goes the way it goes in the scene.
     */
    class OnScreen final : public Component
    {
    public:
        static constexpr float kScreenHeight = 720.0f;
        static void describe(ComponentType<OnScreen>& type);
        ScreenAnchor anchor = ScreenAnchor::TopLeft;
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
