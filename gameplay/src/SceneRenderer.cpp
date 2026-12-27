// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/SceneRenderer.hpp"

#include "CNA/Gameplay/CnaAccess.hpp"
#include "CNA/Gameplay/PrimitiveMesh.hpp"
#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Gameplay/EnvironmentLight.hpp"
#include "CNA/Gameplay/Occlusion.hpp"
#include "CNA/Gameplay/ShadowReach.hpp"
#include "CNA/Gameplay/Waves.hpp"
#include "CNA/Studio/Assets/EnvironmentMapDocument.hpp"
#include "CNA/Studio/Assets/ImageDecode.hpp"
#include "CNA/Studio/Assets/MaterialDocument.hpp"
#include "CNA/Studio/Assets/ModelImport.hpp"
#include "CNA/Studio/Core/ModelPose.hpp"
#include "CNA/Studio/Assets/TextureImport.hpp"
#include "CNA/Studio/Scene/SceneSky.hpp"

#include "CNA/GraphicsRendererSelection.hpp"
#include "CNA/Internal/Renderers/Common/IGraphicsRenderer.hpp"  // For `ShareCpuPixels`: see `uploadPicture`.
#include "CnaEngine/Enhanced/PbrMaterialBinder.hpp"
#include "CnaEngine/Enhanced/ShadowReception.hpp"
#include "CnaEngine/Graphics/ForwardRenderer.hpp"
#include "CnaEngine/Graphics/Instancing.hpp"
#include "CnaEngine/Graphics/Visibility.hpp"
#include "CnaEngine/Graphics/LocalLights.hpp"
#include "CnaEngine/Graphics/ShadowMap.hpp"
#include "Microsoft/Xna/Framework/Graphics/DynamicVertexBuffer.hpp"
#include "Microsoft/Xna/Framework/Graphics/PunctualLightEXT.hpp"
#include "Microsoft/Xna/Framework/Graphics/RenderTarget2D.hpp"
#include "Microsoft/Xna/Framework/Graphics/SamplerState.hpp"
#include "Microsoft/Xna/Framework/Graphics/SkinnedPbrEffect.hpp"
#include "Microsoft/Xna/Framework/Graphics/TextureCube.hpp"
#include "Microsoft/Xna/Framework/Graphics/VertexPositionColorTexture.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string_view>
#include <deque>
#include <exception>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace CNA::Gameplay
{
    namespace xna = Microsoft::Xna::Framework;
    namespace gfx = Microsoft::Xna::Framework::Graphics;
    namespace eng = CnaEngine::Graphics;

    xna::Matrix toXna(const Matrix& m)
    {
        return {m.m11, m.m12, m.m13, m.m14, m.m21, m.m22, m.m23, m.m24, m.m31, m.m32, m.m33, m.m34, m.m41, m.m42, m.m43, m.m44};
    }

    namespace
    {
        float toLinear(std::uint8_t channel)
        {
            const float c = static_cast<float>(channel) / 255.0f;
            return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }
        xna::Vector3 toLinear(const Color& color) { return {toLinear(color.r), toLinear(color.g), toLinear(color.b)}; }

        float determinant3(const Matrix& m)
        {
            return m.m11 * (m.m22 * m.m33 - m.m23 * m.m32) - m.m12 * (m.m21 * m.m33 - m.m23 * m.m31) + m.m13 * (m.m21 * m.m32 - m.m22 * m.m31);
        }

        /** @brief Gives each item its strongest local light and says whether it receives shadows. */
        class SceneBinder final : public eng::IMaterialBinder
        {
        public:
            /** @brief What an item is drawn with besides its material. */
            struct ItemOptions
            {
                bool receiveShadows = true;
                int light = -1;       ///< Of `lights`; -1 for none.
                bool lampOnly = false;  ///< Drawn over itself with one more lamp, and with nothing else.
            };

            SceneBinder(gfx::GraphicsDevice& device, std::shared_ptr<eng::StockMaterialBinder> stock)
                : stock_(stock), inner_(device, std::move(stock))
            {
                inner_.SetEnvironmentSelector([this](const eng::RenderItem& item) -> const gfx::ImageBasedLightEXT* {
                    const auto* options = static_cast<const ItemOptions*>(item.userData);
                    return options != nullptr && options->lampOnly ? &nothing_ : nullptr;
                });
            }

            /** @brief What the sky looks like just over the horizon, all the way round. */
            struct Haze
            {
                static constexpr int kRound = 72;
                std::array<xna::Vector3, kRound> round{};  ///< As it is seen, from the left edge of the sky's picture to its right one.
                float turned = 0.0f;                       ///< The longitude at which the middle of that picture stands.
                float share = 0.0f;                        ///< Of the fog's colour, how much is the sky's: 0 for a scene with one colour.
            };

            std::vector<eng::LocalLight> lights;
            Haze haze;
            /** @brief The sky as every surface mirrors a little of it, on a renderer that has no light from the sky: black where it has. */
            xna::Vector3 sheen{0.0f, 0.0f, 0.0f};
            eng::ShadowMap* shadows = nullptr;
            void setEnvironment(const gfx::ImageBasedLightEXT& environment) { inner_.Settings().environment = environment; }

            void BeginFrame(gfx::GraphicsDevice& device, const eng::Camera& camera, const eng::ForwardLighting& lighting) override
            {
                inner_.BeginFrame(device, camera, lighting);
                scaled_.clear();
                for (const eng::LocalLight& light : lights)
                {
                    const float scale = kFalloffReach / light.range;
                    eng::Camera moved;
                    moved.SetPosition(camera.Position() * scale);
                    moved.SetMatrices(xna::Matrix::CreateScale(1.0f / scale) * camera.View(), camera.Projection());
                    scaled_.push_back(moved);
                }
                for (gfx::IShadowReceiverEXT* effect : {static_cast<gfx::IShadowReceiverEXT*>(&inner_.Effect()), static_cast<gfx::IShadowReceiverEXT*>(&inner_.SkinnedEffect())})
                {
                    if (shadows == nullptr)
                    {
                        effect->setShadowsEnabledEXT(false);
                        effect->setShadowMapEXT(nullptr);
                        continue;
                    }
                    effect->setShadowMapEXT(&shadows->Map());
                    effect->setLightViewProjectionEXT(shadows->LightViewProjection());
                    // Twelve texels of depth: three, on a surface four times as steep to the light as
                    // to its side. The map is 2 radii wide and 4 deep, and depth is stored in half
                    // its range. SuggestedBias() assumes that everything lies as level ground does,
                    // which stripes walls under a high sun and loses shadows under a low one.
                    effect->setShadowDepthBiasEXT(3.0f / static_cast<float>(shadows->Size()) + 1.5f * std::ldexp(1.0f, -shadows->PrecisionBits()));
                    effect->setShadowFilterRadiusEXT(1);
                }
                lighting_ = lighting;
                lampOnly_ = false;
            }

            /** @brief Takes everything but the lamps away from both effects, or gives it back. */
            void leaveLampsOnly(bool only)
            {
                if (lampOnly_ == only) { return; }
                lampOnly_ = only;
                const auto set = [&](auto& effect) {
                    const xna::Vector3 none{0.0f, 0.0f, 0.0f};
                    effect.setAmbientLightColorProperty(only ? none : lighting_.ambientColor * inner_.Settings().exposure);
                    // What is added to a picture that has its fog already must fade into nothing.
                    effect.setFogColorProperty(only ? none : lighting_.fogColor);
                    effect.getDirectionalLight1Property().setEnabledProperty(!only && !lighting_.defaultLighting && !lighting_.fillLights.empty());
                    effect.getDirectionalLight2Property().setEnabledProperty(!only && !lighting_.defaultLighting && lighting_.fillLights.size() > 1);
                };
                set(inner_.Effect());
                set(inner_.SkinnedEffect());
            }

            /**
             * @brief The colour a thing fades into: that of the sky behind it.
             *
             * One for the whole thing, so what is seen on more than one side at once wants to be in pieces. What reaches
             * round whoever looks, as the sea does, takes the colour of the side that is looked at.
             */
            [[nodiscard]] xna::Vector3 hazeBehind(const eng::RenderItem& item, const eng::Camera& camera) const
            {
                const xna::Vector3 eye = camera.Position();
                const xna::Matrix& view = camera.View();
                const float around = item.bounds.Radius;
                const float x = item.bounds.Center.X - eye.X - view.M13 * around, z = item.bounds.Center.Z - eye.Z - view.M33 * around;
                const float along = ((std::atan2(x, -z) - haze.turned) / (2.0f * kPi) + 0.5f) * Haze::kRound - 0.5f, whole = std::floor(along), part = along - whole;
                const auto at = [&](int step) { return haze.round[static_cast<std::size_t>(((step % Haze::kRound) + Haze::kRound) % Haze::kRound)]; };
                const xna::Vector3 sky = at(static_cast<int>(whole)) * (1.0f - part) + at(static_cast<int>(whole) + 1) * part;
                return lighting_.fogColor * (1.0f - haze.share) + sky * haze.share;
            }

            bool Apply(gfx::GraphicsDevice& device, const eng::RenderItem& item, eng::RenderBucket bucket,
                       const eng::Camera& camera, const eng::FallbackSink& fallback) override
            {
                gfx::PunctualLightEXT punctual;
                // The effect weakens a light by 1 / (1 + d * d) of the plain distance, which leaves
                // nothing of a lamp in a scene measured in pixels. Studio's rule is (1 - d / range)^2,
                // in any unit. So an item is drawn in a space where its light reaches kFalloffReach
                // units: there the two agree to within 0.07. View space, and with it fog, stays the same.
                float scale = 1.0f;
                const eng::Camera* seenFrom = &camera;
                eng::RenderItem drawn = item;
                const auto* options = static_cast<const ItemOptions*>(item.userData);
                if (options != nullptr && options->light >= 0)
                {
                    const auto chosen = static_cast<std::size_t>(options->light);
                    const eng::LocalLight& light = lights[chosen];
                    scale = kFalloffReach / light.range;
                    seenFrom = &scaled_[chosen];
                    drawn.world = item.world * xna::Matrix::CreateScale(scale);
                    punctual.Kind = light.kind == eng::LocalLight::Kind::Spot ? gfx::PunctualLightKindEXT::Spot : gfx::PunctualLightKindEXT::Point;
                    punctual.Position = light.position * scale;
                    punctual.Direction = light.direction;
                    punctual.DiffuseColor = light.color;
                    punctual.Range = kFalloffReach;
                    punctual.InnerAngle = light.innerAngle;
                    punctual.OuterAngle = light.outerAngle;
                }
                const bool lampOnly = options != nullptr && options->lampOnly;
                leaveLampsOnly(lampOnly);
                if (!lampOnly && haze.share > 0.0f && lighting_.fogEnabled)
                {
                    const xna::Vector3 behind = hazeBehind(item, camera);
                    inner_.Effect().setFogColorProperty(behind);
                    inner_.SkinnedEffect().setFogColorProperty(behind);
                }
                gfx::IShadowReceiverEXT& effect = item.bones != nullptr ? static_cast<gfx::IShadowReceiverEXT&>(inner_.SkinnedEffect()) : inner_.Effect();
                effect.setPunctualLightEXT(punctual);
                if (shadows != nullptr)
                {
                    effect.setLightViewProjectionEXT(xna::Matrix::CreateScale(1.0f / scale) * shadows->LightViewProjection());
                    effect.setShadowsEnabledEXT(!lampOnly && (options == nullptr || options->receiveShadows));
                }
                // Added to what a surface gives off: the only place in the effect for light that its own colour does not
                // dim. Asphalt in the shade has half of its light from there. What shines with a picture of its own is
                // left alone, as that picture would dim it; but not what has one and is out, as windows are by day.
                eng::Material mirrors;
                const auto glows = [](const eng::Material& material) { return material.emissiveTexture != nullptr && material.emissiveColor.X + material.emissiveColor.Y + material.emissiveColor.Z > 0.001f; };
                if (!lampOnly && sheen.X + sheen.Y + sheen.Z > 0.0f && item.material != nullptr && item.material->shading == eng::ShadingModel::PhysicallyBased && !glows(*item.material))
                {
                    mirrors = *item.material;
                    mirrors.emissiveTexture = nullptr;
                    mirrors.emissiveColor = mirrors.emissiveColor + sheen * mirrors.specularFactor;
                    drawn.material = &mirrors;
                }
                return inner_.Apply(device, drawn, bucket, *seenFrom, fallback);
            }

            [[nodiscard]] const gfx::BlendState& BlendStateFor(const eng::RenderItem& item) const override { return inner_.BlendStateFor(item); }

        private:
            static constexpr float kFalloffReach = 3.5f;

            std::vector<eng::Camera> scaled_;  ///< The frame's camera in the space of each light.
            const gfx::ImageBasedLightEXT nothing_;
            eng::ForwardLighting lighting_;
            bool lampOnly_ = false;
            std::shared_ptr<eng::StockMaterialBinder> stock_;
            CnaEngine::Enhanced::PbrMaterialBinder inner_;
        };

        /** @brief Of the sky, what a rough surface that is no metal mirrors, seen from anywhere. */
        constexpr float kMirroredByAll = 0.04f;
        /** @brief How far from the eye a thing is still mirrored in wet ground. */
        constexpr float kMirrored = 150.0f;
        /** @brief And in water, which lies open, with the far bank beyond it. */
        constexpr float kMirroredInWater = 300.0f;

        /** @brief Fewer of one kind than this are drawn one by one: a stream of places costs as much as a few draws. */
        constexpr std::size_t kFewInstances = 4;
    }

    struct SceneRenderer::Impl
    {
        int shadowTriangles = 0;
        std::array<double, 3> spent{};  ///< Milliseconds of the last `prepare`: finding what is seen, its lights, the shadow map.
        /** @brief What a mesh was uploaded from, kept where its form can change. */
        struct Shapeable
        {
            eng::MeshData data;
            std::vector<std::uint32_t> from;  ///< For each vertex, that of the model's part. Empty: the same one.
            float y = 1.0f;                   ///< What its Y was multiplied by.
        };
        /** @brief A mesh in the form that one entity has now. */
        struct Shaped
        {
            std::unique_ptr<gfx::DynamicVertexBuffer> vertices;
            eng::GpuMesh mesh;
            std::vector<float> weights;
            float reach = 0.0f;  ///< How far a vertex is from where it was at rest, at most.
            bool used = false;
        };
        /** @brief As much of a part as follows few enough joints for one draw. */
        struct SkinnedPiece
        {
            eng::GpuMesh mesh;
            std::vector<std::uint16_t> joints;  ///< Of the skin, in the order of the mesh's own indices.
            std::vector<float> reach;           ///< How far from each of them its vertices were bound.
            std::unique_ptr<Shapeable> shapeable;
        };
        struct GpuPart
        {
            eng::GpuMesh mesh;
            std::string name;
            int material = -1;
            std::size_t source = 0;  ///< Of the model's parts.
            std::optional<std::vector<SkinnedPiece>> pieces;  ///< Made when it is first animated.
            std::unique_ptr<Shapeable> shapeable;             ///< Of a part without a skin.
            bool lies = false;  ///< Whether nearly all of it looks up, as a street does: rain stays on it.
        };
        struct Model
        {
            Studio::MeshData source;
            std::vector<GpuPart> parts;
            std::vector<std::optional<Matrix>> restInverse;  ///< For each node, from the model to it, as the file was saved.
            std::vector<std::unique_ptr<gfx::Texture2D>> images;  ///< For each of the file's; null for one that is a file of its own.
            xna::BoundingSphere bounds;  ///< Of all the parts, as they stand in the file.
            bool bare = false;           ///< Whether parts of `source` have let go of their points: see `makeWhole`.
        };

        gfx::GraphicsDevice& device;
        const Studio::AssetDatabase& assets;
        eng::ForwardRenderer forward;
        MeshView meshView = MeshView::Picture;
        float glow = 1.0f;  ///< Of the scene.
        float wetness = 0.0f;  ///< Of the scene.
        std::shared_ptr<SceneBinder> binder;
        std::unique_ptr<eng::ShadowMap> shadowMap;
        bool shadowsUnavailable = false;

        /** @brief What wet ground mirrors: the scene as seen from as far under the ground as the eye is above it. */
        struct Mirror
        {
            std::unique_ptr<gfx::RenderTarget2D> sharp;  ///< Turned about, left for right: so it is seen by a camera like any other.
            std::unique_ptr<gfx::RenderTarget2D> soft;   ///< As it is laid over the picture: drawn out up and down, and strongest where water stands.
            std::unique_ptr<gfx::Texture2D> puddles;     ///< Where water stands, over and over: white, and grey where there is less.
            std::vector<gfx::VertexPositionColorTexture> sheet;
            float height = 0.0f;
            bool water = false;  ///< Whether what mirrors is water: in it a house hides the sky that would be there without it.
            int draws = 0, triangles = 0;  ///< What it took to draw.
            bool ready = false;  ///< For the picture that is drawn next.
            bool refused = false;
        };
        Mirror mirror;
        bool reflections = true;
        std::vector<std::size_t> ground;  ///< Which of the items are wet ground, level and flat; and once it is chosen, what mirrors.

        /** @brief What moves all the water there is. */
        struct Water
        {
            Waves waves;
            std::unique_ptr<gfx::Texture2D> picture;
            double moved = -1.0;  ///< When the picture was made, by the scene's clock.
            bool refused = false;
        };
        Water water;
        std::vector<std::pair<std::size_t, float>> waters;  ///< Which of the items are water, and how high its waves are.

        /** @brief A triangle of an `Occluder`. */
        struct Wall { Vector3 a, b, c, normal; };
        std::unordered_map<Uuid, std::vector<Wall>> wallsOf;            ///< Of each model that is one.
        std::vector<std::pair<Matrix, const std::vector<Wall>*>> walls; ///< Those of this frame, and where they stand.
        /** @brief What is hidden from one camera. */
        struct Sight
        {
            Occlusion occlusion;
            Matrix from;
            bool ready = false;
        };
        Sight sight, mirrored;  ///< From the camera, and from the one in the mirror.
        int hidden = 0;         ///< How many things the last picture did without.

        std::unordered_map<Uuid, std::unique_ptr<gfx::Texture2D>> textures;  ///< Null: tried and failed.
        std::map<std::pair<gfx::TextureAddressMode, gfx::TextureFilter>, gfx::SamplerState> samplers;
        std::unordered_map<Uuid, std::unique_ptr<Model>> models;             ///< Null: tried and failed.
        std::unordered_map<Uuid, std::unique_ptr<Studio::MaterialDocument>> materials;
        std::map<PrimitiveShape, eng::GpuMesh> primitives;
        std::map<std::pair<Uuid, const eng::GpuMesh*>, Shaped> shaped;       ///< By entity and the mesh at rest.

        /** @brief The characters of a font in one size, white on nothing, drawn when they are first needed. */
        struct GlyphPage
        {
            struct Place { int x = 0, y = 0, width = 0, height = 0, left = 0, top = 0; };
            int side = 256;
            int x = 1, y = 1, rowHeight = 0;
            std::vector<xna::Color> pixels;
            std::unordered_map<char32_t, Place> places;
            std::unique_ptr<gfx::Texture2D> texture;
        };
        Fonts fonts;
        std::map<std::pair<Uuid, int>, GlyphPage> pages;

        /** @brief The scene's sky as light. Of one environment map at a time, turned as the scene says. */
        struct Surroundings
        {
            Uuid map, panorama;
            EnvironmentLight light;  ///< Before it is turned; empty: tried and failed.
            Quaternion turn;
            std::unique_ptr<gfx::TextureCube> irradiance, specular;
            std::unique_ptr<gfx::Texture2D> table;
            int levels = 1;
        };
        std::optional<Surroundings> surroundings;
        Studio::SceneSkyPlan sky;
        std::map<Uuid, Studio::SceneSkySource> skySources;
        std::vector<gfx::VertexPositionColorTexture> dome;

        std::unique_ptr<gfx::BasicEffect> spriteEffect;
        std::unique_ptr<gfx::Texture2D> white;
        std::deque<std::vector<xna::Matrix>> palettes;  ///< Of this frame's animated models; a deque, as items point into it.
        std::deque<std::vector<Matrix>> borrowedPlaces;   ///< Of far models, which move as the model they stand for.
        std::size_t usedPlaces = 0;
        std::map<std::pair<const Model*, const Model*>, std::vector<int>> sameNodes;  ///< For each node of a far model, that of the model; -1 for none.
        std::size_t usedPalettes = 0;
        std::unique_ptr<gfx::Texture2D> dot;  ///< Round, and gone towards its edge.
        std::vector<Vector3> particleCorners;
        std::vector<Color> particleColors;
        std::vector<gfx::VertexPositionColorTexture> spriteVertices;

        eng::RenderQueue queue;
        std::vector<eng::RenderItem> items;
        std::vector<char> casts;
        std::vector<eng::RenderItem> shades;  // The shadow models: they cast, and are not drawn.
        eng::Material shade;
        struct Box { Vector3 low, high; };
        std::vector<Box> shadeBoxes;                   ///< Of each of the shades.
        std::vector<Box> boxes;                        ///< Of each item, in the scene: a ball round a street is a town.
        std::deque<eng::Material> lampMaterials;       ///< Those of surfaces that are drawn once more for another lamp.
        std::size_t usedLampMaterials = 0;
        std::map<const eng::Material*, const eng::Material*> lampMaterialOf;
        std::unordered_map<const eng::GpuMesh*, Box> meshBoxes;
        std::deque<SceneBinder::ItemOptions> options;  ///< For each item; a deque, as items point into it.
        std::vector<eng::RenderItem> seen;             ///< Of this view: what is in the picture, the many of a kind as one.
        std::deque<eng::InstanceSet> instances;        ///< Kept from frame to frame for their buffers.
        std::size_t usedInstances = 0;
        /** @brief Materials that several items share, by what they were made from and whether the item is mirrored. */
        /** @brief The materials of models and of material assets, as they were made: for each source, part and whether the
            thing is mirrored. Making one asks for its pictures by name, and a town asks for a thousand of them in every
            frame. They are as good as what they were made of, so they go whenever anything is read anew. */
        struct SurfaceKey
        {
            const void* source; int part; bool mirrored, wet; float waves;
            bool operator==(const SurfaceKey&) const = default;
        };
        struct SurfaceKeyHash
        {
            std::size_t operator()(const SurfaceKey& key) const { return std::hash<const void*>{}(key.source) * 31u + static_cast<std::size_t>(key.part + 2) * 4u + (key.mirrored ? 1u : 0u) + (key.wet ? 2u : 0u) + (key.waves > 0.0f ? 4001u : 0u); }
        };
        Uuid skyAverageOf;                 ///< The sky's picture whose colours are known.
        xna::Vector3 skyAverage{};         ///< What of it falls on ground and on walls, linear.
        std::array<xna::Vector3, SceneBinder::Haze::kRound> skyRound{};  ///< And its colour over the horizon as it is seen, all the way round.
        std::vector<float> nearEye;  ///< For each lamp of this frame, how much it counts for being near the eye: see `see`.
        std::unordered_map<SurfaceKey, std::unique_ptr<eng::Material>, SurfaceKeyHash> kept;
        float keptGlow = -1.0f;                    ///< The scene's glow the kept ones were made with.
        float keptWetness = 0.0f;                  ///< And its wetness.
        MeshView keptView = MeshView::Picture;     ///< And the view.
        std::vector<std::unique_ptr<eng::Material>> frameMaterials;
        std::size_t usedMaterials = 0;

        std::vector<std::string> problems;
        std::unordered_set<std::string> reported;

        Impl(gfx::GraphicsDevice& graphics, const Studio::AssetDatabase& database)
            : device(graphics), assets(database), forward(graphics),
              binder(std::make_shared<SceneBinder>(graphics, forward.StockBinder())), fonts(database)
        {
            forward.SetMaterialBinder(binder);
            spriteEffect = std::make_unique<gfx::BasicEffect>(device);
            white = std::make_unique<gfx::Texture2D>(device, 1, 1);
            const xna::Color pixel(255, 255, 255, 255);
            white->SetData(&pixel, 1);
            constexpr int kDot = 64;
            std::vector<xna::Color> soft;
            for (int i = 0; i < kDot * kDot; ++i)
            {
                const float x = (static_cast<float>(i % kDot) + 0.5f) / kDot * 2.0f - 1.0f, y = (static_cast<float>(i / kDot) + 0.5f) / kDot * 2.0f - 1.0f;
                const float inside = std::clamp(1.0f - (x * x + y * y), 0.0f, 1.0f);
                soft.emplace_back(255, 255, 255, static_cast<int>(std::lround(inside * inside * 255.0f)));
            }
            dot = std::make_unique<gfx::Texture2D>(device, kDot, kDot);
            dot->SetData(soft.data(), static_cast<int>(soft.size()));
        }

        void problem(std::string text)
        {
            if (reported.insert(text).second) { problems.push_back(std::move(text)); }
        }

        const Studio::AssetRecord* record(const Uuid& id, const char* what)
        {
            const Studio::AssetRecord* found = assets.find(id);
            if (found == nullptr) { problem(std::string{what} + " " + id.toString() + " is not in the project"); }
            else if (!found->sourcePresent) { problem("'" + found->sourcePath + "' is missing"); return nullptr; }
            return found;
        }

        /**
         * @brief How a texture is read, as its import settings say.
         * @param repeats What a texture does beyond its edge when nothing is said about it.
         */
        const gfx::SamplerState& sampler(const Uuid& id, bool repeats)
        {
            const Studio::AssetRecord* asset = assets.find(id);
            const std::string wrap = asset != nullptr ? asset->importerSettings["wrapMode"].asString() : std::string{};
            const std::string filter = asset != nullptr ? asset->importerSettings["filterMode"].asString() : std::string{};
            const auto address = wrap == "Mirror" ? gfx::TextureAddressMode::Mirror
                                 : wrap == "Wrap" || (wrap != "Clamp" && repeats) ? gfx::TextureAddressMode::Wrap : gfx::TextureAddressMode::Clamp;
            const auto read = filter == "Point" ? gfx::TextureFilter::Point : filter == "Anisotropic" ? gfx::TextureFilter::Anisotropic : gfx::TextureFilter::Linear;
            const auto [found, isNew] = samplers.try_emplace({address, read});
            if (isNew)
            {
                found->second.setAddressUProperty(address);
                found->second.setAddressVProperty(address);
                found->second.setFilterProperty(read);
            }
            return found->second;
        }

        /** @brief Half as wide and high. A transparent pixel gives no colour to its neighbours. */
        static Studio::StudioDecodedImage halved(const Studio::StudioDecodedImage& image)
        {
            Studio::StudioDecodedImage half = image;
            half.width = std::max(image.width / 2, decltype(image.width){1});
            half.height = std::max(image.height / 2, decltype(image.height){1});
            half.pixels.assign(static_cast<std::size_t>(half.width) * static_cast<std::size_t>(half.height) * 4, 0);
            const auto at = [&image](std::size_t x, std::size_t y) {
                return image.pixels.data() + (std::min(y, static_cast<std::size_t>(image.height) - 1) * static_cast<std::size_t>(image.width) + std::min(x, static_cast<std::size_t>(image.width) - 1)) * 4;
            };
            for (std::size_t y = 0; y < static_cast<std::size_t>(half.height); ++y)
            {
                for (std::size_t x = 0; x < static_cast<std::size_t>(half.width); ++x)
                {
                    unsigned colour[3]{}, plain[3]{}, alpha = 0;
                    for (const auto* from : {at(2 * x, 2 * y), at(2 * x + 1, 2 * y), at(2 * x, 2 * y + 1), at(2 * x + 1, 2 * y + 1)})
                    {
                        for (int c = 0; c < 3; ++c) { colour[c] += unsigned{from[c]} * from[3]; plain[c] += from[c]; }
                        alpha += from[3];
                    }
                    auto* to = half.pixels.data() + (y * static_cast<std::size_t>(half.width) + x) * 4;
                    for (int c = 0; c < 3; ++c) { to[c] = static_cast<std::uint8_t>(alpha > 0 ? (colour[c] + alpha / 2) / alpha : (plain[c] + 2) / 4); }
                    to[3] = static_cast<std::uint8_t>((alpha + 2) / 4);
                }
            }
            return half;
        }

        gfx::Texture2D* texture(const Uuid& id)
        {
            if (!id.isValid()) { return nullptr; }
            if (const auto found = textures.find(id); found != textures.end()) { return found->second.get(); }
            std::unique_ptr<gfx::Texture2D>& slot = textures[id];
            const Studio::AssetRecord* asset = record(id, "texture");
            if (asset == nullptr) { return nullptr; }
            const Studio::StudioImageDecodeResult decoded = Studio::studioDecodeImageFile(assets.resolvePath(asset->sourcePath));
            if (!decoded.succeeded()) { problem("'" + asset->sourcePath + "': " + decoded.error); return nullptr; }
            slot = uploadPicture(decoded.image, Studio::StudioTextureImportSettings::fromJson(asset->importerSettings).generateMipmaps, asset->sourcePath);
            return slot.get();
        }

        /** @return Null, and the reason noted, when the device refuses it. */
        std::unique_ptr<gfx::Texture2D> uploadPicture(Studio::StudioDecodedImage image, bool smaller, const std::string& name)
        {
            try
            {
                auto made = std::make_unique<gfx::Texture2D>(device, static_cast<int>(image.width), static_cast<int>(image.height), smaller, gfx::SurfaceFormat::Color);
                for (int level = 0; level < made->getLevelCountProperty(); ++level)
                {
                    if (level > 0) { image = halved(image); }
                    std::vector<xna::Color> pixels;
                    pixels.reserve(image.pixels.size() / 4);
                    for (std::size_t i = 0; i + 3 < image.pixels.size(); i += 4)
                    {
                        pixels.emplace_back(static_cast<int>(image.pixels[i]), static_cast<int>(image.pixels[i + 1]), static_cast<int>(image.pixels[i + 2]), static_cast<int>(image.pixels[i + 3]));
                    }
                    made->SetData(level, nullptr, pixels.data(), 0, static_cast<int>(pixels.size()));
                }
#if !defined(_WIN32)
                // The host has told the device that nothing is to be kept for a lost context. The picture lets go of
                // its copy then, but the renderer was given a share of it when the picture was made and holds on.
                made->GetRenderer().ShareCpuPixels(nullptr);
#endif
                return made;
            }
            catch (const std::exception& error) { problem("'" + name + "': " + error.what()); }
            return nullptr;
        }

        std::vector<SkinnedPiece> makePieces(const Studio::MeshPart& part, const Studio::ModelSkin& skin)
        {
            std::vector<SkinnedPiece> pieces;
            Studio::MeshPart cut;
            std::vector<std::uint32_t> cutFrom;
            std::vector<std::uint16_t> joints;
            std::vector<int> slotOf(skin.joints.size(), -1);
            std::unordered_map<std::uint32_t, std::uint32_t> vertexOf;
            const auto finish = [&] {
                if (cut.indices.empty()) { return; }
                std::vector<float> reach(joints.size(), 0.0f);
                for (std::size_t i = 0; i < joints.size(); ++i)
                {
                    const Matrix bind = Studio::invert(skin.inverseBind[joints[i]]).value_or(Matrix{});
                    for (std::size_t v = 0; v < cut.vertices.size(); ++v)
                    {
                        for (std::size_t k = 0; k < 4; ++k)
                        {
                            if (cut.influences[v].weights[k] > 0.0f && cut.influences[v].joints[k] == i) { reach[i] = std::max(reach[i], length(cut.vertices[v].position - Vector3{bind.m41, bind.m42, bind.m43})); }
                        }
                    }
                }
                eng::MeshData data = prepare(cut, false);
                pieces.push_back({eng::GpuMesh::Upload(device, data, layoutOf(data)), std::exchange(joints, {}), std::move(reach), {}});
                if (!part.shapes.empty()) { pieces.back().shapeable = std::make_unique<Shapeable>(std::move(data), std::move(cutFrom), 1.0f); }
                cutFrom.clear();
                cut = {};
                std::ranges::fill(slotOf, -1);
                vertexOf.clear();
            };
            for (std::size_t triangle = 0; triangle + 2 < part.indices.size(); triangle += 3)
            {
                std::set<std::uint16_t> fresh;
                for (std::size_t corner = 0; corner < 3; ++corner)
                {
                    const Studio::MeshInfluence& influence = part.influences[part.indices[triangle + corner]];
                    for (std::size_t k = 0; k < 4; ++k) { if (influence.weights[k] > 0.0f && slotOf[influence.joints[k]] < 0) { fresh.insert(influence.joints[k]); } }
                }
                if (joints.size() + fresh.size() > static_cast<std::size_t>(gfx::SkinnedPbrEffect::MaxBones))
                {
                    finish();
                    triangle -= 3;  // Once more, for the next piece.
                    continue;
                }
                for (const std::uint16_t joint : fresh) { slotOf[joint] = static_cast<int>(joints.size()); joints.push_back(joint); }
                for (std::size_t corner = 0; corner < 3; ++corner)
                {
                    const std::uint32_t from = part.indices[triangle + corner];
                    const auto [place, added] = vertexOf.try_emplace(from, static_cast<std::uint32_t>(cut.vertices.size()));
                    if (added)
                    {
                        cut.vertices.push_back(part.bound[from]);
                        cutFrom.push_back(from);
                        Studio::MeshInfluence influence = part.influences[from];
                        for (std::size_t k = 0; k < 4; ++k) { influence.joints[k] = influence.weights[k] > 0.0f ? static_cast<std::uint16_t>(slotOf[influence.joints[k]]) : std::uint16_t{0}; }
                        cut.influences.push_back(influence);
                    }
                    cut.indices.push_back(place->second);
                }
            }
            finish();
            return pieces;
        }

        static eng::VertexLayout layoutOf(const eng::MeshData& data)
        {
            return data.blendIndices.empty() ? eng::VertexLayout::PositionNormalTangentTexture() : eng::VertexLayout::PositionNormalTangentTextureSkinned();
        }

        eng::GpuMesh upload(const Studio::MeshPart& part)
        {
            const eng::MeshData data = prepare(part, false);
            return eng::GpuMesh::Upload(device, data, layoutOf(data));
        }

        static eng::MeshData prepare(const Studio::MeshPart& part, bool importedYDown)
        {
            // Mirroring Y leaves an import, which winds its faces along the normals in a +Y down
            // space, clockwise in this one; the indices stay as they are.
            const float y = importedYDown ? -1.0f : 1.0f;
            eng::MeshData data;
            data.positions.reserve(part.vertices.size());
            for (const Studio::MeshVertex& vertex : part.vertices)
            {
                data.positions.emplace_back(vertex.position.x, vertex.position.y * y, vertex.position.z);
                data.normals.emplace_back(vertex.normal.x, vertex.normal.y * y, vertex.normal.z);
                data.texCoords0.emplace_back(vertex.texCoord.x, vertex.texCoord.y);
            }
            // Every triangle the other way round, and drawn so (`newMaterial`). Which side is culled stays
            // as it was; but a surface of two sides has the normal of its back turned by the effect, and
            // the effect takes for the back what is wound as glTF winds a back, seen on the screen. Wound
            // as XNA does it, it was the front that got the normal of the back, and both were lit wrongly.
            data.indices = part.indices;
            for (std::size_t corner = 0; corner + 2 < data.indices.size(); corner += 3) { std::swap(data.indices[corner + 1], data.indices[corner + 2]); }
            data.ComputeTangents();
            // The engine's bitangent runs with v, which is down the picture. In a normal map as glTF has
            // it, and as Studio's materials do, green is up the picture.
            for (xna::Vector4& tangent : data.tangents) { tangent.W = -tangent.W; }
            if (importedYDown || part.influences.empty()) { return data; }
            for (const Studio::MeshInfluence& influence : part.influences)
            {
                data.blendIndices.push_back({static_cast<std::uint8_t>(influence.joints[0]), static_cast<std::uint8_t>(influence.joints[1]), static_cast<std::uint8_t>(influence.joints[2]), static_cast<std::uint8_t>(influence.joints[3])});
                data.blendWeights.emplace_back(influence.weights[0], influence.weights[1], influence.weights[2], influence.weights[3]);
            }
            return data;
        }

        /** @brief @p rest, or what it is with @p weights of the shapes of @p part, for this entity. */
        const eng::GpuMesh& inShape(const Uuid& entity, const eng::GpuMesh& rest, const Shapeable* shapeable, const Studio::MeshPart& part, const std::vector<float>* weights, float* reach = nullptr)
        {
            if (shapeable == nullptr || weights == nullptr || *weights == part.shapeWeights) { return rest; }
            Shaped& made = shaped[{entity, &rest}];
            made.used = true;
            if (made.weights != *weights || made.vertices == nullptr)
            {
                try
                {
                    const std::vector<Studio::MeshVertex> now = Studio::shapedVertices(part, *weights);
                    eng::MeshData data = shapeable->data;
                    made.reach = 0.0f;
                    for (std::size_t i = 0; i < data.positions.size(); ++i)
                    {
                        const Studio::MeshVertex& vertex = now[shapeable->from.empty() ? i : shapeable->from[i]];
                        const xna::Vector3 at{vertex.position.x, vertex.position.y * shapeable->y, vertex.position.z};
                        made.reach = std::max(made.reach, xna::Vector3::Distance(at, data.positions[i]));
                        data.positions[i] = at;
                        data.normals[i] = {vertex.normal.x, vertex.normal.y * shapeable->y, vertex.normal.z};
                    }
                    const eng::VertexLayout layout = layoutOf(data);
                    const eng::InterleavedVertices packed = eng::Interleave(data, layout);
                    if (made.vertices == nullptr) { made.vertices = std::make_unique<gfx::DynamicVertexBuffer>(device, layout.Declaration(), packed.vertexCount, gfx::BufferUsage::WriteOnly); }
                    // Discarding is allowed while it is still what was drawn last, and does not wait for that.
                    made.vertices->SetDataRawWithOptionsEXT(packed.bytes.data(), packed.vertexCount, packed.stride, gfx::SetDataOptions::Discard);
                    made.mesh = eng::GpuMesh::Borrow(*made.vertices, *rest.Indices(), packed.vertexCount, rest.PrimitiveCount(), data.Bounds(), rest.Attributes());
                    made.weights = *weights;
                }
                catch (const std::exception& error)
                {
                    problem("model part '" + part.name + "': " + error.what());
                    shaped.erase({entity, &rest});
                    return rest;
                }
            }
            if (reach != nullptr) { *reach = made.reach; }
            return made.mesh;
        }

        const eng::GpuMesh& primitive(PrimitiveShape shape)
        {
            const auto found = primitives.find(shape);
            if (found != primitives.end()) { return found->second; }
            return primitives.emplace(shape, upload(primitiveMesh(shape).parts.front())).first->second;
        }

        /** @brief Has the points of a model whose parts have let go of theirs, read from its file again. */
        void makeWhole(const Uuid& id, Model& model)
        {
            if (!model.bare) { return; }
            model.bare = false;
            const Studio::AssetRecord* asset = assets.find(id);
            if (asset == nullptr) { return; }
            Studio::ModelImportResult again = Studio::loadModel(assets.resolvePath(asset->sourcePath), Studio::ModelImportSettings::fromJson(asset->importerSettings));
            if (!again.succeeded || again.mesh.parts.size() != model.source.parts.size()) { return; }
            for (std::size_t i = 0; i < again.mesh.parts.size(); ++i)
            {
                Studio::MeshPart& part = model.source.parts[i];
                if (part.vertices.empty()) { part.vertices = std::move(again.mesh.parts[i].vertices); }
                if (part.indices.empty()) { part.indices = std::move(again.mesh.parts[i].indices); }
            }
        }

        /** @param whole Whether whoever asks reads the model's points: physics does, which makes shapes of them. */
        Model* model(const Uuid& id, bool whole = false)
        {
            if (!id.isValid()) { return nullptr; }
            if (const auto found = models.find(id); found != models.end())
            {
                if (whole && found->second != nullptr) { makeWhole(id, *found->second); }
                return found->second.get();
            }
            std::unique_ptr<Model>& slot = models[id];
            const Studio::AssetRecord* asset = record(id, "model");
            if (asset == nullptr) { return nullptr; }
            Studio::ModelImportResult imported = Studio::loadModel(assets.resolvePath(asset->sourcePath), Studio::ModelImportSettings::fromJson(asset->importerSettings));
            for (const Studio::ModelImportWarning& warning : imported.warnings) { problem("'" + asset->sourcePath + "' " + warning.subject + ": " + warning.reason); }
            if (!imported.succeeded) { problem("'" + asset->sourcePath + "' cannot be read as a model"); return nullptr; }
            auto made = std::make_unique<Model>();
            std::vector<Box> partBoxes;  // As `prepare` turns the vertices: Y goes the other way.
            for (const Studio::MeshPart& part : imported.mesh.parts)
            {
                if (part.vertices.empty() || part.indices.size() < 3) { continue; }
                try
                {
                    eng::MeshData data = prepare(part, true);
                    const bool lies = looksUp(data);
                    made->parts.push_back({eng::GpuMesh::Upload(device, data, layoutOf(data)), part.name, part.materialIndex, static_cast<std::size_t>(&part - imported.mesh.parts.data()), {}, {}, lies});
                    Box box{part.vertices.front().position, part.vertices.front().position};
                    for (const Studio::MeshVertex& vertex : part.vertices)
                    {
                        box.low = {std::min(box.low.x, vertex.position.x), std::min(box.low.y, vertex.position.y), std::min(box.low.z, vertex.position.z)};
                        box.high = {std::max(box.high.x, vertex.position.x), std::max(box.high.y, vertex.position.y), std::max(box.high.z, vertex.position.z)};
                    }
                    partBoxes.push_back({{box.low.x, -box.high.y, box.low.z}, {box.high.x, -box.low.y, box.high.z}});
                    if (!part.shapes.empty() && part.skin < 0) { made->parts.back().shapeable = std::make_unique<Shapeable>(std::move(data), std::vector<std::uint32_t>{}, -1.0f); }
                }
                catch (const std::exception& error) { problem("'" + asset->sourcePath + "' part '" + part.name + "': " + error.what()); }
            }
            made->source = std::move(imported.mesh);
            // The points of a part are on the graphics card now. To draw it, only a part that is bent or changes its
            // form is ever read again; of all others the names, the nodes and the materials are enough.
            for (Studio::MeshPart& part : made->source.parts)
            {
                if (whole || part.skin >= 0 || !part.shapes.empty()) { continue; }
                made->bare = true;
                std::vector<Studio::MeshVertex>{}.swap(part.vertices);  // `= {}` would empty them and keep their memory.
                std::vector<std::uint32_t>{}.swap(part.indices);
            }
            for (Studio::MeshImage& image : made->source.images)
            {
                std::unique_ptr<gfx::Texture2D>& picture = made->images.emplace_back();
                if (image.bytes.empty()) { continue; }
                const std::string name = asset->sourcePath + "' picture '" + image.name;
                Studio::StudioImageDecodeResult decoded = Studio::studioDecodeImage(image.bytes, name);
                image.bytes = {};
                if (!decoded.succeeded()) { problem("'" + name + "': " + decoded.error); continue; }
                picture = uploadPicture(std::move(decoded.image), true, name);
            }
            // The file names its pictures from where it lies, the project from its own directory.
            const std::filesystem::path folder = std::filesystem::path{asset->sourcePath}.parent_path();
            for (Studio::MeshMaterial& one : made->source.materials)
            {
                for (std::string* path : {&one.diffuseTexturePath, &one.normalTexturePath, &one.metallicRoughnessTexturePath, &one.emissiveTexturePath, &one.occlusionTexturePath})
                {
                    if (!path->empty() && !path->starts_with('#')) { *path = (folder / *path).lexically_normal().generic_string(); }
                }
            }
            for (std::size_t i = 0; i < made->parts.size(); ++i)
            {
                const xna::BoundingSphere one = eng::WorldBounds(made->parts[i].mesh, xna::Matrix::getIdentityProperty());
                made->bounds = i == 0 ? one : xna::BoundingSphere::CreateMerged(made->bounds, one);
                // One that changes its form has the ball of its present one.
                if (made->parts[i].shapeable == nullptr && i < partBoxes.size()) { meshBoxes[&made->parts[i].mesh] = partBoxes[i]; }
            }
            for (const Matrix& place : Studio::ModelPose{made->source}.places(made->source)) { made->restInverse.push_back(Studio::invert(place)); }
            slot = std::move(made);
            return slot.get();
        }

        const Studio::MaterialDocument* material(const Uuid& id)
        {
            if (!id.isValid()) { return nullptr; }
            if (const auto found = materials.find(id); found != materials.end()) { return found->second.get(); }
            std::unique_ptr<Studio::MaterialDocument>& slot = materials[id];
            auto made = std::make_unique<Studio::MaterialDocument>();
            const Studio::AssetRecord* asset = record(id, "material");
            if (asset == nullptr) { return nullptr; }
            if (Studio::resolveMaterialDocument(assets, id, *made) != Studio::MaterialResolveProblem::None)
            {
                problem("'" + asset->sourcePath + "' cannot be read as a material");
                return nullptr;
            }
            slot = std::move(made);
            return slot.get();
        }

        static void blank(eng::Material& fresh)
        {
            fresh = {};
            fresh.shading = eng::ShadingModel::PhysicallyBased;
            fresh.roughness = 0.7f;
            fresh.frontFace = eng::FrontFace::CounterClockwise;  // As `prepare` winds every mesh.
        }

        /** @brief A material for this frame only. */
        eng::Material& newMaterial()
        {
            if (usedMaterials == frameMaterials.size()) { frameMaterials.push_back(std::make_unique<eng::Material>()); }
            eng::Material& fresh = *frameMaterials[usedMaterials++];
            blank(fresh);
            return fresh;
        }

        static void setAlpha(eng::Material& target, Studio::MeshAlphaMode mode, float alpha, float cutoff)
        {
            target.alpha = alpha;
            target.alphaCutoff = cutoff;
            target.straightAlpha = true;
            target.blend = mode == Studio::MeshAlphaMode::Mask    ? eng::BlendMode::AlphaTest
                           : mode == Studio::MeshAlphaMode::Blend ? eng::BlendMode::AlphaBlend
                                                                  : eng::BlendMode::Opaque;
        }

        void apply(eng::Material& target, const Studio::MaterialDocument& source)
        {
            target.name = source.name;
            target.diffuseColor = toXna(source.diffuseColor);
            target.emissiveColor = toXna(source.emissiveColor);
            target.metallic = source.metallic;
            target.roughness = std::clamp(source.roughness, kSmoothestReflection, kRoughestReflection);
            target.specularFactor = 1.0f;
            setAlpha(target, source.alphaMode, source.alpha, source.alphaCutoff);
            target.doubleSided = source.doubleSided;
            target.baseTexture = texture(source.diffuseTexture);
            target.normalTexture = texture(source.normalTexture);
            target.emissiveTexture = texture(source.emissiveTexture);
            target.occlusionRoughnessMetallicTexture = texture(source.metallicRoughnessTexture);
            // One way of reading for all the maps: they lie on each other.
            for (const Uuid& map : {source.metallicRoughnessTexture, source.emissiveTexture, source.normalTexture, source.diffuseTexture})
            {
                if (map.isValid()) { target.sampler = &sampler(map, true); }
            }
            // The effect reads occlusion from the same image. A separate one is not drawn.
            const bool shared = source.occlusionTexture == source.metallicRoughnessTexture;
            target.occlusionStrength = shared ? 1.0f : 0.0f;
            if (source.occlusionTexture.isValid() && !shared) { problem("material '" + source.name + "': an occlusion map of its own is not drawn; use the red channel of the metallic-roughness map"); }
        }

        void apply(eng::Material& target, const Model& owner, const Studio::MeshMaterial& source)
        {
            target.sampler = nullptr;
            const auto byPath = [&](const std::string& path) -> gfx::Texture2D* {
                if (path.empty()) { return nullptr; }
                if (path.front() == '#')
                {
                    const std::size_t index = std::strtoul(path.c_str() + 1, nullptr, 10);
                    if (target.sampler == nullptr) { target.sampler = &sampler({}, true); }
                    return index < owner.images.size() ? owner.images[index].get() : nullptr;
                }
                const Studio::AssetRecord* found = assets.findByPath(path);
                if (found == nullptr) { problem("material '" + source.name + "': '" + path + "' is not in the project"); return nullptr; }
                if (target.sampler == nullptr) { target.sampler = &sampler(found->id, true); }
                return texture(found->id);
            };
            target.name = source.name;
            target.diffuseColor = toXna(source.diffuseColor);
            target.emissiveColor = toXna(source.emissiveColor);
            target.metallic = source.metallic;
            target.roughness = source.specularFactor > 0.0f ? std::clamp(source.roughness, kSmoothestReflection, kRoughestReflection) : kNoReflection;
            target.specularFactor = source.specularFactor;
            setAlpha(target, source.alphaMode, source.alpha, source.alphaCutoff);
            target.doubleSided = source.doubleSided;
            target.baseTexture = byPath(source.diffuseTexturePath);
            target.normalTexture = byPath(source.normalTexturePath);
            target.emissiveTexture = byPath(source.emissiveTexturePath);
            target.occlusionRoughnessMetallicTexture = byPath(source.metallicRoughnessTexturePath);
            target.occlusionStrength = !source.occlusionTexturePath.empty() && source.occlusionTexturePath == source.metallicRoughnessTexturePath ? 1.0f : 0.0f;
        }

        /** @brief Whether the view shows a number of the surface, which no light may change. */
        [[nodiscard]] bool isFlat() const { return meshView == MeshView::Color || meshView == MeshView::Metallic || meshView == MeshView::Roughness; }

        void showInstead(eng::Material& surface) const
        {
            if (meshView == MeshView::Picture) { return; }
            const auto grey = [](float part) {
                const auto byte = static_cast<std::uint8_t>(std::lround(std::clamp(part, 0.0f, 1.0f) * 255.0f));
                return toLinear(Color{byte, byte, byte, 255});
            };
            if (meshView == MeshView::Light) { surface.diffuseColor = {1.0f, 1.0f, 1.0f}; }
            if (meshView == MeshView::Metallic) { surface.diffuseColor = grey(surface.metallic); }
            if (meshView == MeshView::Roughness) { surface.diffuseColor = grey(surface.roughness); }
            if (meshView != MeshView::Color) { surface.baseTexture = nullptr; }
            if (isFlat()) { surface.normalTexture = nullptr; }
            surface.occlusionRoughnessMetallicTexture = nullptr;
            surface.occlusionStrength = 0.0f;
            surface.emissiveTexture = nullptr;
            surface.emissiveColor = {0.0f, 0.0f, 0.0f};
            surface.metallic = 0.0f;
            if (isFlat()) { surface.roughness = kNoReflection; }
        }

        void add(const eng::GpuMesh& mesh, eng::Material& surface, const Matrix& matrix, bool castsShadow, bool receivesShadow)
        {
            if (meshView == MeshView::Nothing) { return; }
            eng::RenderItem item;
            item.mesh = &mesh;
            item.material = &surface;
            item.world = toXna(matrix);
            item.bounds = eng::WorldBounds(mesh, item.world);
            item.userData = &options.emplace_back(receivesShadow, -1);
            items.push_back(item);
            casts.push_back(castsShadow ? 1 : 0);
            boxes.push_back(boxOf(mesh, matrix, item.bounds));
        }

        /** @brief The box around a mesh where it stands; that of its ball where the mesh has none. */
        [[nodiscard]] Box boxOf(const eng::GpuMesh& mesh, const Matrix& matrix, const xna::BoundingSphere& ball) const
        {
            const Vector3 middle{ball.Center.X, ball.Center.Y, ball.Center.Z}, reach{ball.Radius, ball.Radius, ball.Radius};
            Box box{middle - reach, middle + reach};
            if (const auto known = meshBoxes.find(&mesh); known != meshBoxes.end())
            {
                const auto& [low, high] = known->second;
                const Vector3 centre = Studio::transformPosition(matrix, (low + high) * 0.5f), half = (high - low) * 0.5f;
                const Vector3 wide{std::fabs(matrix.m11) * half.x + std::fabs(matrix.m21) * half.y + std::fabs(matrix.m31) * half.z,
                                   std::fabs(matrix.m12) * half.x + std::fabs(matrix.m22) * half.y + std::fabs(matrix.m32) * half.z,
                                   std::fabs(matrix.m13) * half.x + std::fabs(matrix.m23) * half.y + std::fabs(matrix.m33) * half.z};
                box = {centre - wide, centre + wide};
            }
            return box;
        }

        /** @brief Whether nearly all of @p mesh looks up, by its area. */
        [[nodiscard]] static bool looksUp(const eng::MeshData& mesh)
        {
            if (mesh.normals.size() != mesh.positions.size()) { return false; }
            float up = 0.0f, all = 0.0f;
            for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
            {
                const std::size_t a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
                const xna::Vector3 one = mesh.positions[b] - mesh.positions[a], other = mesh.positions[c] - mesh.positions[a];
                const float area = xna::Vector3::Cross(one, other).Length();
                all += area;
                if (mesh.normals[a].Y + mesh.normals[b].Y + mesh.normals[c].Y > 2.1f) { up += area; }
            }
            return all > 0.0f && up > 0.7f * all;
        }

        /** @brief What water does to a surface: it fills what is rough about it and lets less light out again. */
        void moisten(eng::Material& surface) const
        {
            surface.diffuseColor = surface.diffuseColor * (1.0f - 0.38f * wetness);
            // What reflects nothing dry, as leaves and earth in a painted picture, is only darker.
            if (surface.specularFactor <= 0.0f || surface.roughness >= kNoReflection) { return; }
            surface.roughness = std::max(surface.roughness * (1.0f - 0.7f * wetness), kSmoothestReflection);
            surface.normalScale *= 1.0f - 0.55f * wetness;
        }

        /** @brief Makes a surface water: the moving picture of the waves is its relief, as wide on it as they are. */
        void wave(eng::Material& surface, const Studio::MeshPart& part, float waves)
        {
            if (!water.picture && !water.refused)
            {
                try { water.picture = std::make_unique<gfx::Texture2D>(device, Waves::kSide, Waves::kSide, true, gfx::SurfaceFormat::Color); }
                catch (const std::exception& error) { water.refused = true; problem(std::string{"water has no waves: "} + error.what()); }
                water.moved = -1.0;
            }
            if (!water.picture) { return; }
            surface.normalTexture = water.picture.get();
            surface.normalScale = waves;
            surface.sampler = &gfx::SamplerState::AnisotropicWrap;
            // How much of a picture lies on a metre of the model is known from its first triangle.
            for (std::size_t i = 0; i + 2 < part.indices.size(); i += 3)
            {
                const Studio::MeshVertex &a = part.vertices[part.indices[i]], &b = part.vertices[part.indices[i + 1]], &c = part.vertices[part.indices[i + 2]];
                const float wide = length(cross(b.position - a.position, c.position - a.position));
                const float seen = std::fabs((b.texCoord.x - a.texCoord.x) * (c.texCoord.y - a.texCoord.y) - (b.texCoord.y - a.texCoord.y) * (c.texCoord.x - a.texCoord.x));
                if (wide < 1.0e-6f || seen < 1.0e-9f) { continue; }
                const float scale = 1.0f / (Waves::kMetres * std::sqrt(seen / wide));
                surface.uvScale = {scale, scale};
                break;
            }
        }

        /** @brief Lets the waves be where they are by now, when any water is in the picture. Thirty times a second is enough. */
        void moveWater(double now)
        {
            if (waters.empty() || !water.picture || (water.moved >= 0.0 && now >= water.moved && now - water.moved < 0.03)) { return; }
            water.moved = now;
            water.waves.moveTo(now);
            for (int level = 0; level < water.picture->getLevelCountProperty(); ++level)
            {
                const std::vector<std::uint8_t> bytes = water.waves.picture(level);
                std::vector<xna::Color> pixels;
                pixels.reserve(bytes.size() / 4);
                for (std::size_t i = 0; i < bytes.size(); i += 4) { pixels.emplace_back(static_cast<int>(bytes[i]), static_cast<int>(bytes[i + 1]), static_cast<int>(bytes[i + 2]), 255); }
                water.picture->SetData(level, nullptr, pixels.data(), 0, static_cast<int>(pixels.size()));
            }
        }

        /** @brief A material as @p fill makes it, or the one that was made of the same @p source for an item before. */
        template <typename Fill>
        eng::Material& surfaceOf(const void* source, int part, const Matrix& matrix, bool wet, Fill&& fill, float waves = 0.0f)
        {
            const bool mirrored = determinant3(matrix) < 0.0f;
            std::unique_ptr<eng::Material>* known = source != nullptr ? &kept[{source, part, mirrored, wet, waves}] : nullptr;
            if (known != nullptr && *known != nullptr) { return **known; }
            // One of a source is kept for the frames to come; one of no source is this item's alone and this frame's.
            if (known != nullptr) { *known = std::make_unique<eng::Material>(); blank(**known); }
            eng::Material& surface = known != nullptr ? **known : newMaterial();
            fill(surface);
            surface.emissiveColor = surface.emissiveColor * glow;
            if (wet) { moisten(surface); }
            showInstead(surface);
            if (mirrored) { surface.frontFace = eng::FrontFace::Clockwise; }
            return surface;
        }

        /** @brief Draws @p part as @p places have it. @return False when it is to be drawn as it is. */
        bool addSkinned(const Model& model, GpuPart& part, eng::Material& surface, const Matrix& matrix, const std::vector<Matrix>& places, const std::vector<float>* weights, const ModelRenderer& renderer)
        {
            const Studio::MeshPart& source = model.source.parts[part.source];
            if (source.skin < 0) { return false; }
            if (!device.SupportsRendererFeatureEXT(CNA::RendererFeature::SkinnedPbrEffectShading)) { problem("this renderer does not bend models with a skeleton"); return false; }
            const Studio::ModelSkin& skin = model.source.skins[static_cast<std::size_t>(source.skin)];
            if (!part.pieces)
            {
                part.pieces.emplace();
                try { part.pieces = makePieces(source, skin); }
                catch (const std::exception& error) { problem("model part '" + part.name + "': " + error.what()); }
            }
            const std::vector<Matrix> palette = skinPalette(skin, places);
            const Matrix sized = Studio::createScale({model.source.scale, model.source.scale, model.source.scale});
            const auto largest = [](const Matrix& m) { return std::max({length({m.m11, m.m12, m.m13}), length({m.m21, m.m22, m.m23}), length({m.m31, m.m32, m.m33})}); };
            for (const SkinnedPiece& piece : *part.pieces)
            {
                if (usedPalettes == palettes.size()) { palettes.emplace_back(); }
                std::vector<xna::Matrix>& bones = palettes[usedPalettes++];
                bones.clear();
                float further = 0.0f;
                const eng::GpuMesh& mesh = inShape(renderer.entity().id(), piece.mesh, piece.shapeable.get(), source, weights, &further);
                Vector3 low, high;
                for (std::size_t i = 0; i < piece.joints.size(); ++i)
                {
                    const Matrix bone = Studio::multiply(palette[piece.joints[i]], sized);
                    bones.push_back(toXna(bone));
                    // Each vertex is between where its joints alone would have it, so balls round the joints hold them all.
                    const Matrix& joint = places[static_cast<std::size_t>(skin.joints[piece.joints[i]])];
                    const Vector3 at = Studio::transformPosition(sized, {joint.m41, joint.m42, joint.m43});
                    const float reach = (piece.reach[i] + further) * largest(bone);
                    const Vector3 from = at - Vector3{reach, reach, reach}, to = at + Vector3{reach, reach, reach};
                    low = i == 0 ? from : Vector3{std::min(low.x, from.x), std::min(low.y, from.y), std::min(low.z, from.z)};
                    high = i == 0 ? to : Vector3{std::max(high.x, to.x), std::max(high.y, to.y), std::max(high.z, to.z)};
                }
                const std::size_t before = items.size();
                add(mesh, surface, matrix, renderer.castShadows, renderer.receiveShadows);
                if (items.size() == before) { return true; }
                items.back().bones = &bones;
                items.back().bounds = {toXna(Studio::transformPosition(matrix, (low + high) * 0.5f)), length(high - low) * 0.5f * largest(matrix)};
                const xna::BoundingSphere& ball = items.back().bounds;
                const Vector3 middle{ball.Center.X, ball.Center.Y, ball.Center.Z}, round{ball.Radius, ball.Radius, ball.Radius};
                boxes.back() = {middle - round, middle + round};
            }
            return true;
        }

        /** @brief @p matrix for a part that is not bent but hangs on a node that moves. */
        static Matrix carried(const Model& model, const GpuPart& part, const Matrix& matrix, const std::vector<Matrix>& places)
        {
            const int node = model.source.parts[part.source].node;
            if (node < 0 || !model.restInverse[static_cast<std::size_t>(node)] || !(model.source.scale > 0.0f)) { return matrix; }
            const float size = model.source.scale;
            const Matrix moved = Studio::multiply(*model.restInverse[static_cast<std::size_t>(node)], places[static_cast<std::size_t>(node)]);
            return Studio::multiply(Studio::multiply(Studio::multiply(Studio::createScale({1.0f / size, 1.0f / size, 1.0f / size}), moved), Studio::createScale({size, size, size})), matrix);
        }

        void collect(const World& world, const ViewCamera& camera)
        {
            glow = std::max(world.environment().glow, 0.0f);
            wetness = std::clamp(world.environment().wetness, 0.0f, 1.0f);
            items.clear();
            casts.clear();
            shades.clear();
            shadeBoxes.clear();
            boxes.clear();
            options.clear();
            usedLampMaterials = 0;
            lampMaterialOf.clear();
            ground.clear();
            waters.clear();
            walls.clear();
            sight.ready = mirrored.ready = false;
            if (!camera.orthographic) { world.each<Occluder>([&](const Occluder& one) { if (const std::vector<Wall>& shape = wallsIn(one.model.id); !shape.empty()) { walls.emplace_back(renderMatrix(one.entity()), &shape); } }); }
            if (glow != keptGlow || wetness != keptWetness || meshView != keptView) { kept.clear(); keptGlow = glow; keptWetness = wetness; keptView = meshView; }
            usedMaterials = 0;
            usedPalettes = 0;
            usedPlaces = 0;
            world.each<MeshRenderer>([&](MeshRenderer& renderer) {
                const Matrix matrix = renderMatrix(renderer.entity());
                const Studio::MaterialDocument* chosen = material(renderer.material.id);
                eng::Material& surface = surfaceOf(renderer.color == Color{} ? chosen : nullptr, 0, matrix, false, [&](eng::Material& made) {
                    if (chosen != nullptr) { apply(made, *chosen); }
                    const xna::Vector3 tint = toLinear(renderer.color);
                    made.diffuseColor = {made.diffuseColor.X * tint.X, made.diffuseColor.Y * tint.Y, made.diffuseColor.Z * tint.Z};
                    if (renderer.color.a < 255)
                    {
                        made.alpha *= static_cast<float>(renderer.color.a) / 255.0f;
                        made.straightAlpha = true;
                        if (made.blend == eng::BlendMode::Opaque) { made.blend = eng::BlendMode::AlphaBlend; }
                    }
                });
                add(primitive(renderer.shape), surface, matrix, renderer.castShadows, true);
            });
            for (auto& [whose, one] : shaped) { one.used = false; }
            world.each<ModelRenderer>([&](ModelRenderer& renderer) {
                const Matrix matrix = renderMatrix(renderer.entity());
                const float far = camera.orthographic ? 0.0f : length(Vector3{matrix.m41, matrix.m42, matrix.m43} - camera.position);
                if (renderer.drawDistance > 0.0f && far > renderer.drawDistance) { return; }
                Model* shown = renderer.farModel.isSet() && far > renderer.farDistance ? model(renderer.farModel.id) : nullptr;
                if (shown == nullptr) { shown = model(renderer.model.id); }
                if (shown == nullptr) { return; }
                const ModelAnimation* animation = renderer.entity().get<ModelAnimation>();
                // Where each node is. A far model has nodes of its own: those of the same names are where the model's are.
                const std::vector<Matrix>* places = animation != nullptr && animation->isEnabled() && !animation->places().empty() ? &animation->places() : nullptr;
                const Model* whole = model(renderer.model.id);
                const bool other = shown != whole;
                if (places != nullptr && other && whole != nullptr && places->size() == whole->source.nodes.size())
                {
                    auto [known, isNew] = sameNodes.try_emplace({whole, shown});
                    if (isNew)
                    {
                        for (const Studio::ModelNode& node : shown->source.nodes)
                        {
                            const auto same = std::ranges::find(whole->source.nodes, node.name, &Studio::ModelNode::name);
                            known->second.push_back(same != whole->source.nodes.end() ? static_cast<int>(same - whole->source.nodes.begin()) : -1);
                        }
                    }
                    if (usedPlaces == borrowedPlaces.size()) { borrowedPlaces.emplace_back(); }
                    std::vector<Matrix>& mine = borrowedPlaces[usedPlaces++];
                    mine.clear();
                    for (std::size_t i = 0; i < known->second.size(); ++i)
                    {
                        const int from = known->second[i];
                        mine.push_back(from >= 0 ? (*places)[static_cast<std::size_t>(from)] : shown->restInverse[i] ? Studio::invert(*shown->restInverse[i]).value_or(Matrix{}) : Matrix{});
                    }
                    places = &mine;
                }
                const bool moves = places != nullptr && places->size() == shown->source.nodes.size();
                // What bends casts its own: a shadow that stands still under somebody who walks is none.
                Model* const instead = renderer.castShadows && !moves && renderer.shadowModel.isSet() ? model(renderer.shadowModel.id) : nullptr;
                const bool castsItself = renderer.castShadows && instead == nullptr;
                if (instead != nullptr && meshView != MeshView::Nothing)
                {
                    for (const GpuPart& part : instead->parts)
                    {
                        eng::RenderItem& item = shades.emplace_back();
                        item.mesh = &part.mesh;
                        item.material = &shade;
                        item.world = toXna(matrix);
                        item.bounds = eng::WorldBounds(part.mesh, item.world);
                        shadeBoxes.push_back(boxOf(part.mesh, matrix, item.bounds));
                    }
                }
                for (GpuPart& part : shown->parts)
                {
                    Uuid wanted = renderer.material.id;
                    for (const auto& [name, asset] : renderer.partMaterials)
                    {
                        if (name == part.name && asset.isSet()) { wanted = asset.id; }
                    }
                    const Studio::MaterialDocument* chosen = material(wanted);
                    const bool own = chosen == nullptr && part.material >= 0 && static_cast<std::size_t>(part.material) < shown->source.materials.size();
                    const Studio::MeshPart& source = shown->source.parts[part.source];
                    const float waves = part.lies ? std::max(renderer.waves, 0.0f) : 0.0f;
                    const bool wets = part.lies && wetness > 0.0f && renderer.getsWet && waves == 0.0f;
                    eng::Material& surface = surfaceOf(chosen != nullptr ? static_cast<const void*>(chosen) : shown, own ? part.material : -1, matrix, wets, [&](eng::Material& made) {
                        if (chosen != nullptr) { apply(made, *chosen); }
                        else if (own) { apply(made, *shown, shown->source.materials[static_cast<std::size_t>(part.material)]); }
                        if (waves > 0.0f) { wave(made, source, waves); }
                    }, waves);
                    const std::vector<float>* weights = moves && !other && source.node >= 0 && !source.shapes.empty() ? &animation->weights()[static_cast<std::size_t>(source.node)] : nullptr;
                    if (moves && addSkinned(*shown, part, surface, matrix, *places, weights, renderer)) { continue; }
                    add(inShape(renderer.entity().id(), part.mesh, part.shapeable.get(), source, weights), surface, moves ? carried(*shown, part, matrix, *places) : matrix, castsItself, renderer.receiveShadows);
                    if (waves > 0.0f && !boxes.empty()) { waters.emplace_back(items.size() - 1, waves); }
                    if (wets && !boxes.empty() && boxes.back().high.y - boxes.back().low.y < 0.3f && surface.specularFactor > 0.0f && surface.roughness < kRoughestReflection) { ground.push_back(items.size() - 1); }
                }
            });
            std::erase_if(shaped, [](const auto& one) { return !one.second.used; });
        }

        /** @brief The triangles of an `Occluder`'s model. They are read once and never reach the graphics card. */
        const std::vector<Wall>& wallsIn(const Uuid& id)
        {
            const auto [known, isNew] = wallsOf.try_emplace(id);
            std::vector<Wall>& out = known->second;
            const Studio::AssetRecord* asset = isNew ? record(id, "model") : nullptr;
            if (asset == nullptr) { return out; }
            const Studio::ModelImportResult imported = Studio::loadModel(assets.resolvePath(asset->sourcePath), Studio::ModelImportSettings::fromJson(asset->importerSettings));
            if (!imported.succeeded) { problem("'" + asset->sourcePath + "' cannot be read as a model"); return out; }
            const auto up = [](const Vector3& p) { return Vector3{p.x, -p.y, p.z}; };  // As `prepare` does it.
            for (const Studio::MeshPart& part : imported.mesh.parts)
            {
                for (std::size_t i = 0; i + 2 < part.indices.size(); i += 3)
                {
                    const Studio::MeshVertex &a = part.vertices[part.indices[i]], &b = part.vertices[part.indices[i + 1]], &c = part.vertices[part.indices[i + 2]];
                    out.push_back({up(a.position), up(b.position), up(c.position), up(a.normal + b.normal + c.normal)});
                }
            }
            return out;
        }

        /** @brief What @p view cannot see for walls. @param floor Of a mirror: the walls count only above it. */
        const Occlusion& hiddenFrom(Sight& kept, const eng::Camera& view, const float* floor = nullptr)
        {
            const xna::Matrix whole = view.View() * view.Projection();
            const Matrix matrix{whole.M11, whole.M12, whole.M13, whole.M14, whole.M21, whole.M22, whole.M23, whole.M24, whole.M31, whole.M32, whole.M33, whole.M34, whole.M41, whole.M42, whole.M43, whole.M44};
            if (kept.ready && kept.from == matrix) { return kept.occlusion; }
            kept.ready = true;
            kept.from = matrix;
            const xna::Vector3 at = view.Position();
            const Vector3 eye{at.X, at.Y, at.Z};
            kept.occlusion.begin(matrix, eye, floor != nullptr ? std::optional<float>{*floor} : std::nullopt);
            for (const auto& [place, shape] : walls)
            {
                const bool still = place == Matrix{};
                for (const Wall& wall : *shape)
                {
                    if (still) { kept.occlusion.add(wall.a, wall.b, wall.c, wall.normal); }
                    else { kept.occlusion.add(Studio::transformPosition(place, wall.a), Studio::transformPosition(place, wall.b), Studio::transformPosition(place, wall.c), Studio::transformPosition(place, wall.normal) - Vector3{place.m41, place.m42, place.m43}); }
                }
            }
            kept.occlusion.finish();
            return kept.occlusion;
        }

        /**
         * @brief Finds what of the items is in the picture, and puts those that are the same thing in many places together.
         *
         * An item is the same as another when its mesh, material, shadow and lamp are: the lamp is one for each draw.
         *
         * @param above For the picture in wet ground or in water: only what rises over this height, is not far, and is not tiny there.
         */
        void see(const eng::Camera& view, std::size_t lamps, const float* above = nullptr)
        {
            seen.clear();
            std::vector<std::pair<float, int>> reaching;
            usedInstances = 0;
            using Kind = std::tuple<const eng::GpuMesh*, const eng::Material*, bool, int>;
            std::map<Kind, std::vector<std::size_t>> kinds;
            const eng::VisibilitySettings everywhere;
            const Occlusion* behind = walls.empty() ? nullptr : &hiddenFrom(above != nullptr ? mirrored : sight, view, above);
            if (behind != nullptr && behind->isEmpty()) { behind = nullptr; }
            hidden = 0;
            // A thing as long as a street has a dozen lamps along it, all of them as near to it as a lamp can be, and
            // is drawn with one or two. Those are to be the ones near whoever looks, not the first of the list: so a
            // lamp counts for less the further it is from the eye. For a thing the size of a lamp's pool of light
            // this changes nothing: its lamps are all about as far from the eye as it is.
            const xna::Vector3 eye = view.Position();
            nearEye.clear();
            for (const eng::LocalLight& light : binder->lights)
            {
                const float away = length(Vector3{light.position.X - eye.X, light.position.Y - eye.Y, light.position.Z - eye.Z}) / 40.0f;
                nearEye.push_back(1.0f / (1.0f + away * away));
            }
            for (std::size_t i = 0; i < items.size(); ++i)
            {
                const eng::RenderItem& item = items[i];
                if (above != nullptr)
                {
                    if (boxes[i].high.y < *above + 0.1f) { continue; }
                    const float away = length(Vector3{item.bounds.Center.X - eye.X, item.bounds.Center.Y - eye.Y, item.bounds.Center.Z - eye.Z}), size = item.bounds.Radius;
                    if (away - size > (mirror.water ? kMirroredInWater : kMirrored) || size < away * (mirror.water ? 0.01f : 0.006f)) { continue; }
                }
                if (eng::Classify(item, view, everywhere) != eng::Visibility::Visible) { continue; }
                if (behind != nullptr && behind->hides(boxes[i].low, boxes[i].high)) { ++hidden; continue; }
                SceneBinder::ItemOptions& how = options[i];
                how.light = -1;
                reaching.clear();
                for (std::size_t k = 0; k < binder->lights.size(); ++k)
                {
                    if (const float strength = strengthOf(binder->lights[k], boxes[i]); strength > 0.0f) { reaching.emplace_back(-strength * nearEye[k], static_cast<int>(k)); }
                }
                std::ranges::sort(reaching);
                if (!reaching.empty()) { how.light = reaching.front().second; }
                const bool sorted = item.material->blend != eng::BlendMode::Opaque && item.material->blend != eng::BlendMode::AlphaTest;
                if (!sorted)
                {
                    for (std::size_t k = 1; k < std::min(reaching.size(), lamps); ++k)
                    {
                        eng::RenderItem again = item;
                        again.material = &forLamps(*item.material);
                        again.userData = &options.emplace_back(false, reaching[k].second, true);
                        seen.push_back(again);
                    }
                }
                if (item.bones != nullptr || sorted || !item.mesh->Indexed()) { seen.push_back(item); continue; }
                kinds[{item.mesh, item.material, how.receiveShadows, how.light}].push_back(i);
            }
            for (const auto& [kind, which] : kinds)
            {
                if (which.size() < kFewInstances)
                {
                    for (const std::size_t i : which) { seen.push_back(items[i]); }
                    continue;
                }
                if (usedInstances == instances.size()) { instances.emplace_back(); }
                eng::InstanceSet& set = instances[usedInstances++];
                set.SetMesh(items[which.front()].mesh);
                set.Clear();
                eng::RenderItem all = items[which.front()];
                all.world = xna::Matrix::getIdentityProperty();
                for (const std::size_t i : which)
                {
                    set.Add(items[i].world);
                    all.bounds = xna::BoundingSphere::CreateMerged(all.bounds, items[i].bounds);
                }
                set.UseAll();
                all.instances = &set;
                seen.push_back(all);
            }
        }

        /** @brief The water that stands on a street after an hour of rain, seventeen metres of it, which go on for ever. */
        std::unique_ptr<gfx::Texture2D> makePuddles()
        {
            constexpr int kSide = 256;
            // Hills and hollows of three sizes, each repeating with the picture.
            const auto hollow = [](float x, float y, int cells, std::uint32_t seed) {
                const auto at = [&](int i, int j) {
                    std::uint32_t h = static_cast<std::uint32_t>((i % cells + cells) % cells) * 374761393u + static_cast<std::uint32_t>((j % cells + cells) % cells) * 668265263u + seed * 2246822519u;
                    h = (h ^ (h >> 13)) * 1274126177u;
                    return static_cast<float>((h ^ (h >> 16)) & 0xffffu) / 65535.0f;
                };
                x *= static_cast<float>(cells);
                y *= static_cast<float>(cells);
                const int i = static_cast<int>(x), j = static_cast<int>(y);
                float a = x - static_cast<float>(i), b = y - static_cast<float>(j);
                a = a * a * (3.0f - 2.0f * a);
                b = b * b * (3.0f - 2.0f * b);
                return (at(i, j) * (1.0f - a) + at(i + 1, j) * a) * (1.0f - b) + (at(i, j + 1) * (1.0f - a) + at(i + 1, j + 1) * a) * b;
            };
            Studio::StudioDecodedImage image;
            image.width = image.height = kSide;
            image.pixels.resize(static_cast<std::size_t>(kSide) * kSide * 4);
            for (int k = 0; k < kSide * kSide; ++k)
            {
                const float x = (static_cast<float>(k % kSide) + 0.5f) / kSide, y = (static_cast<float>(k / kSide) + 0.5f) / kSide;
                const float deep = 0.6f * hollow(x, y, 5, 1) + 0.28f * hollow(x, y, 13, 2) + 0.12f * hollow(x, y, 41, 3);
                float water = std::clamp((deep - 0.52f) / 0.1f, 0.0f, 1.0f);
                water = water * water * (3.0f - 2.0f * water);
                const auto grey = static_cast<std::uint8_t>(std::lround(255.0f * (0.36f + 0.64f * water)));
                for (int c = 0; c < 4; ++c) { image.pixels[static_cast<std::size_t>(k) * 4 + static_cast<std::size_t>(c)] = c < 3 ? grey : 255; }
            }
            return uploadPicture(std::move(image), true, "puddles");
        }

        /** @brief Draws @p vertices, in the device's own corners from -1 to 1 unless a camera is given. */
        void drawPlain(gfx::Texture2D& picture, const std::vector<gfx::VertexPositionColorTexture>& vertices, const ViewCamera* camera = nullptr)
        {
            const xna::Matrix still = xna::Matrix::getIdentityProperty();
            spriteEffect->setWorldProperty(still);
            spriteEffect->setViewProperty(camera != nullptr ? toXna(camera->view) : still);
            spriteEffect->setProjectionProperty(camera != nullptr ? toXna(camera->projection) : still);
            spriteEffect->setLightingEnabledProperty(false);
            spriteEffect->setVertexColorEnabledProperty(true);
            spriteEffect->setTextureEnabledProperty(true);
            spriteEffect->setTextureProperty(&picture);
            spriteEffect->getCurrentTechniqueProperty()->getPassesProperty()[0]->Apply();
            device.DrawUserPrimitives(gfx::PrimitiveType::TriangleList, vertices, 0, static_cast<int>(vertices.size() / 3));
        }

        /** @brief Leaves in `ground` the wet ground one stands on, or that below; and with it all that is as good as level with it, a street and its pavements. */
        bool chooseGround(const Vector3& eye)
        {
            constexpr float kNone = -1.0e9f;
            float under = kNone, near = kNone;
            for (const std::size_t i : ground)
            {
                const Box& box = boxes[i];
                if (box.high.y > eye.y - 0.15f) { continue; }
                const float aside = std::max({box.low.x - eye.x, eye.x - box.high.x, box.low.z - eye.z, eye.z - box.high.z});
                if (aside < 1.0f) { under = std::max(under, box.high.y); }
                if (aside < 80.0f) { near = std::max(near, box.high.y); }
            }
            if (under == kNone) { under = near; }
            if (under == kNone || eye.y - under > 40.0f) { return false; }
            std::erase_if(ground, [&](std::size_t i) { return std::fabs(boxes[i].high.y - under) > 0.4f; });
            float low = under, high = under;
            for (const std::size_t i : ground) { low = std::min(low, boxes[i].high.y); high = std::max(high, boxes[i].high.y); }
            mirror.height = (low + high) * 0.5f;
            return true;
        }

        /** @brief Puts into `ground` the nearest water that is in the picture, and what is level with it. */
        bool chooseWater(const eng::Camera& view, const Vector3& eye)
        {
            const eng::VisibilitySettings everywhere;
            float nearest = 140.0f;
            const std::pair<std::size_t, float>* chosen = nullptr;
            for (const auto& one : waters)
            {
                const Box& box = boxes[one.first];
                if (box.high.y > eye.y - 0.15f || eye.y - box.high.y > 60.0f || eng::Classify(items[one.first], view, everywhere) != eng::Visibility::Visible) { continue; }
                if (!walls.empty() && hiddenFrom(sight, view).hides(box.low, box.high)) { continue; }
                const float aside = std::max({box.low.x - eye.x, eye.x - box.high.x, box.low.z - eye.z, eye.z - box.high.z, 0.0f});
                if (aside < nearest) { nearest = aside; chosen = &one; }
            }
            ground.clear();
            if (chosen == nullptr) { return false; }
            mirror.height = boxes[chosen->first].high.y;
            for (const auto& [i, waves] : waters) { if (std::fabs(boxes[i].high.y - mirror.height) < 0.05f) { ground.push_back(i); } }
            return true;
        }

        /** @brief What the wet ground round the camera mirrors, or the water before it, into a picture half as wide and high as the one it is for. */
        void drawMirror(const ViewCamera& camera)
        {
            mirror.ready = mirror.water = false;
            mirror.draws = mirror.triangles = 0;
            if (!reflections || (ground.empty() && waters.empty()) || mirror.refused || camera.orthographic || meshView != MeshView::Picture) { return; }
            const Vector3 eye = camera.position;
            if (ground.empty() || !chooseGround(eye))
            {
                eng::Camera view;
                view.SetPosition({eye.x, eye.y, eye.z});
                view.SetMatrices(toXna(camera.view), toXna(camera.projection));
                mirror.water = chooseWater(view, eye);
                if (!mirror.water) { return; }
            }
            try
            {
                const gfx::Viewport whole = device.getViewportProperty();
                const int wide = std::clamp(whole.getWidthProperty() / 2, 64, 960), tall = std::clamp(whole.getHeightProperty() / 2, 64, 600);
                if (!mirror.sharp || mirror.sharp->getWidthProperty() != wide || mirror.sharp->getHeightProperty() != tall)
                {
                    mirror.sharp = std::make_unique<gfx::RenderTarget2D>(device, wide, tall, false, gfx::SurfaceFormat::Color, gfx::DepthFormat::Depth24);
                    mirror.soft = std::make_unique<gfx::RenderTarget2D>(device, wide, tall, false, gfx::SurfaceFormat::Color, gfx::DepthFormat::None);
                }
                if (!mirror.puddles) { mirror.puddles = makePuddles(); }
                if (!mirror.puddles) { mirror.refused = true; return; }

                // The eye under the ground, and left for right: turned over twice, what is drawn has its front in front.
                xna::Matrix over = xna::Matrix::getIdentityProperty();
                over.M22 = -1.0f;
                over.M42 = 2.0f * mirror.height;
                xna::Matrix projection = toXna(camera.projection);
                projection.M31 = -projection.M31;
                eng::Camera view;
                view.SetPosition({eye.x, 2.0f * mirror.height - eye.y, eye.z});
                view.SetMatrices(over * toXna(camera.view) * xna::Matrix::CreateScale(-1.0f, 1.0f, 1.0f), projection);
                device.SetRenderTarget(mirror.sharp.get());
                device.Clear(xna::Color(0, 0, 0, mirror.water ? 0 : 255));  // The sky is in the ground already, by its light.
                queue.Clear();
                see(view, 1, &mirror.height);
                for (const eng::RenderItem& item : seen) { queue.Submit(item); }
                queue.Sort(view.Position());
                eng::RenderStatistics counted;
                forward.Render(queue, view, &counted);
                mirror.draws = static_cast<int>(counted.drawCalls);
                mirror.triangles = static_cast<int>(counted.primitives);

                const gfx::BlendState blend = device.getBlendStateProperty();
                const gfx::DepthStencilState depth = device.getDepthStencilStateProperty();
                const gfx::RasterizerState rasterizer = device.getRasterizerStateProperty();
                const gfx::SamplerState sampled = device.getSamplerStatesProperty()[0];
                device.SetRenderTarget(mirror.soft.get());
                device.setDepthStencilStateProperty(gfx::DepthStencilState::None);
                device.setRasterizerStateProperty(gfx::RasterizerState::CullNone);
                device.getSamplerStatesProperty()[0] = gfx::SamplerState::LinearClamp;
                static const gfx::BlendState sum = [] {
                    gfx::BlendState made;
                    made.setColorSourceBlendProperty(gfx::Blend::One);
                    made.setAlphaSourceBlendProperty(gfx::Blend::One);
                    made.setColorDestinationBlendProperty(gfx::Blend::One);
                    made.setAlphaDestinationBlendProperty(gfx::Blend::One);
                    return made;
                }();
                // On a street that is not a pane of glass a lamp is a streak: drawn out towards whoever looks. On water less so, for its waves are seen.
                using Streak = std::vector<std::pair<float, float>>;
                static const Streak street{{0.0f, 0.2f}, {0.008f, 0.15f}, {-0.008f, 0.15f}, {0.02f, 0.12f}, {-0.02f, 0.12f}, {0.042f, 0.08f}, {-0.042f, 0.08f}, {0.075f, 0.05f}, {-0.075f, 0.05f}};
                static const Streak river{{0.0f, 0.26f}, {0.006f, 0.2f}, {-0.006f, 0.2f}, {0.015f, 0.11f}, {-0.015f, 0.11f}, {0.03f, 0.06f}, {-0.03f, 0.06f}};
                bool first = true;
                for (const auto& [far, share] : mirror.water ? river : street)
                {
                    device.setBlendStateProperty(first ? gfx::BlendState::Opaque : mirror.water ? sum : gfx::BlendState::Additive);
                    first = false;
                    const int grey = static_cast<int>(std::lround(share * 255.0f));
                    mirror.sheet.clear();
                    for (const auto& [x, y] : {std::pair{-1.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, -1.0f}, {-1.0f, -1.0f}})
                    {
                        mirror.sheet.emplace_back(xna::Vector3{x, y, 0.0f}, xna::Color(grey, grey, grey, mirror.water ? grey : 255), xna::Vector2{0.5f - x * 0.5f, 0.5f - y * 0.5f + far});
                    }
                    drawPlain(*mirror.sharp, mirror.sheet);
                }
                if (!mirror.water)
                {
                    // Less of it where no water stands. What was drawn is multiplied by the picture of the puddles, as it lies on the ground.
                    static const gfx::BlendState multiply = [] {
                        gfx::BlendState made;
                        made.setColorSourceBlendProperty(gfx::Blend::Zero);
                        made.setAlphaSourceBlendProperty(gfx::Blend::Zero);
                        made.setColorDestinationBlendProperty(gfx::Blend::SourceColor);
                        made.setAlphaDestinationBlendProperty(gfx::Blend::One);
                        return made;
                    }();
                    device.setBlendStateProperty(multiply);
                    device.getSamplerStatesProperty()[0] = gfx::SamplerState::AnisotropicWrap;
                    mirror.sheet.clear();
                    constexpr float kPuddles = 17.0f;
                    for (const auto& [x, z] : {std::pair{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}})
                    {
                        const float atX = eye.x + x * kMirrored * 1.5f, atZ = eye.z + z * kMirrored * 1.5f;
                        mirror.sheet.emplace_back(xna::Vector3{atX, mirror.height, atZ}, xna::Color(255, 255, 255, 255), xna::Vector2{atX / kPuddles, atZ / kPuddles});
                    }
                    drawPlain(*mirror.puddles, mirror.sheet, &camera);
                }
                device.SetRenderTarget(static_cast<gfx::RenderTarget2D*>(nullptr));
                device.setBlendStateProperty(blend);
                device.setDepthStencilStateProperty(depth);
                device.setRasterizerStateProperty(rasterizer);
                device.getSamplerStatesProperty()[0] = sampled;
                mirror.ready = true;
            }
            catch (const std::exception& error)
            {
                mirror.refused = true;
                device.SetRenderTarget(static_cast<gfx::RenderTarget2D*>(nullptr));
                problem(std::string{"nothing is mirrored in wet ground or in water: "} + error.what());
            }
        }

        /** @brief Lays what the ground mirrors over the ground, and over nothing else. @return Draw calls. */
        int layMirror(const eng::Camera& view, const ViewCamera& camera, const Studio::SceneEnvironment& environment)
        {
            static const gfx::DepthStencilState mark = [] {
                gfx::DepthStencilState made;
                made.setDepthBufferWriteEnableProperty(false);
                made.setStencilEnableProperty(true);
                made.setReferenceStencilProperty(1);
                made.setStencilPassProperty(gfx::StencilOperation::Replace);
                return made;
            }();
            static const gfx::DepthStencilState marked = [] {
                gfx::DepthStencilState made;
                made.setDepthBufferEnableProperty(false);
                made.setDepthBufferWriteEnableProperty(false);
                made.setStencilEnableProperty(true);
                made.setReferenceStencilProperty(1);
                made.setStencilFunctionProperty(gfx::CompareFunction::Equal);
                return made;
            }();
            static const gfx::BlendState unseen = [] {
                gfx::BlendState made;
                made.setColorWriteChannelsProperty(gfx::ColorWriteChannels::None);
                return made;
            }();
            // Drawn by another effect, the same surface has another last digit of the depth.
            static const gfx::RasterizerState nearer = [] {
                gfx::RasterizerState made;
                made.setCullModeProperty(gfx::CullMode::None);
                made.setDepthBiasProperty(-4.0e-6f);
                made.setSlopeScaleDepthBiasProperty(-0.5f);
                return made;
            }();
            int calls = 0;
            device.setBlendStateProperty(unseen);
            device.setDepthStencilStateProperty(mark);
            device.setRasterizerStateProperty(nearer);
            spriteEffect->setViewProperty(view.View());
            spriteEffect->setProjectionProperty(view.Projection());
            spriteEffect->setLightingEnabledProperty(false);
            spriteEffect->setVertexColorEnabledProperty(false);
            spriteEffect->setTextureEnabledProperty(false);
            const eng::VisibilitySettings everywhere;
            for (const std::size_t i : ground)
            {
                if (i >= items.size() || eng::Classify(items[i], view, everywhere) != eng::Visibility::Visible) { continue; }
                spriteEffect->setWorldProperty(items[i].world);
                spriteEffect->getCurrentTechniqueProperty()->getPassesProperty()[0]->Apply();
                items[i].mesh->Draw(device);
                ++calls;
            }
            if (calls == 0) { return 0; }

            // Water mirrors little of what is seen in it from above, and nearly all of what is seen in it from the side.
            // The sheet it is laid with has more rows where waves are to pull it about.
            const int across = mirror.water ? 28 : 16, down = mirror.water ? 108 : 48;
            const float reach = mirror.water ? kMirroredInWater : kMirrored;
            float high = 0.0f;
            if (mirror.water) { for (const auto& [i, waves] : waters) { high = std::max(high, waves); } }
            const Matrix& to = camera.view;
            const float up = std::max(camera.position.y - mirror.height, 0.01f);
            const auto corner = [&](int column, int row) {
                const float x = static_cast<float>(column) / static_cast<float>(across) * 2.0f - 1.0f, y = 1.0f - static_cast<float>(row) / static_cast<float>(down) * 2.0f;
                const Vector3 out{(x + camera.projection.m31) / camera.projection.m11, (y + camera.projection.m32) / camera.projection.m22, -1.0f};
                const float size = 1.0f / length(out), sinks = -(out.x * to.m21 + out.y * to.m22 + out.z * to.m23) * size;
                float share = 0.0f, aside = 0.0f, along = 0.0f;
                if (sinks > 0.001f)
                {
                    const float away = up / sinks;
                    share = mirror.water ? 0.05f + 0.9f * std::pow(1.0f - sinks, 4.0f) : (0.16f + 0.74f * std::pow(1.0f - sinks, 3.0f)) * wetness;
                    share *= std::clamp((reach - away) / (reach * 0.5f), 0.0f, 1.0f);
                    if (environment.fogEnabled && environment.fogEnd > environment.fogStart) { share *= std::clamp((environment.fogEnd - away) / (environment.fogEnd - environment.fogStart), 0.0f, 1.0f); }
                    if (high > 0.0f)
                    {
                        // Where the water leans, another part of the bank is seen in it: from far off many waves are one place of the sheet, and no longer pull it.
                        const float wayX = (out.x * to.m11 + out.y * to.m12 + out.z * to.m13) * size, wayZ = (out.x * to.m31 + out.y * to.m32 + out.z * to.m33) * size;
                        const auto [leanX, leanZ] = water.waves.leaning(camera.position.x + wayX * away, camera.position.z + wayZ * away);
                        const float level = std::max(std::hypot(wayX, wayZ), 0.01f), pull = high * std::clamp(14.0f / away, 0.12f, 1.0f);
                        aside = (leanX * -wayZ + leanZ * wayX) / level * pull * 0.12f;
                        along = (leanX * wayX + leanZ * wayZ) / level * pull * 0.45f;
                    }
                }
                const int grey = static_cast<int>(std::lround(share * 255.0f)), hides = mirror.water ? static_cast<int>(std::lround((1.0f - std::pow(1.0f - share, 1.6f)) * 255.0f)) : 255;
                return gfx::VertexPositionColorTexture{xna::Vector3{x, y, 0.0f}, xna::Color(grey, grey, grey, hides), xna::Vector2{x * 0.5f + 0.5f + aside, 0.5f - y * 0.5f + along}};
            };
            std::vector<gfx::VertexPositionColorTexture> corners;
            corners.reserve(static_cast<std::size_t>((across + 1) * (down + 1)));
            for (int row = 0; row <= down; ++row) { for (int column = 0; column <= across; ++column) { corners.push_back(corner(column, row)); } }
            mirror.sheet.clear();
            for (int row = 0; row < down; ++row)
            {
                for (int column = 0; column < across; ++column)
                {
                    const auto at = [&](int right, int below) { return corners[static_cast<std::size_t>((row + below) * (across + 1) + column + right)]; };
                    if (at(0, 1).Color.getRProperty() == 0 && at(1, 1).Color.getRProperty() == 0) { continue; }      // Over the horizon.
                    for (const auto& [right, below] : {std::pair{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}}) { mirror.sheet.push_back(at(right, below)); }
                }
            }
            if (mirror.sheet.empty()) { return calls; }
            static const gfx::BlendState instead = [] {
                gfx::BlendState made;
                made.setColorSourceBlendProperty(gfx::Blend::One);
                made.setAlphaSourceBlendProperty(gfx::Blend::Zero);
                made.setColorDestinationBlendProperty(gfx::Blend::InverseSourceAlpha);
                made.setAlphaDestinationBlendProperty(gfx::Blend::One);
                return made;
            }();
            device.setBlendStateProperty(mirror.water ? instead : gfx::BlendState::Additive);
            device.setDepthStencilStateProperty(marked);
            device.setRasterizerStateProperty(gfx::RasterizerState::CullNone);
            device.getSamplerStatesProperty()[0] = gfx::SamplerState::LinearClamp;
            drawPlain(*mirror.soft, mirror.sheet);
            return calls + 1;
        }

        /** @brief How much of a lamp reaches a box, at best: as it falls off, and nothing beyond its range or outside of its cone. */
        static float strengthOf(const eng::LocalLight& light, const Box& box)
        {
            const Vector3 at{light.position.X, light.position.Y, light.position.Z};
            const Vector3 nearest{std::clamp(at.x, box.low.x, box.high.x), std::clamp(at.y, box.low.y, box.high.y), std::clamp(at.z, box.low.z, box.high.z)};
            const float far = length(nearest - at);
            if (far >= light.range) { return 0.0f; }
            if (light.kind == eng::LocalLight::Kind::Spot)
            {
                // The cone against the ball round the box.
                const Vector3 middle = (box.low + box.high) * 0.5f - at, way{light.direction.X, light.direction.Y, light.direction.Z};
                const float radius = length(box.high - box.low) * 0.5f, ahead = Studio::dot(middle, way);
                const float aside = std::sqrt(std::max(Studio::dot(middle, middle) - ahead * ahead, 0.0f));
                if (ahead < -radius || aside * std::cos(light.outerAngle) - ahead * std::sin(light.outerAngle) > radius) { return 0.0f; }
            }
            const float share = 1.0f - far / light.range;
            return (light.color.X * 0.299f + light.color.Y * 0.587f + light.color.Z * 0.114f) * share * share;
        }

        /** @brief A material as it is drawn over itself for one more lamp. */
        const eng::Material& forLamps(const eng::Material& surface)
        {
            const eng::Material*& known = lampMaterialOf[&surface];
            if (known != nullptr) { return *known; }
            if (usedLampMaterials == lampMaterials.size()) { lampMaterials.emplace_back(); }
            eng::Material& made = lampMaterials[usedLampMaterials++];
            made = surface;
            made.discardBelowCutoff = surface.blend == eng::BlendMode::AlphaTest;
            made.blend = eng::BlendMode::Additive;
            made.keyLight = false;
            made.emissiveColor = {0.0f, 0.0f, 0.0f};
            made.emissiveTexture = nullptr;
            // Each lamp has a space of its own, and with it another last digit of the depth.
            made.depthBias = -2.0e-6f;
            made.slopeScaleDepthBias = -0.25f;
            known = &made;
            return made;
        }

        /** @brief What the scene says about its sky, followed to the panorama. */
        void planSky(const Studio::SceneEnvironment& environment)
        {
            // Asked at every picture, and the answer is in a file.
            sky = Studio::planSceneSky(environment, [this](const Uuid& id) {
                const auto known = skySources.find(id);
                return known != skySources.end() ? known->second : skySources.emplace(id, Studio::studioSceneSkySources(assets)(id)).first->second;
            });
            if (const std::string why = describeSceneSkyProblem(sky.problem); !why.empty()) { problem(why); }
        }

        std::unique_ptr<gfx::TextureCube> upload(const std::vector<CubePicture>& levels)
        {
            // CNA wants every level or one, so a chain that ends early goes on with copies of its last.
            auto made = std::make_unique<gfx::TextureCube>(device, levels.front().side, levels.size() > 1, gfx::SurfaceFormat::Color);
            for (int level = 0; level < made->getLevelCountProperty(); ++level)
            {
                const CubePicture& from = levels[std::min(static_cast<std::size_t>(level), levels.size() - 1)];
                const int side = std::max(levels.front().side >> level, 1);
                for (int face = 0; face < 6; ++face)
                {
                    const std::vector<std::uint8_t>& texels = from.faces[static_cast<std::size_t>(face)];
                    std::vector<xna::Color> pixels;
                    for (int y = 0; y < side; ++y)
                    {
                        for (int x = 0; x < side; ++x)
                        {
                            const auto at = static_cast<std::size_t>((y * from.side / side) * from.side + x * from.side / side) * 4;
                            pixels.emplace_back(static_cast<int>(texels[at]), static_cast<int>(texels[at + 1]), static_cast<int>(texels[at + 2]), 255);
                        }
                    }
                    made->SetData(static_cast<gfx::CubeMapFace>(face), level, nullptr, pixels.data(), 0, static_cast<int>(pixels.size()));
                }
            }
            return made;
        }

        /** @brief Learns the colours of the sky's picture, unless they are known already. */
        void measureSky()
        {
            if (skyAverageOf == sky.panorama) { return; }
            const Studio::AssetRecord* panorama = assets.find(sky.panorama);
            const Studio::StudioImageDecodeResult decoded = panorama != nullptr ? Studio::studioDecodeImageFile(assets.resolvePath(panorama->sourcePath)) : Studio::StudioImageDecodeResult{};
            measureSky(panorama != nullptr && decoded.succeeded() ? decoded.image : Studio::StudioDecodedImage{});
        }

        /** @brief The same of a picture that has been read: what of it falls on ground and on walls, on these twice as much as they are more to be seen, and the haze over its horizon. */
        void measureSky(const Studio::StudioDecodedImage& image)
        {
            skyAverageOf = sky.panorama;
            skyAverage = {0.0f, 0.0f, 0.0f};
            skyRound.fill(skyAverage);
            if (image.isEmpty()) { return; }
            // From the horizon to four degrees over it. What is wanted is the colour one sees there, so it is the mean of
            // what is seen and not of the light: of light, a small bright cloud has more than all of the blue round it.
            constexpr int kRound = SceneBinder::Haze::kRound;
            std::array<std::array<double, 4>, kRound> strips{};
            const std::uint32_t horizon = image.height / 2, low = horizon - std::min(std::max(image.height / 45, 1u), horizon);
            for (std::uint32_t y = low; y < std::max(horizon, low + 1); ++y)
            {
                for (std::uint32_t x = 0; x < image.width; ++x)
                {
                    const unsigned char* texel = &image.pixels[(static_cast<std::size_t>(y) * image.width + x) * Studio::StudioDecodedImage::kChannels];
                    std::array<double, 4>& strip = strips[static_cast<std::size_t>(x) * kRound / image.width];
                    for (std::size_t c = 0; c < 3; ++c) { strip[c] += static_cast<double>(texel[c]) / 255.0; }
                    strip[3] += 1.0;
                }
            }
            // A cloud's edge is no edge of the haze: each strip takes in the fifteen degrees to both sides of it.
            for (int i = 0; i < kRound; ++i)
            {
                std::array<double, 4> mean{};
                for (int away = -3; away <= 3; ++away)
                {
                    const std::array<double, 4>& strip = strips[static_cast<std::size_t>((i + away + kRound) % kRound)];
                    for (std::size_t c = 0; c < 4; ++c) { mean[c] += strip[c] * (4 - std::abs(away)); }
                }
                if (mean[3] > 0.0) { skyRound[static_cast<std::size_t>(i)] = {static_cast<float>(mean[0] / mean[3]), static_cast<float>(mean[1] / mean[3]), static_cast<float>(mean[2] / mean[3])}; }
            }
            double above[3] = {0.0, 0.0, 0.0}, round[3] = {0.0, 0.0, 0.0}, ofAbove = 0.0, ofRound = 0.0;
            const std::uint32_t step = std::max<std::uint32_t>(image.width / 256, 1);
            for (std::uint32_t y = 0; y < image.height; y += step)
            {
                // A row near a pole of the picture is a small ring of the sky.
                const double down = (static_cast<double>(y) + 0.5) / static_cast<double>(image.height) * 3.14159265358979, ring = std::sin(down);
                const double ground = ring * std::max(std::cos(down), 0.0), wall = ring * ring;
                for (std::uint32_t x = 0; x < image.width; x += step)
                {
                    const unsigned char* texel = &image.pixels[(static_cast<std::size_t>(y) * image.width + x) * Studio::StudioDecodedImage::kChannels];
                    for (int c = 0; c < 3; ++c)
                    {
                        const double light = std::pow(static_cast<double>(texel[c]) / 255.0, 2.2);
                        above[c] += light * ground;
                        round[c] += light * wall;
                    }
                    ofAbove += ground;
                    ofRound += wall;
                }
            }
            if (ofAbove <= 0.0 || ofRound <= 0.0) { return; }
            const auto share = [&](int c) { return static_cast<float>((above[c] / ofAbove + 2.0 * round[c] / ofRound) / 3.0); };
            skyAverage = {share(0), share(1), share(2)};
        }

        void setSurroundings(const World& world)
        {
            planSky(world.environment());
            gfx::ImageBasedLightEXT light;
            binder->sheen = {0.0f, 0.0f, 0.0f};
            // To see here what a renderer without it makes of a scene, as Direct3D 9 is.
            const char* asked = std::getenv("CNA_GAME_SKY_LIGHT");
            const bool plain = asked != nullptr && std::string_view{asked} == "plain";
            if (sky.isUsable() && sky.lights && (plain || !device.SupportsImageBasedLightingEXT()))
            {
                // A renderer that cannot light a scene from its sky gets one colour of it as light from everywhere, and as
                // much of that again as a rough surface mirrors: no difference between up and down, but what the sun does
                // not reach is about as bright as the sky would make it.
                eng::ForwardLighting& lighting = forward.Lighting();
                measureSky();
                lighting.ambientColor = lighting.ambientColor + skyAverage * sky.intensity;
                binder->sheen = skyAverage * (sky.intensity * kMirroredByAll);
            }
            else if (sky.isUsable() && sky.lights)
            {
                const Quaternion turn = toRender(world, axisAngle({0.0f, 1.0f, 0.0f}, sky.yaw));
                if (!surroundings || surroundings->map != sky.environmentMap || surroundings->panorama != sky.panorama) { surroundings = makeSurroundings(); }
                if (!surroundings->light.table.empty() && (!surroundings->table || !(surroundings->turn == turn))) { turnSurroundings(turn); }
                if (surroundings->table)
                {
                    light.Irradiance = surroundings->irradiance.get();
                    light.PrefilteredSpecular = surroundings->specular.get();
                    light.BrdfLut = surroundings->table.get();
                    light.PrefilteredMipCount = surroundings->levels;
                    light.Intensity = sky.intensity;
                }
            }
            binder->setEnvironment(light);
            binder->haze.share = sky.isUsable() && world.environment().fogEnabled ? std::clamp(world.environment().fogFromSky, 0.0f, 1.0f) : 0.0f;
            if (binder->haze.share > 0.0f)
            {
                measureSky();
                for (std::size_t i = 0; i < skyRound.size(); ++i) { binder->haze.round[i] = skyRound[i] * skyBrightness(); }
                const Vector3 middle = rotate(toRender(world, axisAngle({0.0f, 1.0f, 0.0f}, sky.yaw)), {0.0f, 0.0f, -1.0f});
                binder->haze.turned = std::atan2(middle.x, -middle.z);
            }
        }

        Surroundings makeSurroundings()
        {
            Surroundings made;
            made.map = sky.environmentMap;
            made.panorama = sky.panorama;
            Studio::EnvironmentMapDocument document;
            (void)loadEnvironmentMapDocument(assets, sky.environmentMap, document);
            const Studio::AssetRecord* panorama = assets.find(sky.panorama);
            const Studio::StudioImageDecodeResult decoded = Studio::studioDecodeImageFile(assets.resolvePath(panorama->sourcePath));
            if (!decoded.succeeded()) { problem("'" + panorama->sourcePath + "': " + decoded.error); return made; }
            if (skyAverageOf != sky.panorama) { measureSky(decoded.image); }
            const Studio::StudioEnvironmentMapPlan plan = studioPlanEnvironmentMapImport(document.settings, {static_cast<int>(decoded.image.width), static_cast<int>(decoded.image.height)});
            EnvironmentLightOptions options;
            options.irradianceSide = plan.irradianceSize;
            options.specularSide = plan.specularBaseSize;
            options.specularLevels = plan.specularMipCount;
            options.specularSamples = document.settings.specularSamples;
            made.light = lightOf(static_cast<int>(decoded.image.width), static_cast<int>(decoded.image.height), decoded.image.pixels, options);
            return made;
        }

        void turnSurroundings(const Quaternion& turn)
        {
            Surroundings& now = *surroundings;
            now.turn = turn;
            try
            {
                std::vector<CubePicture> levels;
                for (const CubePicture& level : now.light.specular) { levels.push_back(turned(level, turn)); }
                now.irradiance = upload({turned(now.light.irradiance, turn)});
                now.specular = upload(levels);
                now.levels = static_cast<int>(levels.size());
                if (now.table) { return; }
                auto table = std::make_unique<gfx::Texture2D>(device, now.light.tableSide, now.light.tableSide);
                std::vector<xna::Color> pixels;
                for (std::size_t i = 0; i < now.light.table.size(); i += 4) { pixels.emplace_back(static_cast<int>(now.light.table[i]), static_cast<int>(now.light.table[i + 1]), 0, 255); }
                table->SetData(pixels.data(), static_cast<int>(pixels.size()));
                now.table = std::move(table);
            }
            catch (const std::exception& error)
            {
                problem(std::string{"no light from the sky: "} + error.what());
                now.light = {};
                now.table.reset();
            }
        }

        /**
         * @brief How bright the sky is seen, as a share of its picture's own brightness.
         *
         * The picture is encoded and the light is not: twice the light is not twice the number. And it is never brighter than
         * it was taken: an intensity over one is more light for the scene, and clouds that are white already would only be lost.
         */
        [[nodiscard]] float skyBrightness() const { return std::min(std::pow(sky.intensity, 1.0f / 2.2f), 1.0f); }

        /** @brief The panorama on the inside of a sphere round the camera, behind everything. @return Draw calls. */
        int drawSky(const World& world, const ViewCamera& camera)
        {
            // Seen without perspective, a sky would be a single point of it.
            if (!sky.isUsable() || !sky.draws || camera.orthographic || meshView != MeshView::Picture) { return 0; }
            gfx::Texture2D* picture = texture(sky.panorama);
            if (picture == nullptr) { return 0; }
            if (dome.empty())
            {
                constexpr int kAcross = 64, kDown = 32;
                const auto corner = [](int x, int y) {
                    const float u = static_cast<float>(x) / kAcross, v = static_cast<float>(y) / kDown;
                    const float longitude = (u - 0.5f) * 2.0f * kPi, latitude = (0.5f - v) * kPi;
                    return gfx::VertexPositionColorTexture{xna::Vector3{std::sin(longitude) * std::cos(latitude), std::sin(latitude), -std::cos(longitude) * std::cos(latitude)},
                                                           xna::Color(255, 255, 255, 255), xna::Vector2{u, v}};
                };
                for (int y = 0; y < kDown; ++y)
                {
                    for (int x = 0; x < kAcross; ++x)
                    {
                        for (const auto& [right, below] : {std::pair{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}}) { dome.push_back(corner(x + right, y + below)); }
                    }
                }
            }
            // The camera's directions without its place, and its angle without its near and far.
            xna::Matrix view = toXna(camera.view);
            view.M41 = view.M42 = view.M43 = 0.0f;
            const xna::Matrix seen = toXna(camera.projection);
            xna::Matrix projection = xna::Matrix::CreatePerspectiveFieldOfView(1.0f, 1.0f, 0.1f, 10.0f);
            projection.M11 = seen.M11;
            projection.M22 = seen.M22;
            projection.M31 = seen.M31;
            projection.M32 = seen.M32;

            const gfx::BlendState blend = device.getBlendStateProperty();
            const gfx::DepthStencilState depth = device.getDepthStencilStateProperty();
            const gfx::RasterizerState rasterizer = device.getRasterizerStateProperty();
            const gfx::SamplerState sampled = device.getSamplerStatesProperty()[0];
            device.setBlendStateProperty(gfx::BlendState::Opaque);
            device.setDepthStencilStateProperty(gfx::DepthStencilState::None);
            device.setRasterizerStateProperty(gfx::RasterizerState::CullNone);
            device.getSamplerStatesProperty()[0] = gfx::SamplerState::LinearClamp;
            spriteEffect->setWorldProperty(xna::Matrix::CreateFromQuaternion(toXna(toRender(world, axisAngle({0.0f, 1.0f, 0.0f}, sky.yaw)))));
            spriteEffect->setViewProperty(view);
            spriteEffect->setProjectionProperty(projection);
            spriteEffect->setLightingEnabledProperty(false);
            spriteEffect->setVertexColorEnabledProperty(false);
            spriteEffect->setTextureEnabledProperty(true);
            spriteEffect->setTextureProperty(picture);
            const float brightness = skyBrightness();
            spriteEffect->setDiffuseColorProperty({brightness, brightness, brightness});
            spriteEffect->getCurrentTechniqueProperty()->getPassesProperty()[0]->Apply();
            device.DrawUserPrimitives(gfx::PrimitiveType::TriangleList, dome, 0, static_cast<int>(dome.size() / 3));
            spriteEffect->setDiffuseColorProperty({1.0f, 1.0f, 1.0f});
            device.setBlendStateProperty(blend);
            device.setDepthStencilStateProperty(depth);
            device.setRasterizerStateProperty(rasterizer);
            device.getSamplerStatesProperty()[0] = sampled;
            return 1;
        }

        /** @return The brightest directional light, which is the one that casts shadows. */
        const ViewLight* setLighting(const World& world, const std::vector<ViewLight>& lights)
        {
            eng::ForwardLighting& lighting = forward.Lighting();
            lighting = {};
            const Studio::SceneEnvironment& environment = world.environment();
            lighting.ambientColor = toLinear(environment.ambientColor);
            lighting.fogEnabled = environment.fogEnabled;
            // As it is seen: the effects make light of it themselves. Made linear here as well, every fog was far too dark.
            lighting.fogColor = {static_cast<float>(environment.fogColor.r) / 255.0f, static_cast<float>(environment.fogColor.g) / 255.0f, static_cast<float>(environment.fogColor.b) / 255.0f};
            lighting.fogStart = environment.fogStart;
            lighting.fogEnd = environment.fogEnd;
            if (environment.fogEnabled && CNA::GraphicsRendererSelection::GetActive() == CNA::GraphicsRendererType::Software) { problem("the software renderer draws no fog"); }
            binder->lights.clear();

            std::vector<const ViewLight*> suns;
            for (const ViewLight& light : lights)
            {
                if (light.kind == LightKind::Directional) { suns.push_back(&light); continue; }
                eng::LocalLight local;
                local.kind = light.kind == LightKind::Spot ? eng::LocalLight::Kind::Spot : eng::LocalLight::Kind::Point;
                local.position = toXna(light.position);
                local.direction = toXna(light.direction);
                local.color = toXna(light.color);
                local.range = light.range;
                local.innerAngle = light.innerAngle;
                local.outerAngle = light.outerAngle;
                binder->lights.push_back(local);
            }
            // A scene without any light is lit, so that a first cube can be seen.
            if (lights.empty()) { lighting.ambientColor = {0.25f, 0.27f, 0.3f}; return nullptr; }

            const auto brightness = [](const ViewLight* light) { return light->color.x * 0.299f + light->color.y * 0.587f + light->color.z * 0.114f; };
            std::ranges::stable_sort(suns, std::ranges::greater{}, brightness);
            lighting.defaultLighting = false;
            lighting.lightColor = suns.empty() ? xna::Vector3{0.0f, 0.0f, 0.0f} : toXna(suns.front()->color);
            lighting.lightDirection = suns.empty() ? xna::Vector3{0.0f, -1.0f, 0.0f} : toXna(suns.front()->direction);
            for (std::size_t i = 1; i < suns.size() && i < 3; ++i)
            {
                lighting.fillLights.push_back({toXna(suns[i]->direction), toXna(suns[i]->color), toXna(suns[i]->color)});
            }
            if (suns.size() > 3) { problem("more than three directional lights: only the brightest three are drawn"); }
            return suns.empty() ? nullptr : suns.front();
        }

        /** @brief Takes out what throws no shadow into the picture, or none that one would notice. */
        void dropUnseenShadows(std::vector<eng::RenderItem>& casters, const std::vector<Box>& around, const ViewLight& sun, const ViewCamera& camera, float radius)
        {
            eng::Camera view;  // As `draw` makes it, so that what the walls hide is found out once for both.
            view.SetPosition(toXna(camera.position));
            view.SetMatrices(toXna(camera.view), toXna(camera.projection));
            const xna::Matrix whole = view.View() * view.Projection();
            const Matrix seen{whole.M11, whole.M12, whole.M13, whole.M14, whole.M21, whole.M22, whole.M23, whole.M24, whole.M31, whole.M32, whole.M33, whole.M34, whole.M41, whole.M42, whole.M43, whole.M44};
            const ShadowReach plain{seen, {0.0f, -1.0f, 0.0f}, camera.position.y, 0.0f};
            float ground = camera.position.y;
            for (const Box& box : boxes) { if (box.low.y < ground && plain.reaches(box.low, box.high)) { ground = box.low.y; } }
            const ShadowReach reach{seen, sun.direction, ground, radius * 2.0f};
            const Occlusion* walled = walls.empty() ? nullptr : &hiddenFrom(sight, view);
            if (walled != nullptr && walled->isEmpty()) { walled = nullptr; }
            std::size_t left = 0;
            for (std::size_t i = 0; i < casters.size(); ++i)
            {
                const auto& ball = casters[i].bounds;
                // So small from here that its shadow is a dot.
                if (ball.Radius < length(Vector3{ball.Center.X, ball.Center.Y, ball.Center.Z} - camera.position) * 0.004f) { continue; }
                if (!reach.reaches(around[i].low, around[i].high)) { continue; }
                const auto [low, high] = reach.withShadow(around[i].low, around[i].high);
                if (walled != nullptr && walled->hides(low, high)) { continue; }
                if (left != i) { casters[left] = casters[i]; }
                ++left;
            }
            casters.resize(left);
        }

        int drawShadows(const World& world, const ViewLight* sun, const ViewCamera& camera)
        {
            binder->shadows = nullptr;
            if (world.environment().shadowDistance < 0.0f) { return 0; }  // A scene that asks for none gets none, and pays for none.
            std::vector<eng::RenderItem> casters;
            std::vector<Box> around;
            for (std::size_t i = 0; i < items.size(); ++i) { if (casts[i] != 0) { casters.push_back(items[i]); around.push_back(boxes[i]); } }
            casters.insert(casters.end(), shades.begin(), shades.end());
            around.insert(around.end(), shadeBoxes.begin(), shadeBoxes.end());
            if (sun == nullptr || casters.empty() || shadowsUnavailable) { return 0; }
            try
            {
                if (!shadowMap)
                {
                    if (!device.SupportsShadowSamplingEXT()) { shadowsUnavailable = true; problem("this renderer draws no shadows"); return 0; }
                    // Filled by the CPU, a large map costs more than the rest of the frame.
                    const bool software = CNA::GraphicsRendererSelection::GetActive() == CNA::GraphicsRendererType::Software;
                    shadowMap = std::make_unique<eng::ShadowMap>(device, software ? 512 : 2048);
                    (void)CnaEngine::Enhanced::CalibrateShadowMap(device, *shadowMap);
                }
                // One map around everything that casts, or, in a scene too large for that, round what is before the camera.
                xna::Vector3 low = casters.front().bounds.Center, high = low;
                for (const eng::RenderItem& item : casters)
                {
                    const xna::Vector3 r{item.bounds.Radius, item.bounds.Radius, item.bounds.Radius};
                    low = xna::Vector3::Min(low, item.bounds.Center - r);
                    high = xna::Vector3::Max(high, item.bounds.Center + r);
                }
                const float all = std::max((high - low).Length() * 0.5f, 1.0f), reach = world.environment().shadowDistance;
                float radius = std::min(all, 200.0f);
                xna::Vector3 middle = (low + high) * 0.5f;
                if (reach > 0.0f && all > reach && !camera.orthographic)
                {
                    radius = reach;
                    // Little of what lies behind the camera throws a shadow into the picture.
                    middle = toXna(camera.position) + xna::Vector3{-camera.view.m13, -camera.view.m23, -camera.view.m33} * (reach * 0.8f);
                }
                shadowMap->Fit(toXna(-sun->direction), middle, radius);
                // After the map was fitted, which is not to change with the way the camera turns.
                if (!camera.orthographic) { dropUnseenShadows(casters, around, *sun, camera, radius); }
                shadowTriangles = 0;
                for (const eng::RenderItem& item : casters) { shadowTriangles += static_cast<int>(item.mesh->PrimitiveCount()); }
                shadowMap->Render(device, casters);
                binder->shadows = shadowMap.get();
                return shadowMap->CastersDrawn();
            }
            catch (const std::exception& error)
            {
                shadowsUnavailable = true;
                problem(std::string{"no shadows: "} + error.what());
                return 0;
            }
        }

        /** @brief Puts what is missing of @p layout on the page. @return False when the page is full. */
        bool place(GlyphPage& page, const TextLayout& layout, int pixels)
        {
            const std::size_t area = static_cast<std::size_t>(page.side) * static_cast<std::size_t>(page.side);
            if (page.pixels.size() != area) { page.pixels.assign(area, xna::Color(255, 255, 255, 0)); }
            for (const TextLayout::Glyph& glyph : layout.glyphs)
            {
                if (page.places.contains(glyph.character)) { continue; }
                const GlyphImage image = fonts.glyph(glyph.font, glyph.character, pixels);
                if (page.x + image.width + 1 > page.side) { page.x = 1; page.y += page.rowHeight + 1; page.rowHeight = 0; }
                if (image.width + 2 > page.side || page.y + image.height + 1 > page.side) { return false; }
                for (int row = 0; row < image.height; ++row)
                {
                    for (int column = 0; column < image.width; ++column)
                    {
                        page.pixels[static_cast<std::size_t>((page.y + row) * page.side + page.x + column)] = xna::Color(255, 255, 255, static_cast<int>(image.coverage[static_cast<std::size_t>(row * image.width + column)]));
                    }
                }
                page.places[glyph.character] = {page.x, page.y, image.width, image.height, image.left, image.top};
                page.x += image.width + 1;
                page.rowHeight = std::max(page.rowHeight, image.height);
                page.texture.reset();
            }
            return true;
        }

        /** @brief As large as the text is seen, so that its edges are sharp. */
        int pixelsOf(const SpriteQuad& quad, const ViewCamera& camera) const
        {
            const auto& viewport = device.getViewportProperty();
            const Vector2 size{static_cast<float>(viewport.getWidthProperty()), static_cast<float>(viewport.getHeightProperty())};
            const auto top = project(camera, quad.corners[0], size), bottom = project(camera, quad.corners[3], size);
            if (!top || !bottom || !(quad.layout.size.y > 0.0f)) { return 32; }
            const float seen = std::hypot(top->x - bottom->x, top->y - bottom->y) * quad.text->size / quad.layout.size.y;
            const int pixels = static_cast<int>(std::lround(std::clamp(seen, 6.0f, 192.0f)));
            // A text that grows step by step does not need a page for every step.
            return pixels <= 40 ? pixels : (pixels + 7) / 8 * 8;
        }

        gfx::Texture2D* addText(const SpriteQuad& quad, const ViewCamera& camera)
        {
            const Uuid font = quad.text->font.id;
            const int pixels = pixelsOf(quad, camera);
            if (pages.size() > 32 && !pages.contains({font, pixels})) { pages.clear(); }
            GlyphPage& page = pages[{font, pixels}];
            while (!place(page, quad.layout, pixels))
            {
                const int side = page.side * 2;
                if (side > 4096) { problem("a text has more characters than fit on a page"); break; }
                page = {};
                page.side = side;
            }
            if (!page.texture)
            {
                page.texture = std::make_unique<gfx::Texture2D>(device, page.side, page.side);
                page.texture->SetData(page.pixels.data(), static_cast<int>(page.pixels.size()));
            }
            const xna::Color tint = toXna(quad.tint);
            const float unit = quad.text->size / static_cast<float>(pixels), texel = 1.0f / static_cast<float>(page.side);
            const Vector3 right = (quad.corners[1] - quad.corners[0]) * (1.0f / std::max(quad.layout.size.x, 1e-6f));
            const Vector3 down = (quad.corners[3] - quad.corners[0]) * (1.0f / quad.layout.size.y);
            const auto lay = [&](Vector2 by, const xna::Color& colour) {
                for (const TextLayout::Glyph& glyph : quad.layout.glyphs)
                {
                    const auto found = page.places.find(glyph.character);
                    if (found == page.places.end()) { continue; }
                    const GlyphPage::Place& at = found->second;
                    // The letter's box in the text, and the part of it that is not cut away.
                    float x0 = glyph.x + by.x + static_cast<float>(at.left) * unit, y0 = glyph.y + by.y + static_cast<float>(at.top) * unit;
                    float x1 = x0 + static_cast<float>(at.width) * unit, y1 = y0 + static_cast<float>(at.height) * unit;
                    const float left = x0, top = y0;
                    if (quad.cut)
                    {
                        const auto& [low, high] = *quad.cut;
                        x0 = std::max(x0, low.x - quad.corners[0].x);
                        x1 = std::min(x1, high.x - quad.corners[0].x);
                        y0 = std::max(y0, quad.corners[0].y - low.y);
                        y1 = std::min(y1, quad.corners[0].y - high.y);
                        if (x0 >= x1 || y0 >= y1) { continue; }
                    }
                    for (const auto& [u, v] : {std::pair{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}})
                    {
                        const float x = u == 0 ? x0 : x1, y = v == 0 ? y0 : y1;
                        spriteVertices.emplace_back(toXna(quad.corners[0] + right * x + down * y), colour,
                                                    xna::Vector2{(static_cast<float>(at.x) + (x - left) / unit) * texel, (static_cast<float>(at.y) + (y - top) / unit) * texel});
                    }
                }
            };
            // The shadow is the same letters six times, faint, round where they stand and a little below: together a soft
            // edge. All of it before the first letter, or it would lie on the one beside.
            if (const Color shade = quad.text->shadow; shade.a > 0)
            {
                const xna::Color faint = toXna(Color{shade.r, shade.g, shade.b, static_cast<std::uint8_t>(shade.a * quad.tint.a / 255 / 2)});
                const float away = std::max(quad.text->size * 0.045f, unit);
                for (const auto& [x, y] : {std::pair{-1.0f, -0.6f}, {1.0f, -0.6f}, {-1.0f, 1.0f}, {1.0f, 1.0f}, {0.0f, 1.6f}, {0.0f, 0.6f}}) { lay({x * away, y * away}, faint); }
            }
            lay({}, tint);
            return page.texture.get();
        }

        /**
         * @brief The part of its sheet a quad shows, without a hair of what lies beside it there.
         *
         * Where edges are smoothed by several samples a pixel, a pixel at the edge is coloured from its middle, which
         * may lie up to half a pixel outside of the quad, and so in the next tile of the sheet. That much is taken off
         * where the part does not end with the picture. No pixel shows another texel for it than it should.
         */
        static std::array<Vector2, 4> within(const SpriteQuad& quad, const ViewCamera& camera, Vector2 size)
        {
            std::array<Vector2, 4> uv = quad.uv;
            const auto from = project(camera, quad.corners[0], size), right = project(camera, quad.corners[1], size), down = project(camera, quad.corners[3], size);
            if (!from || !right || !down) { return uv; }
            const auto cut = [](float& low, float& high, float pixels) {
                const float by = (high - low) * std::min(0.4f / std::max(pixels, 1e-3f), 0.25f);
                const auto ends = [](float value) { return value <= 0.0f || value >= 1.0f; };
                if (!ends(low)) { low += by; }
                if (!ends(high)) { high -= by; }
            };
            float u0 = uv[0].x, v0 = uv[0].y, u1 = uv[2].x, v1 = uv[2].y;
            cut(u0, u1, length(*right - *from));
            cut(v0, v1, length(*down - *from));
            return {{{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}}};
        }

        int drawSprites(const std::vector<SpriteQuad>& quads, const ViewCamera& camera)
        {
            if (quads.empty()) { return 0; }
            const auto& viewport = device.getViewportProperty();
            const Vector2 seen{static_cast<float>(viewport.getWidthProperty()), static_cast<float>(viewport.getHeightProperty())};
            device.setDepthStencilStateProperty(camera.orthographic ? gfx::DepthStencilState::None : gfx::DepthStencilState::DepthRead);
            device.setRasterizerStateProperty(gfx::RasterizerState::CullNone);
            spriteEffect->setWorldProperty(xna::Matrix::getIdentityProperty());
            spriteEffect->setViewProperty(toXna(camera.view));
            spriteEffect->setProjectionProperty(toXna(camera.projection));
            spriteEffect->setLightingEnabledProperty(false);
            spriteEffect->setVertexColorEnabledProperty(true);
            spriteEffect->setTextureEnabledProperty(true);

            int calls = 0;
            for (std::size_t begin = 0; begin < quads.size();)
            {
                std::size_t end = begin;
                spriteVertices.clear();
                gfx::Texture2D* image = nullptr;
                const ParticleEmitter* emitter = quads[begin].emitter;
                if (quads[begin].text != nullptr) { image = addText(quads[begin], camera); ++end; }
                else if (emitter != nullptr)
                {
                    particleCorners.clear();
                    particleColors.clear();
                    addParticles(*emitter, camera, particleCorners, particleColors);
                    for (std::size_t i = 0; i < particleColors.size(); ++i)
                    {
                        const xna::Color tint = toXna(particleColors[i]);
                        for (const std::size_t corner : {0u, 1u, 2u, 0u, 2u, 3u}) { spriteVertices.emplace_back(toXna(particleCorners[i * 4 + corner]), tint, toXna(quads[begin].uv[corner])); }
                    }
                    image = emitter->texture.isSet() ? texture(emitter->texture.id) : nullptr;
                    if (image == nullptr) { image = dot.get(); }
                    ++end;
                }
                else for (; end < quads.size() && quads[end].text == nullptr && quads[end].emitter == nullptr && quads[end].texture == quads[begin].texture && quads[end].missing == quads[begin].missing && quads[end].plain == quads[begin].plain; ++end)
                {
                    const SpriteQuad& quad = quads[end];
                    const xna::Color tint = quad.missing ? xna::Color(200, 60, 140, 255) : toXna(quad.tint);
                    const std::array<Vector2, 4> uv = quad.missing || quad.plain ? quad.uv : within(quad, camera, seen);
                    for (const std::size_t corner : {0u, 1u, 2u, 0u, 2u, 3u})
                    {
                        spriteVertices.emplace_back(toXna(quad.corners[corner]), tint, toXna(uv[corner]));
                    }
                }
                if (image == nullptr) { image = quads[begin].missing || quads[begin].plain ? white.get() : texture(quads[begin].texture); }
                device.setBlendStateProperty(emitter != nullptr && emitter->additive ? gfx::BlendState::Additive : gfx::BlendState::NonPremultiplied);
                device.getSamplerStatesProperty()[0] = sampler(quads[begin].texture, false);
                spriteEffect->setTextureProperty(image);
                auto& passes = spriteEffect->getCurrentTechniqueProperty()->getPassesProperty();
                for (int pass = 0; pass < passes.getCountProperty(); ++pass)
                {
                    passes[pass]->Apply();
                    device.DrawUserPrimitives(gfx::PrimitiveType::TriangleList, spriteVertices, 0, static_cast<int>(spriteVertices.size() / 3));
                }
                ++calls;
                begin = end;
            }
            return calls;
        }
    };

    SceneRenderer::SceneRenderer(gfx::GraphicsDevice& device, const Studio::AssetDatabase& assets) : impl_(std::make_unique<Impl>(device, assets)) {}
    SceneRenderer::~SceneRenderer() = default;

    void SceneRenderer::prepare(const World& world, const ViewCamera& camera)
    {
        const auto began = std::chrono::steady_clock::now();
        impl_->collect(world, camera);
        const auto collected = std::chrono::steady_clock::now();
        std::vector<ViewLight> lights = collectLights(world);
        std::erase_if(lights, [&](ViewLight& light) {
            if (!(light.drawDistance > 0.0f) || camera.orthographic || light.kind == LightKind::Directional) { return false; }
            // Gone little by little, over the last fifth of the way.
            const float left = std::clamp((light.drawDistance - length(light.position - camera.position)) / (light.drawDistance * 0.2f), 0.0f, 1.0f);
            light.color = light.color * left;
            return left <= 0.0f;
        });
        const ViewLight* sun = impl_->setLighting(world, lights);
        impl_->setSurroundings(world);
        if (impl_->isFlat())
        {
            eng::ForwardLighting& lighting = impl_->forward.Lighting();
            lighting = {};
            lighting.defaultLighting = false;
            lighting.ambientColor = {1.0f, 1.0f, 1.0f};
            lighting.lightColor = {0.0f, 0.0f, 0.0f};
            impl_->binder->lights.clear();
            impl_->binder->setEnvironment({});
            sun = nullptr;
        }
        const auto lit = std::chrono::steady_clock::now();
        impl_->drawShadows(world, sun, camera);
        impl_->moveWater(world.time());
        impl_->drawMirror(camera);
        const auto ms = [](auto span) { return std::chrono::duration<double, std::milli>(span).count(); };
        impl_->spent = {ms(collected - began), ms(lit - collected), ms(std::chrono::steady_clock::now() - lit)};
    }

    std::string SceneRenderer::heaviest(std::size_t count, bool byDraws) const
    {
        const Impl& self = *impl_;
        std::unordered_map<const void*, std::string> names;
        for (const auto& [id, model] : self.models)
        {
            if (!model) { continue; }
            const Studio::AssetRecord* record = self.assets.find(id);
            const std::string name = record != nullptr ? record->sourcePath : id.toString();
            for (const auto& part : model->parts)
            {
                names[&part.mesh] = name;
                if (part.pieces) { for (const auto& piece : *part.pieces) { names[&piece.mesh] = name; } }
            }
        }
        std::map<std::string, std::pair<int, int>> cost;
        for (const eng::RenderItem& item : self.seen)
        {
            const int times = item.instances != nullptr ? static_cast<int>(item.instances->Count()) : 1;
            const auto named = names.find(item.mesh);
            auto& [triangles, draws] = cost[named != names.end() ? named->second : std::string{"(shapes and what is bent)"}];
            triangles += static_cast<int>(item.mesh->PrimitiveCount()) * times;
            ++draws;
        }
        std::vector<std::pair<std::string, std::pair<int, int>>> sorted{cost.begin(), cost.end()};
        std::ranges::sort(sorted, [byDraws](const auto& a, const auto& b) { return byDraws ? a.second.second > b.second.second : a.second.first > b.second.first; });
        std::string out;
        for (std::size_t i = 0; i < sorted.size() && i < count; ++i) { out += (i > 0 ? "; " : "") + sorted[i].first + " " + std::to_string(sorted[i].second.first) + " in " + std::to_string(sorted[i].second.second); }
        return out;
    }

    void SceneRenderer::drawInterface(const World& world)
    {
        Impl& self = *impl_;
        const auto& viewport = self.device.getViewportProperty();
        const float aspect = static_cast<float>(viewport.getWidthProperty()) / static_cast<float>(std::max(viewport.getHeightProperty(), 1));
        (void)self.drawSprites(screenQuads(world, aspect, textureSizes(), texts()), screenCamera(aspect));
    }

    void SceneRenderer::stretch(gfx::Texture2D& picture)
    {
        Impl& self = *impl_;
        gfx::GraphicsDevice& device = self.device;
        device.setBlendStateProperty(gfx::BlendState::Opaque);
        device.setDepthStencilStateProperty(gfx::DepthStencilState::None);
        device.setRasterizerStateProperty(gfx::RasterizerState::CullNone);
        device.getSamplerStatesProperty()[0] = gfx::SamplerState::LinearClamp;
        self.spriteEffect->setWorldProperty(xna::Matrix::getIdentityProperty());
        self.spriteEffect->setViewProperty(xna::Matrix::getIdentityProperty());
        self.spriteEffect->setProjectionProperty(xna::Matrix::getIdentityProperty());
        self.spriteEffect->setLightingEnabledProperty(false);
        self.spriteEffect->setVertexColorEnabledProperty(true);
        self.spriteEffect->setTextureEnabledProperty(true);
        self.spriteEffect->setTextureProperty(&picture);
        // The corners of the window as the device has them, and those of the picture: its top is at the top.
        const std::array<std::pair<xna::Vector3, xna::Vector2>, 4> corners{{{{-1.0f, 1.0f, 0.0f}, {0.0f, 0.0f}}, {{1.0f, 1.0f, 0.0f}, {1.0f, 0.0f}}, {{1.0f, -1.0f, 0.0f}, {1.0f, 1.0f}}, {{-1.0f, -1.0f, 0.0f}, {0.0f, 1.0f}}}};
        self.spriteVertices.clear();
        for (const std::size_t corner : {0u, 1u, 2u, 0u, 2u, 3u}) { self.spriteVertices.emplace_back(corners[corner].first, xna::Color(255, 255, 255, 255), corners[corner].second); }
        auto& passes = self.spriteEffect->getCurrentTechniqueProperty()->getPassesProperty();
        for (int pass = 0; pass < passes.getCountProperty(); ++pass)
        {
            passes[pass]->Apply();
            device.DrawUserPrimitives(gfx::PrimitiveType::TriangleList, self.spriteVertices, 0, 2);
        }
    }

    SceneRenderStats SceneRenderer::draw(const World& world, const ViewCamera& camera, bool interface)
    {
        Impl& self = *impl_;
        SceneRenderStats stats;
        // A flat +Y down view reaches as far behind its camera as before it, so the eye stands among the
        // things it shows, and those before it would throw their highlights away from it. Moved back until
        // everything is in front, it sees the same picture; the fog is measured from where it was.
        xna::Matrix seen = toXna(camera.view), projected = toXna(camera.projection);
        xna::Vector3 eye = toXna(camera.position);
        float back = 0.0f;
        if (camera.orthographic && projected.M33 != 0.0f) { back = std::max(-projected.M43 / projected.M33, 0.0f); }
        if (back > 0.0f)
        {
            eye = eye + xna::Vector3{seen.M13, seen.M23, seen.M33} * back;
            seen = seen * xna::Matrix::CreateTranslation(0.0f, 0.0f, -back);
            projected = xna::Matrix::CreateTranslation(0.0f, 0.0f, back) * projected;
        }
        const int skyCalls = self.drawSky(world, camera);
        eng::Camera view;
        view.SetPosition(eye);
        view.SetMatrices(seen, projected);
        eng::ForwardLighting& lighting = self.forward.Lighting();
        lighting.fogStart += back;
        lighting.fogEnd += back;

        self.queue.Clear();
        self.see(view, static_cast<std::size_t>(std::clamp<std::int64_t>(world.environment().lightsPerSurface, 1, 16)));
        for (const eng::RenderItem& item : self.seen) { self.queue.Submit(item); }
        self.queue.Sort(eye);

        const auto& viewport = self.device.getViewportProperty();
        const float aspect = static_cast<float>(viewport.getWidthProperty()) / static_cast<float>(std::max(viewport.getHeightProperty(), 1));
        const std::vector<SpriteQuad> quads = spriteQuads(world, textureSizes(), texts()), over = interface ? screenQuads(world, aspect, textureSizes(), texts()) : std::vector<SpriteQuad>{};
        world.each<Text>([&](const Text& text) { if (!text.font.isSet()) { self.problem("the text of '" + text.entity().name() + "' has no font"); } });
        int spriteCalls = 0;
        self.forward.AddPass(eng::PassPoint::AfterTransparent, "sprites", [&](gfx::GraphicsDevice&, const eng::Camera&, eng::RenderStatistics&) {
            spriteCalls = self.drawSprites(quads, camera) + self.drawSprites(over, screenCamera(aspect));
        });
        int mirrorCalls = 0;
        if (self.mirror.ready)
        {
            self.forward.AddPass(eng::PassPoint::AfterOpaque, "mirror", [&](gfx::GraphicsDevice&, const eng::Camera&, eng::RenderStatistics&) { mirrorCalls = self.layMirror(view, camera, world.environment()); });
        }
        eng::RenderStatistics counted;
        self.forward.Render(self.queue, view, &counted);
        self.forward.RemovePass("sprites");
        self.forward.RemovePass("mirror");
        lighting.fogStart -= back;
        lighting.fogEnd -= back;
        for (const std::string& fallback : self.forward.LastFallbacks()) { self.problem(fallback); }

        for (const eng::RenderItem& item : self.seen)
        {
            const int count = item.instances != nullptr ? static_cast<int>(item.instances->Count()) : 1;
            stats.meshes += count;
            stats.triangles += item.mesh->PrimitiveCount() * count;
        }
        stats.sprites = static_cast<int>(quads.size() + over.size());
        stats.hidden = self.hidden;
        stats.mirrorDraws = self.mirror.draws + mirrorCalls;
        stats.triangles += self.mirror.triangles;
        stats.drawCalls = static_cast<int>(self.seen.size()) + spriteCalls + skyCalls + stats.mirrorDraws;
        stats.lights = static_cast<int>(collectLights(world).size());
        stats.shadowCasters = self.binder->shadows != nullptr ? self.shadowMap->CastersDrawn() : 0;
        stats.shadowTriangles = self.binder->shadows != nullptr ? self.shadowTriangles : 0;
        stats.collecting = self.spent[0];
        stats.lighting = self.spent[1];
        stats.shadowing = self.spent[2];
        return stats;
    }

    void SceneRenderer::setMeshView(MeshView view) { impl_->meshView = view; }
    void SceneRenderer::setReflections(bool on) { impl_->reflections = on; }

    void SceneRenderer::invalidate(const Uuid& asset)
    {
        impl_->items.clear();
        impl_->reported.clear();
        // Materials and models hold others by reference, so they go whatever changed.
        impl_->materials.clear();
        impl_->kept.clear();
        impl_->seen.clear();  // What was found for the last picture points at them.
        impl_->skySources.clear();
        // Costly, and not to be made again at every step of a drag at some material's roughness.
        if (impl_->surroundings && (!asset.isValid() || asset == impl_->surroundings->map || asset == impl_->surroundings->panorama)) { impl_->surroundings.reset(); }
        impl_->fonts.invalidate(asset);
        impl_->walls.clear();
        if (asset.isValid()) { impl_->wallsOf.erase(asset); } else { impl_->wallsOf.clear(); }
        std::erase_if(impl_->pages, [&](const auto& page) { return !asset.isValid() || page.first.first == asset; });
        if (!asset.isValid()) { impl_->textures.clear(); impl_->shaped.clear(); impl_->models.clear(); impl_->meshBoxes.clear(); impl_->sameNodes.clear(); return; }
        impl_->textures.erase(asset);
        impl_->shaped.clear();  // They borrow from the models.
        impl_->sameNodes.clear();
        if (const auto gone = impl_->models.find(asset); gone != impl_->models.end() && gone->second != nullptr)
        {
            for (const Impl::GpuPart& part : gone->second->parts) { impl_->meshBoxes.erase(&part.mesh); }
        }
        impl_->models.erase(asset);
    }

    gfx::Texture2D* SceneRenderer::texture(const Uuid& asset) { return impl_->texture(asset); }

    TextLayoutProvider SceneRenderer::texts()
    {
        return [this](const Text& text) {
            TextLayout made = impl_->fonts.layout(text);
            for (std::string& problem : impl_->fonts.takeProblems()) { impl_->problem(std::move(problem)); }
            return made;
        };
    }

    TextureSizeProvider SceneRenderer::textureSizes()
    {
        return [this](const Uuid& id) {
            const gfx::Texture2D* found = impl_->texture(id);
            return found == nullptr ? Vector2{} : Vector2{static_cast<float>(found->getWidthProperty()), static_cast<float>(found->getHeightProperty())};
        };
    }

    Studio::MeshProvider SceneRenderer::meshes()
    {
        return [this](const Uuid& id) -> const Studio::MeshData* {
            const Impl::Model* found = impl_->model(id, true);
            return found == nullptr ? nullptr : &found->source;
        };
    }

    std::vector<std::string> SceneRenderer::takeProblems() { return std::exchange(impl_->problems, {}); }
}
