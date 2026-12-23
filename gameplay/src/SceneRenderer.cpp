// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/SceneRenderer.hpp"

#include "CNA/Gameplay/CnaAccess.hpp"
#include "CNA/Gameplay/PrimitiveMesh.hpp"
#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Gameplay/EnvironmentLight.hpp"
#include "CNA/Studio/Assets/EnvironmentMapDocument.hpp"
#include "CNA/Studio/Assets/ImageDecode.hpp"
#include "CNA/Studio/Assets/MaterialDocument.hpp"
#include "CNA/Studio/Assets/ModelImport.hpp"
#include "CNA/Studio/Core/ModelPose.hpp"
#include "CNA/Studio/Assets/TextureImport.hpp"
#include "CNA/Studio/Scene/SceneSky.hpp"

#include "CNA/GraphicsRendererSelection.hpp"
#include "CnaEngine/Enhanced/PbrMaterialBinder.hpp"
#include "CnaEngine/Enhanced/ShadowReception.hpp"
#include "CnaEngine/Graphics/ForwardRenderer.hpp"
#include "CnaEngine/Graphics/LocalLights.hpp"
#include "CnaEngine/Graphics/ShadowMap.hpp"
#include "Microsoft/Xna/Framework/Graphics/DynamicVertexBuffer.hpp"
#include "Microsoft/Xna/Framework/Graphics/PunctualLightEXT.hpp"
#include "Microsoft/Xna/Framework/Graphics/SamplerState.hpp"
#include "Microsoft/Xna/Framework/Graphics/SkinnedPbrEffect.hpp"
#include "Microsoft/Xna/Framework/Graphics/TextureCube.hpp"
#include "Microsoft/Xna/Framework/Graphics/VertexPositionColorTexture.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <exception>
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
            struct ItemOptions { bool receiveShadows = true; };

            SceneBinder(gfx::GraphicsDevice& device, std::shared_ptr<eng::StockMaterialBinder> stock)
                : stock_(stock), inner_(device, std::move(stock)) {}

            std::vector<eng::LocalLight> lights;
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
                if (shadows != nullptr)
                {
                    inner_.Effect().setShadowMapEXT(&shadows->Map());
                    inner_.Effect().setLightViewProjectionEXT(shadows->LightViewProjection());
                    // Twelve texels of depth: three, on a surface four times as steep to the light as
                    // to its side. The map is 2 radii wide and 4 deep, and depth is stored in half
                    // its range. SuggestedBias() assumes that everything lies as level ground does,
                    // which stripes walls under a high sun and loses shadows under a low one.
                    inner_.Effect().setShadowDepthBiasEXT(3.0f / static_cast<float>(shadows->Size()) + 1.5f * std::ldexp(1.0f, -shadows->PrecisionBits()));
                    inner_.Effect().setShadowFilterRadiusEXT(1);
                }
                else
                {
                    inner_.Effect().setShadowsEnabledEXT(false);
                    inner_.Effect().setShadowMapEXT(nullptr);
                }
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
                if (const auto chosen = eng::StrongestLight(lights, item.bounds))
                {
                    const eng::LocalLight& light = lights[*chosen];
                    scale = kFalloffReach / light.range;
                    seenFrom = &scaled_[*chosen];
                    drawn.world = item.world * xna::Matrix::CreateScale(scale);
                    punctual.Kind = light.kind == eng::LocalLight::Kind::Spot ? gfx::PunctualLightKindEXT::Spot : gfx::PunctualLightKindEXT::Point;
                    punctual.Position = light.position * scale;
                    punctual.Direction = light.direction;
                    punctual.DiffuseColor = light.color;
                    punctual.Range = kFalloffReach;
                    punctual.InnerAngle = light.innerAngle;
                    punctual.OuterAngle = light.outerAngle;
                }
                inner_.Effect().setPunctualLightEXT(punctual);
                if (shadows != nullptr)
                {
                    inner_.Effect().setLightViewProjectionEXT(xna::Matrix::CreateScale(1.0f / scale) * shadows->LightViewProjection());
                    const auto* options = static_cast<const ItemOptions*>(item.userData);
                    inner_.Effect().setShadowsEnabledEXT(options == nullptr || options->receiveShadows);
                }
                return inner_.Apply(device, drawn, bucket, *seenFrom, fallback);
            }

            [[nodiscard]] const gfx::BlendState& BlendStateFor(const eng::RenderItem& item) const override { return inner_.BlendStateFor(item); }

        private:
            static constexpr float kFalloffReach = 3.5f;

            std::vector<eng::Camera> scaled_;  ///< The frame's camera in the space of each light.
            std::shared_ptr<eng::StockMaterialBinder> stock_;
            CnaEngine::Enhanced::PbrMaterialBinder inner_;
        };

        const SceneBinder::ItemOptions kReceives{true};
        const SceneBinder::ItemOptions kReceivesNot{false};
    }

    struct SceneRenderer::Impl
    {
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
        };
        struct Model
        {
            Studio::MeshData source;
            std::vector<GpuPart> parts;
            std::vector<std::optional<Matrix>> restInverse;  ///< For each node, from the model to it, as the file was saved.
        };

        gfx::GraphicsDevice& device;
        const Studio::AssetDatabase& assets;
        eng::ForwardRenderer forward;
        MeshView meshView = MeshView::Picture;
        std::shared_ptr<SceneBinder> binder;
        std::unique_ptr<eng::ShadowMap> shadowMap;
        bool shadowsUnavailable = false;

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
        std::size_t usedPalettes = 0;
        std::unique_ptr<gfx::Texture2D> dot;  ///< Round, and gone towards its edge.
        std::vector<Vector3> particleCorners;
        std::vector<Color> particleColors;
        std::vector<gfx::VertexPositionColorTexture> spriteVertices;

        eng::RenderQueue queue;
        std::vector<eng::RenderItem> items;
        std::vector<char> casts;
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
            const bool smaller = Studio::StudioTextureImportSettings::fromJson(asset->importerSettings).generateMipmaps;
            Studio::StudioDecodedImage image = decoded.image;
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
                slot = std::move(made);
            }
            catch (const std::exception& error) { problem("'" + asset->sourcePath + "': " + error.what()); }
            return slot.get();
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
            data.indices = part.indices;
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

        Model* model(const Uuid& id)
        {
            if (!id.isValid()) { return nullptr; }
            if (const auto found = models.find(id); found != models.end()) { return found->second.get(); }
            std::unique_ptr<Model>& slot = models[id];
            const Studio::AssetRecord* asset = record(id, "model");
            if (asset == nullptr) { return nullptr; }
            Studio::ModelImportResult imported = Studio::loadModel(assets.resolvePath(asset->sourcePath), Studio::ModelImportSettings::fromJson(asset->importerSettings));
            for (const Studio::ModelImportWarning& warning : imported.warnings) { problem("'" + asset->sourcePath + "' " + warning.subject + ": " + warning.reason); }
            if (!imported.succeeded) { problem("'" + asset->sourcePath + "' cannot be read as a model"); return nullptr; }
            auto made = std::make_unique<Model>();
            for (const Studio::MeshPart& part : imported.mesh.parts)
            {
                if (part.vertices.empty() || part.indices.size() < 3) { continue; }
                try
                {
                    eng::MeshData data = prepare(part, true);
                    made->parts.push_back({eng::GpuMesh::Upload(device, data, layoutOf(data)), part.name, part.materialIndex, static_cast<std::size_t>(&part - imported.mesh.parts.data()), {}, {}});
                    if (!part.shapes.empty() && part.skin < 0) { made->parts.back().shapeable = std::make_unique<Shapeable>(std::move(data), std::vector<std::uint32_t>{}, -1.0f); }
                }
                catch (const std::exception& error) { problem("'" + asset->sourcePath + "' part '" + part.name + "': " + error.what()); }
            }
            made->source = std::move(imported.mesh);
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

        eng::Material& newMaterial()
        {
            if (usedMaterials == frameMaterials.size()) { frameMaterials.push_back(std::make_unique<eng::Material>()); }
            eng::Material& fresh = *frameMaterials[usedMaterials++];
            fresh = {};
            fresh.shading = eng::ShadingModel::PhysicallyBased;
            fresh.roughness = 0.7f;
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
            target.roughness = source.roughness;
            setAlpha(target, source.alphaMode, source.alpha, source.alphaCutoff);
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

        void apply(eng::Material& target, const Studio::MeshMaterial& source)
        {
            target.sampler = nullptr;
            const auto byPath = [&](const std::string& path) -> gfx::Texture2D* {
                if (path.empty()) { return nullptr; }
                const Studio::AssetRecord* found = assets.findByPath(path);
                if (found == nullptr) { problem("material '" + source.name + "': '" + path + "' is not in the project"); return nullptr; }
                if (target.sampler == nullptr) { target.sampler = &sampler(found->id, true); }
                return texture(found->id);
            };
            target.name = source.name;
            target.diffuseColor = toXna(source.diffuseColor);
            target.emissiveColor = toXna(source.emissiveColor);
            target.metallic = source.metallic;
            target.roughness = source.roughness;
            setAlpha(target, source.alphaMode, source.alpha, source.alphaCutoff);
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
            if (isFlat()) { surface.roughness = 1.0f; }
        }

        void add(const eng::GpuMesh& mesh, eng::Material& surface, const Matrix& matrix, bool castsShadow, bool receivesShadow)
        {
            if (meshView == MeshView::Nothing) { return; }
            showInstead(surface);
            if (determinant3(matrix) < 0.0f) { surface.frontFace = eng::FrontFace::CounterClockwise; }
            eng::RenderItem item;
            item.mesh = &mesh;
            item.material = &surface;
            item.world = toXna(matrix);
            item.bounds = eng::WorldBounds(mesh, item.world);
            item.userData = receivesShadow ? &kReceives : &kReceivesNot;
            items.push_back(item);
            casts.push_back(castsShadow ? 1 : 0);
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

        void collect(const World& world)
        {
            items.clear();
            casts.clear();
            usedMaterials = 0;
            usedPalettes = 0;
            world.each<MeshRenderer>([&](MeshRenderer& renderer) {
                eng::Material& surface = newMaterial();
                if (const Studio::MaterialDocument* chosen = material(renderer.material.id)) { apply(surface, *chosen); }
                const xna::Vector3 tint = toLinear(renderer.color);
                surface.diffuseColor = {surface.diffuseColor.X * tint.X, surface.diffuseColor.Y * tint.Y, surface.diffuseColor.Z * tint.Z};
                if (renderer.color.a < 255)
                {
                    surface.alpha *= static_cast<float>(renderer.color.a) / 255.0f;
                    surface.straightAlpha = true;
                    if (surface.blend == eng::BlendMode::Opaque) { surface.blend = eng::BlendMode::AlphaBlend; }
                }
                add(primitive(renderer.shape), surface, renderMatrix(renderer.entity()), renderer.castShadows, true);
            });
            for (auto& [whose, one] : shaped) { one.used = false; }
            world.each<ModelRenderer>([&](ModelRenderer& renderer) {
                Model* shown = model(renderer.model.id);
                if (shown == nullptr) { return; }
                const Matrix matrix = renderMatrix(renderer.entity());
                const ModelAnimation* animation = renderer.entity().get<ModelAnimation>();
                const bool moves = animation != nullptr && animation->isEnabled() && !animation->places().empty() && animation->places().size() == shown->source.nodes.size();
                for (GpuPart& part : shown->parts)
                {
                    eng::Material& surface = newMaterial();
                    Uuid wanted = renderer.material.id;
                    for (const auto& [name, asset] : renderer.partMaterials)
                    {
                        if (name == part.name && asset.isSet()) { wanted = asset.id; }
                    }
                    if (const Studio::MaterialDocument* chosen = material(wanted)) { apply(surface, *chosen); }
                    else if (part.material >= 0 && static_cast<std::size_t>(part.material) < shown->source.materials.size())
                    {
                        apply(surface, shown->source.materials[static_cast<std::size_t>(part.material)]);
                    }
                    const Studio::MeshPart& source = shown->source.parts[part.source];
                    const std::vector<float>* weights = moves && source.node >= 0 && !source.shapes.empty() ? &animation->weights()[static_cast<std::size_t>(source.node)] : nullptr;
                    if (moves && addSkinned(*shown, part, surface, matrix, animation->places(), weights, renderer)) { continue; }
                    add(inShape(renderer.entity().id(), part.mesh, part.shapeable.get(), source, weights), surface, moves ? carried(*shown, part, matrix, animation->places()) : matrix, renderer.castShadows, renderer.receiveShadows);
                }
            });
            std::erase_if(shaped, [](const auto& one) { return !one.second.used; });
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

        void setSurroundings(const World& world)
        {
            planSky(world.environment());
            gfx::ImageBasedLightEXT light;
            if (sky.isUsable() && sky.lights && !device.SupportsImageBasedLightingEXT()) { problem("this renderer does not light a scene from its sky"); }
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
            // The picture is encoded and the light is not: twice the light is not twice the number.
            const float brightness = std::pow(sky.intensity, 1.0f / 2.2f);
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
            lighting.fogColor = toLinear(environment.fogColor);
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

        int drawShadows(const ViewLight* sun)
        {
            binder->shadows = nullptr;
            std::vector<eng::RenderItem> casters;
            for (std::size_t i = 0; i < items.size(); ++i) { if (casts[i] != 0) { casters.push_back(items[i]); } }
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
                // One map around everything that casts, which suits the size of scene the editor makes.
                xna::Vector3 low = casters.front().bounds.Center, high = low;
                for (const eng::RenderItem& item : casters)
                {
                    const xna::Vector3 r{item.bounds.Radius, item.bounds.Radius, item.bounds.Radius};
                    low = xna::Vector3::Min(low, item.bounds.Center - r);
                    high = xna::Vector3::Max(high, item.bounds.Center + r);
                }
                const float radius = std::clamp((high - low).Length() * 0.5f, 1.0f, 200.0f);
                shadowMap->Fit(toXna(-sun->direction), (low + high) * 0.5f, radius);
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
        bool place(GlyphPage& page, const TextLayout& layout, const Uuid& font, int pixels)
        {
            const std::size_t area = static_cast<std::size_t>(page.side) * static_cast<std::size_t>(page.side);
            if (page.pixels.size() != area) { page.pixels.assign(area, xna::Color(255, 255, 255, 0)); }
            for (const TextLayout::Glyph& glyph : layout.glyphs)
            {
                if (page.places.contains(glyph.character)) { continue; }
                const GlyphImage image = fonts.glyph(font, glyph.character, pixels);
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
            while (!place(page, quad.layout, font, pixels))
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
            for (const TextLayout::Glyph& glyph : quad.layout.glyphs)
            {
                const auto found = page.places.find(glyph.character);
                if (found == page.places.end()) { continue; }
                const GlyphPage::Place& at = found->second;
                for (const auto& [u, v] : {std::pair{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}})
                {
                    const float x = glyph.x + static_cast<float>(at.left + u * at.width) * unit, y = glyph.y + static_cast<float>(at.top + v * at.height) * unit;
                    spriteVertices.emplace_back(toXna(quad.corners[0] + right * x + down * y), tint,
                                                xna::Vector2{static_cast<float>(at.x + u * at.width) * texel, static_cast<float>(at.y + v * at.height) * texel});
                }
            }
            return page.texture.get();
        }

        int drawSprites(const std::vector<SpriteQuad>& quads, const ViewCamera& camera)
        {
            if (quads.empty()) { return 0; }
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
                else for (; end < quads.size() && quads[end].text == nullptr && quads[end].emitter == nullptr && quads[end].texture == quads[begin].texture && quads[end].missing == quads[begin].missing; ++end)
                {
                    const SpriteQuad& quad = quads[end];
                    const xna::Color tint = quad.missing ? xna::Color(200, 60, 140, 255) : toXna(quad.tint);
                    for (const std::size_t corner : {0u, 1u, 2u, 0u, 2u, 3u})
                    {
                        spriteVertices.emplace_back(toXna(quad.corners[corner]), tint, toXna(quad.uv[corner]));
                    }
                }
                if (image == nullptr) { image = quads[begin].missing ? white.get() : texture(quads[begin].texture); }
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

    void SceneRenderer::prepare(const World& world, const ViewCamera&)
    {
        impl_->collect(world);
        const std::vector<ViewLight> lights = collectLights(world);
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
        impl_->drawShadows(sun);
    }

    SceneRenderStats SceneRenderer::draw(const World& world, const ViewCamera& camera)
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
        for (const eng::RenderItem& item : self.items) { self.queue.Submit(item); }
        self.queue.Sort(eye);

        const auto& viewport = self.device.getViewportProperty();
        const float aspect = static_cast<float>(viewport.getWidthProperty()) / static_cast<float>(std::max(viewport.getHeightProperty(), 1));
        const std::vector<SpriteQuad> quads = spriteQuads(world, textureSizes(), texts()), over = screenQuads(world, aspect, textureSizes(), texts());
        world.each<Text>([&](const Text& text) { if (!text.font.isSet()) { self.problem("the text of '" + text.entity().name() + "' has no font"); } });
        int spriteCalls = 0;
        self.forward.AddPass(eng::PassPoint::AfterTransparent, "sprites", [&](gfx::GraphicsDevice&, const eng::Camera&, eng::RenderStatistics&) {
            spriteCalls = self.drawSprites(quads, camera) + self.drawSprites(over, screenCamera(aspect));
        });
        eng::RenderStatistics counted;
        self.forward.Render(self.queue, view, &counted);
        self.forward.RemovePass("sprites");
        lighting.fogStart -= back;
        lighting.fogEnd -= back;
        for (const std::string& fallback : self.forward.LastFallbacks()) { self.problem(fallback); }

        stats.meshes = static_cast<int>(self.items.size());
        stats.sprites = static_cast<int>(quads.size() + over.size());
        for (const eng::RenderItem& item : self.items) { stats.triangles += item.mesh->PrimitiveCount(); }
        stats.drawCalls = stats.meshes + spriteCalls + skyCalls;
        stats.lights = static_cast<int>(collectLights(world).size());
        stats.shadowCasters = self.binder->shadows != nullptr ? self.shadowMap->CastersDrawn() : 0;
        return stats;
    }

    void SceneRenderer::setMeshView(MeshView view) { impl_->meshView = view; }

    void SceneRenderer::invalidate(const Uuid& asset)
    {
        impl_->items.clear();
        impl_->reported.clear();
        // Materials and models hold others by reference, so they go whatever changed.
        impl_->materials.clear();
        impl_->skySources.clear();
        // Costly, and not to be made again at every step of a drag at some material's roughness.
        if (impl_->surroundings && (!asset.isValid() || asset == impl_->surroundings->map || asset == impl_->surroundings->panorama)) { impl_->surroundings.reset(); }
        impl_->fonts.invalidate(asset);
        std::erase_if(impl_->pages, [&](const auto& page) { return !asset.isValid() || page.first.first == asset; });
        if (!asset.isValid()) { impl_->textures.clear(); impl_->shaped.clear(); impl_->models.clear(); return; }
        impl_->textures.erase(asset);
        impl_->shaped.clear();  // They borrow from the models.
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
            const Impl::Model* found = impl_->model(id);
            return found == nullptr ? nullptr : &found->source;
        };
    }

    std::vector<std::string> SceneRenderer::takeProblems() { return std::exchange(impl_->problems, {}); }
}
