// SPDX-License-Identifier: MS-PL

#include "CNA/Studio/Assets/ModelImport.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string_view>
#include <unordered_set>

#include "CNA/Studio/Core/Json.hpp"
#include "CNA/Studio/Core/ModelPose.hpp"
#include "CNA/Studio/Core/StudioMatrix.hpp"

#include "cgltf_prefixed.h"

namespace CNA::Studio
{
    ModelImportSettings ModelImportSettings::fromJson(const JsonValue& importerSettings)
    {
        ModelImportSettings settings;

        const JsonValue& scaleFactor = importerSettings["scaleFactor"];
        if (!scaleFactor.isNull())
        {
            settings.scaleFactor = static_cast<float>(scaleFactor.asNumber(settings.scaleFactor));
        }

        const JsonValue& importMaterials = importerSettings["importMaterials"];
        if (!importMaterials.isNull())
        {
            settings.importMaterials = importMaterials.asBoolean(settings.importMaterials);
        }

        if (importerSettings["normals"].asString() == "Calculate")
        {
            settings.normals = ModelNormals::Calculate;
        }

        return settings;
    }

    namespace
    {
        /**
         * @brief Owns a `cgltf_data*` so that every early return frees it.
         *
         * cgltf's contract is that a successful parse must be matched by `cgltf_free`, and the
         * loading path below has a dozen places it can give up -- an unloadable buffer, a failed
         * validation, a file with no scenes. One `goto`-free way to get that right is to make the
         * pointer own itself.
         */
        class GltfHandle
        {
        public:
            GltfHandle() = default;
            ~GltfHandle() { if (data != nullptr) { cgltf_free(data); } }

            GltfHandle(const GltfHandle&) = delete;
            GltfHandle& operator=(const GltfHandle&) = delete;
            GltfHandle(GltfHandle&&) = delete;
            GltfHandle& operator=(GltfHandle&&) = delete;

            cgltf_data* data = nullptr;
        };

        /**
         * @brief Converts a glTF node matrix into an `StudioMatrix`.
         *
         * A straight element-for-element copy, which is worth a sentence because it looks like it
         * should need a transpose and does not. glTF stores matrices column-major with the
         * translation at indices 12..14; `StudioMatrix` is XNA's row-vector layout with the
         * translation in `m41`..`m43`, which is field index 12..14 in declaration order. The two
         * conventions are transposes of each other *and* the two storage orders are transposes of
         * each other, so the pair cancels exactly.
         */
        StudioMatrix toStudioMatrix(const cgltf_float source[16])
        {
            StudioMatrix result;
            result.m11 = source[0];  result.m12 = source[1];  result.m13 = source[2];  result.m14 = source[3];
            result.m21 = source[4];  result.m22 = source[5];  result.m23 = source[6];  result.m24 = source[7];
            result.m31 = source[8];  result.m32 = source[9];  result.m33 = source[10]; result.m34 = source[11];
            result.m41 = source[12]; result.m42 = source[13]; result.m43 = source[14]; result.m44 = source[15];
            return result;
        }

        /** @brief Returns the determinant of @p matrix's upper-left 3x3, which is its handedness. */
        float determinant3x3(const StudioMatrix& matrix)
        {
            return matrix.m11 * (matrix.m22 * matrix.m33 - matrix.m23 * matrix.m32)
                   - matrix.m12 * (matrix.m21 * matrix.m33 - matrix.m23 * matrix.m31)
                   + matrix.m13 * (matrix.m21 * matrix.m32 - matrix.m22 * matrix.m31);
        }

        /**
         * @brief glTF's Y-up frame to this editor's Y-down world.
         *
         * The whole of the convention conversion, in one line, applied to positions and normals
         * alike. plan.md's ED-400 fixed the editor's world as Y-down so that the 2D and 3D views
         * agree about which way is down; glTF is Y-up; a model that skipped this would hang upside
         * down from the grid it is supposed to stand on.
         */
        StudioVector3 mirrorY(const StudioVector3& vector)
        {
            return StudioVector3{vector.x, -vector.y, vector.z};
        }

        /** @brief Reads @p count floats per element from @p accessor into @p out. */
        template <std::size_t kComponents>
        bool readAccessor(const cgltf_accessor* accessor, std::vector<float>& out)
        {
            if (accessor == nullptr) { return false; }

            out.assign(accessor->count * kComponents, 0.0f);
            // One that says only where it differs from another, or from nothing: forms are often written so.
            if (accessor->is_sparse != 0)
            {
                return cgltf_num_components(accessor->type) == kComponents && cgltf_accessor_unpack_floats(accessor, out.data(), out.size()) == out.size();
            }
            for (cgltf_size element = 0; element < accessor->count; ++element)
            {
                if (cgltf_accessor_read_float(accessor, element, out.data() + element * kComponents,
                                              kComponents)
                    == 0)
                {
                    return false;
                }
            }
            return true;
        }

        /**
         * @brief Returns @p primitive's indices as a triangle list, or nothing when it is not one.
         *
         * Strips and fans are converted rather than refused: they are the same triangles in a
         * denser encoding, the conversion is four lines, and a model that used them would
         * otherwise arrive with holes in it. Lines and points are refused, because there is no
         * triangle in them to draw and inventing one would be worse than saying so.
         */
        std::optional<std::vector<std::uint32_t>> readTriangleIndices(const cgltf_primitive& primitive,
                                                                      std::size_t vertexCount)
        {
            // An index-free primitive draws its vertices in order, which glTF permits.
            std::vector<std::uint32_t> source;
            if (primitive.indices != nullptr)
            {
                source.reserve(primitive.indices->count);
                for (cgltf_size i = 0; i < primitive.indices->count; ++i)
                {
                    const cgltf_size index = cgltf_accessor_read_index(primitive.indices, i);
                    if (index >= vertexCount) { return std::nullopt; }
                    source.push_back(static_cast<std::uint32_t>(index));
                }
            }
            else
            {
                source.resize(vertexCount);
                for (std::size_t i = 0; i < vertexCount; ++i)
                {
                    source[i] = static_cast<std::uint32_t>(i);
                }
            }

            std::vector<std::uint32_t> triangles;
            switch (primitive.type)
            {
                case cgltf_primitive_type_triangles:
                    if (source.size() % 3 != 0) { return std::nullopt; }
                    return source;

                case cgltf_primitive_type_triangle_strip:
                    if (source.size() < 3) { return std::vector<std::uint32_t>{}; }
                    for (std::size_t i = 0; i + 2 < source.size(); ++i)
                    {
                        // Every other triangle in a strip is wound the other way, and the encoding
                        // relies on the consumer swapping it back. Emitting them all in source
                        // order would produce a mesh that is inside-out in alternating stripes.
                        if (i % 2 == 0)
                        {
                            triangles.insert(triangles.end(), {source[i], source[i + 1], source[i + 2]});
                        }
                        else
                        {
                            triangles.insert(triangles.end(), {source[i + 1], source[i], source[i + 2]});
                        }
                    }
                    return triangles;

                case cgltf_primitive_type_triangle_fan:
                    if (source.size() < 3) { return std::vector<std::uint32_t>{}; }
                    for (std::size_t i = 1; i + 1 < source.size(); ++i)
                    {
                        triangles.insert(triangles.end(), {source[0], source[i], source[i + 1]});
                    }
                    return triangles;

                default:
                    return std::nullopt;
            }
        }

        /**
         * @brief Fills in flat per-face normals for a part whose glTF carried none.
         *
         * Computed after the mirror and the winding fix rather than before, which makes them right
         * by construction: the face normal of the final triangle is, by definition, the normal
         * that agrees with the final winding. Vertices are duplicated per face first, because a
         * shared vertex cannot carry two different flat normals -- a cube with eight vertices
         * would otherwise get one averaged normal per corner and light like a sphere.
         */
        void computeFlatNormals(MeshPart& part)
        {
            std::vector<MeshVertex> expanded;
            expanded.reserve(part.indices.size());
            std::vector<std::uint32_t> indices;
            indices.reserve(part.indices.size());

            for (std::size_t triangle = 0; triangle + 2 < part.indices.size(); triangle += 3)
            {
                const MeshVertex& v0 = part.vertices[part.indices[triangle]];
                const MeshVertex& v1 = part.vertices[part.indices[triangle + 1]];
                const MeshVertex& v2 = part.vertices[part.indices[triangle + 2]];

                StudioVector3 normal = cross(subtract(v1.position, v0.position),
                                             subtract(v2.position, v0.position));
                // A degenerate triangle has no normal to compute. `MeshVertex`'s default is used
                // rather than a zero, for the reason recorded on that field: zero lights as black
                // and reads as a renderer bug.
                normal = dot(normal, normal) > 0.0f ? normalize(normal) : StudioVector3{0.0f, 0.0f, 1.0f};

                for (const MeshVertex* source : {&v0, &v1, &v2})
                {
                    MeshVertex vertex = *source;
                    vertex.normal = normal;
                    indices.push_back(static_cast<std::uint32_t>(expanded.size()));
                    expanded.push_back(vertex);
                }
            }

            part.vertices = std::move(expanded);
            part.indices = std::move(indices);
        }

        /** @brief What a percent-encoded URI says. */
        std::string decodedUri(const char* uri)
        {
            std::string decoded{uri};
            cgltf_decode_uri(decoded.data());
            decoded.resize(std::strlen(decoded.c_str()));
            return decoded;
        }
        bool isData(const char* uri) { return std::string_view{uri}.starts_with("data:"); }

        /** @brief The file of @p view's image, `#` and its index when it lies inside the model's, or empty when there is none. */
        std::string texturePath(const cgltf_data& data, const cgltf_texture_view& view)
        {
            if (view.texture == nullptr || view.texture->image == nullptr) { return {}; }
            const cgltf_image& image = *view.texture->image;
            if (image.uri != nullptr && !isData(image.uri)) { return decodedUri(image.uri); }
            return image.uri != nullptr || image.buffer_view != nullptr ? "#" + std::to_string(cgltf_image_index(&data, &image)) : std::string{};
        }

        /** @brief The bytes of a picture inside the model's file; empty when it is outside, or damaged. */
        std::vector<unsigned char> embeddedBytes(const cgltf_options& options, const cgltf_image& image)
        {
            if (image.buffer_view != nullptr)
            {
                const std::uint8_t* bytes = cgltf_buffer_view_data(image.buffer_view);
                return bytes != nullptr ? std::vector<unsigned char>(bytes, bytes + image.buffer_view->size) : std::vector<unsigned char>{};
            }
            if (image.uri == nullptr || !isData(image.uri)) { return {}; }
            std::string_view text{image.uri};
            const std::size_t comma = text.find(',');
            if (comma == std::string_view::npos || !text.substr(0, comma).ends_with(";base64")) { return {}; }
            text.remove_prefix(comma + 1);
            while (text.ends_with('=')) { text.remove_suffix(1); }
            const std::size_t size = text.size() * 3 / 4;
            void* decoded = nullptr;
            if (size == 0 || cgltf_load_buffer_base64(&options, size, text.data(), &decoded) != cgltf_result_success) { return {}; }
            const auto* bytes = static_cast<const unsigned char*>(decoded);
            std::vector<unsigned char> made(bytes, bytes + size);
            std::free(decoded);
            return made;
        }

        /**
         * @brief Converts one glTF material into both descriptions of itself.
         *
         * Both, because which one gets drawn is not this function's decision: ED-402 draws through
         * CNA's `PbrEffect` where the build has one and falls back to `BasicEffect` where it does
         * not, so the metallic-roughness fields and the Blinn-Phong ones are filled in together.
         * The Blinn-Phong pair is *derived* from the PBR pair right here, which is what stops the
         * two from ever describing different materials.
         */
        MeshMaterial convertMaterial(const cgltf_data& data, const cgltf_material& source,
                                     std::vector<ModelImportWarning>& warnings)
        {
            const auto textureUri = [&data](const cgltf_texture_view& view) { return texturePath(data, view); };
            MeshMaterial material;
            material.name = source.name != nullptr ? source.name : std::string{};

            if (source.has_pbr_metallic_roughness != 0)
            {
                const cgltf_pbr_metallic_roughness& pbr = source.pbr_metallic_roughness;
                material.diffuseColor = StudioVector3{pbr.base_color_factor[0],
                                                      pbr.base_color_factor[1],
                                                      pbr.base_color_factor[2]};
                material.alpha = pbr.base_color_factor[3];

                // A metal reflects its own base colour and a dielectric reflects white. That is the
                // one line of metallic-roughness that survives the trip to Blinn-Phong meaning what
                // it meant, so it is the one that is carried across.
                const float metallic = pbr.metallic_factor;
                material.metallic = std::clamp(metallic, 0.0f, 1.0f);
                material.specularColor = StudioVector3{
                    metallic * material.diffuseColor.x + (1.0f - metallic) * 0.04f,
                    metallic * material.diffuseColor.y + (1.0f - metallic) * 0.04f,
                    metallic * material.diffuseColor.z + (1.0f - metallic) * 0.04f};

                // Roughness 0 is a mirror and roughness 1 is matte; a Blinn-Phong exponent runs the
                // other way and over a much larger range. The mapping is the conventional one and
                // is an approximation, not a conversion -- there is no exact answer here to get
                // wrong, which is exactly why it is written down.
                const float roughness = std::clamp(pbr.roughness_factor, 0.03f, 1.0f);
                material.specularPower = std::clamp(2.0f / (roughness * roughness) - 2.0f, 1.0f, 1024.0f);

                // The *unclamped* roughness, unlike the exponent above. The clamp exists because
                // roughness 0 sends that division to infinity; a PBR renderer wants the number the
                // file actually says, and 0 is a legitimate one there.
                material.roughness = std::clamp(pbr.roughness_factor, 0.0f, 1.0f);

                material.diffuseTexturePath = textureUri(pbr.base_color_texture);
                material.metallicRoughnessTexturePath = textureUri(pbr.metallic_roughness_texture);
            }

            if (source.has_specular != 0) { material.specularFactor = std::clamp(source.specular.specular_factor, 0.0f, 1.0f); }

            // How the file says its alpha is meant to be read (`plan.md` STUDIO-19004). Dropped
            // until now, which made every imported glass, leaf and decal draw solid -- and the
            // base-colour *factor* was carried, so the material said 0.4 alpha and looked 1.0,
            // with nothing on screen or in the inspector to explain the difference.
            switch (source.alpha_mode)
            {
                case cgltf_alpha_mode_mask:  material.alphaMode = MeshAlphaMode::Mask;  break;
                case cgltf_alpha_mode_blend: material.alphaMode = MeshAlphaMode::Blend; break;
                default:                     material.alphaMode = MeshAlphaMode::Opaque; break;
            }
            material.alphaCutoff = std::clamp(source.alpha_cutoff, 0.0f, 1.0f);
            material.doubleSided = source.double_sided != 0;

            material.emissiveColor = StudioVector3{source.emissive_factor[0],
                                                   source.emissive_factor[1],
                                                   source.emissive_factor[2]};
            material.normalTexturePath = textureUri(source.normal_texture);
            material.emissiveTexturePath = textureUri(source.emissive_texture);

            // glTF lets the occlusion map be its own image, and `PbrEffect` takes one. Where it is
            // the *same* image as the metallic-roughness map -- the packed ORM layout, which is
            // what nearly every exporter writes -- there is nothing to report, because the caller
            // already has that texture. Where it is a different file, say so rather than apply
            // half a material and leave the model looking subtly flat with no explanation.
            const std::string occlusionUri = textureUri(source.occlusion_texture);
            if (!occlusionUri.empty() && occlusionUri != material.metallicRoughnessTexturePath)
            {
                warnings.push_back(ModelImportWarning{
                    material.name.empty() ? occlusionUri : material.name,
                    "the occlusion map is a separate image from the metallic-roughness map, and "
                    "only the packed occlusion-roughness-metallic form is carried"});
            }

            return material;
        }

        /** @brief The state one `loadModel` call threads through the node walk. */
        struct Loader
        {
            const cgltf_data* data = nullptr;
            ModelImportSettings settings;
            ModelImportResult result;

            /** @brief Guards against a glTF whose node graph contains a cycle. */
            std::unordered_set<const cgltf_node*> visited;

            /** @brief By cgltf's index, the index in `MeshData::nodes`. Empty when nothing moves. */
            std::vector<int> nodeOf;
            /** @brief In the pose the file was saved in. */
            std::vector<StudioMatrix> restPlaces;

            void readSkeleton();
            void readClips();
            /** @brief Reads what the vertices follow. @return Whether the part has a skin now. */
            bool readSkin(const cgltf_node& node, const cgltf_primitive& primitive, std::size_t vertexCount, MeshPart& part);

            void addWarning(std::string subject, std::string reason)
            {
                // Bounded, because a file with a thousand broken primitives should produce a
                // report a person will read rather than one they will scroll past.
                constexpr std::size_t kMaximumWarnings = 32;
                if (result.warnings.size() >= kMaximumWarnings) { return; }
                result.warnings.push_back(ModelImportWarning{std::move(subject), std::move(reason)});
            }

            void addNode(const cgltf_node& node);
            void addPrimitive(const cgltf_node& node, const cgltf_primitive& primitive, const std::string& name,
                              const StudioMatrix& world);
        };

        void Loader::readSkeleton()
        {
            MeshData& mesh = result.mesh;
            mesh.scale = settings.scaleFactor;
            const bool shapes = std::ranges::any_of(std::span{data->meshes, data->meshes_count}, [](const cgltf_mesh& one) { return one.primitives_count > 0 && one.primitives[0].targets_count > 0; });
            if (data->skins_count == 0 && data->animations_count == 0 && !shapes) { return; }
            nodeOf.assign(data->nodes_count, -1);
            const auto add = [&](const auto& self, const cgltf_node& node, int parent) -> void {
                int& index = nodeOf[cgltf_node_index(data, &node)];
                if (index >= 0) { return; }
                index = static_cast<int>(mesh.nodes.size());
                const int own = index;
                ModelNode made;
                made.name = node.name != nullptr ? node.name : "node" + std::to_string(cgltf_node_index(data, &node));
                made.parent = parent;
                if (node.has_matrix != 0) { decompose(toStudioMatrix(node.matrix), made); }
                else
                {
                    made.translation = {node.translation[0], node.translation[1], node.translation[2]};
                    made.rotation = {node.rotation[0], node.rotation[1], node.rotation[2], node.rotation[3]};
                    made.scale = {node.scale[0], node.scale[1], node.scale[2]};
                }
                if (node.mesh != nullptr && node.mesh->primitives_count > 0)
                {
                    const std::size_t count = node.mesh->primitives[0].targets_count;
                    const std::span<const cgltf_float> given = node.weights_count == count && node.weights != nullptr ? std::span{node.weights, count}
                                                             : node.mesh->weights_count == count && node.mesh->weights != nullptr ? std::span{node.mesh->weights, count} : std::span<const cgltf_float>{};
                    for (std::size_t i = 0; i < count; ++i)
                    {
                        const char* called = i < node.mesh->target_names_count ? node.mesh->target_names[i] : nullptr;
                        made.shapes.push_back(called != nullptr && called[0] != '\0' ? called : "Shape " + std::to_string(i + 1));
                        made.weights.push_back(i < given.size() && std::isfinite(given[i]) ? given[i] : 0.0f);
                    }
                }
                mesh.nodes.push_back(std::move(made));
                for (cgltf_size i = 0; i < node.children_count; ++i) { self(self, *node.children[i], own); }
            };
            for (cgltf_size i = 0; i < data->nodes_count; ++i) { if (data->nodes[i].parent == nullptr) { add(add, data->nodes[i], -1); } }
            restPlaces = ModelPose{mesh}.places(mesh);

            for (cgltf_size i = 0; i < data->skins_count; ++i)
            {
                const cgltf_skin& source = data->skins[i];
                ModelSkin skin;
                skin.inverseBind.resize(source.joints_count);
                for (cgltf_size joint = 0; joint < source.joints_count; ++joint)
                {
                    // A node in a ring has no parentless ancestor and was not reached; validation leaves none of those.
                    skin.joints.push_back(std::max(nodeOf[cgltf_node_index(data, source.joints[joint])], 0));
                    cgltf_float values[16];
                    if (source.inverse_bind_matrices != nullptr && cgltf_accessor_read_float(source.inverse_bind_matrices, joint, values, 16) != 0)
                    {
                        skin.inverseBind[joint] = toStudioMatrix(values);
                    }
                }
                mesh.skins.push_back(std::move(skin));
            }
        }

        void Loader::readClips()
        {
            for (cgltf_size i = 0; i < data->animations_count; ++i)
            {
                const cgltf_animation& source = data->animations[i];
                ModelClip clip;
                clip.name = source.name != nullptr && source.name[0] != '\0' ? source.name : "Animation " + std::to_string(i + 1);
                for (cgltf_size c = 0; c < source.channels_count; ++c)
                {
                    const cgltf_animation_channel& channel = source.channels[c];
                    if (channel.target_node == nullptr || channel.sampler == nullptr || channel.target_path == cgltf_animation_path_type_invalid) { continue; }
                    ModelTrack track;
                    track.node = nodeOf[cgltf_node_index(data, channel.target_node)];
                    track.path = channel.target_path == cgltf_animation_path_type_rotation ? ModelTrack::Path::Rotation
                               : channel.target_path == cgltf_animation_path_type_scale    ? ModelTrack::Path::Scale
                               : channel.target_path == cgltf_animation_path_type_weights  ? ModelTrack::Path::Shapes
                                                                                            : ModelTrack::Path::Translation;
                    track.between = channel.sampler->interpolation == cgltf_interpolation_type_step           ? ModelTrack::Between::Step
                                  : channel.sampler->interpolation == cgltf_interpolation_type_cubic_spline ? ModelTrack::Between::Cubic
                                                                                                             : ModelTrack::Between::Linear;
                    const std::size_t width = track.path == ModelTrack::Path::Rotation ? 4
                                            : track.path != ModelTrack::Path::Shapes   ? 3
                                            : track.node < 0                           ? 0
                                                                                       : result.mesh.nodes[static_cast<std::size_t>(track.node)].weights.size();
                    const bool read = readAccessor<1>(channel.sampler->input, track.times)
                                      && (track.path == ModelTrack::Path::Shapes ? readAccessor<1>(channel.sampler->output, track.values)
                                          : width == 4 ? readAccessor<4>(channel.sampler->output, track.values) : readAccessor<3>(channel.sampler->output, track.values));
                    const std::size_t wanted = track.times.size() * width * (track.between == ModelTrack::Between::Cubic ? 3 : 1);
                    if (!read || track.node < 0 || width == 0 || track.times.empty() || track.values.size() < wanted || !std::ranges::is_sorted(track.times))
                    {
                        addWarning(clip.name, "one of its animated properties could not be read");
                        continue;
                    }
                    clip.duration = std::max(clip.duration, track.times.back());
                    clip.tracks.push_back(std::move(track));
                }
                result.mesh.clips.push_back(std::move(clip));
            }
        }

        bool Loader::readSkin(const cgltf_node& node, const cgltf_primitive& primitive, std::size_t vertexCount, MeshPart& part)
        {
            if (node.skin == nullptr) { return false; }
            const cgltf_accessor* joints = nullptr;
            const cgltf_accessor* weights = nullptr;
            for (cgltf_size i = 0; i < primitive.attributes_count; ++i)
            {
                const cgltf_attribute& attribute = primitive.attributes[i];
                if (attribute.type == cgltf_attribute_type_joints && attribute.index == 0) { joints = attribute.data; }
                if (attribute.type == cgltf_attribute_type_weights && attribute.index == 0) { weights = attribute.data; }
                if (attribute.type == cgltf_attribute_type_joints && attribute.index == 1) { addWarning(part.name, "its vertices follow more than four joints; the first four are used"); }
            }
            const auto skin = static_cast<std::size_t>(cgltf_skin_index(data, node.skin));
            const std::size_t count = result.mesh.skins[skin].joints.size();
            std::vector<float> weightData;
            if (joints == nullptr || weights == nullptr || joints->count != vertexCount || weights->count != vertexCount || count == 0 || !readAccessor<4>(weights, weightData))
            {
                addWarning(part.name, "it has a skeleton, but not which joints its vertices follow");
                return false;
            }
            part.influences.resize(vertexCount);
            for (std::size_t i = 0; i < vertexCount; ++i)
            {
                cgltf_uint indices[4]{};
                (void)cgltf_accessor_read_uint(joints, i, indices, 4);
                MeshInfluence& influence = part.influences[i];
                float sum = 0.0f;
                for (std::size_t k = 0; k < 4; ++k)
                {
                    const bool usable = indices[k] < count && std::isfinite(weightData[i * 4 + k]) && weightData[i * 4 + k] > 0.0f;
                    influence.joints[k] = usable ? static_cast<std::uint16_t>(indices[k]) : std::uint16_t{0};
                    influence.weights[k] = usable ? weightData[i * 4 + k] : 0.0f;
                    sum += influence.weights[k];
                }
                if (sum <= 0.0f) { influence = {}; continue; }
                for (float& weight : influence.weights) { weight /= sum; }
            }
            part.skin = static_cast<int>(skin);
            return true;
        }

        void Loader::addPrimitive(const cgltf_node& node, const cgltf_primitive& primitive, const std::string& name,
                                  const StudioMatrix& nodeWorld)
        {
            const cgltf_accessor* positions = nullptr;
            const cgltf_accessor* normals = nullptr;
            const cgltf_accessor* texCoords = nullptr;

            for (cgltf_size i = 0; i < primitive.attributes_count; ++i)
            {
                const cgltf_attribute& attribute = primitive.attributes[i];
                switch (attribute.type)
                {
                    case cgltf_attribute_type_position: positions = attribute.data; break;
                    case cgltf_attribute_type_normal: normals = attribute.data; break;
                    // TEXCOORD_0 only. A second UV set has nothing in `MeshVertex` to go into and
                    // nothing in `BasicEffect` to sample with, so taking it would be storing data
                    // no one can use.
                    case cgltf_attribute_type_texcoord:
                        if (attribute.index == 0) { texCoords = attribute.data; }
                        break;
                    default: break;
                }
            }

            if (positions == nullptr)
            {
                ++result.skippedPrimitives;
                addWarning(name, "the primitive declares no POSITION attribute, so it has no geometry");
                return;
            }

            std::vector<float> positionData;
            if (!readAccessor<3>(positions, positionData))
            {
                ++result.skippedPrimitives;
                addWarning(name, "its vertex positions could not be read; a buffer may be missing");
                return;
            }
            const std::size_t vertexCount = positions->count;

            std::vector<float> normalData;
            // The setting comes first, so that `Calculate` does not merely fall back to flat
            // normals when the file happens to carry none: it is chosen precisely for the file
            // whose normals are there and wrong.
            const bool hasNormals = settings.normals == ModelNormals::Import && normals != nullptr
                                    && normals->count == positions->count
                                    && readAccessor<3>(normals, normalData);

            std::vector<float> texCoordData;
            const bool hasTexCoords = texCoords != nullptr && texCoords->count == positions->count
                                      && readAccessor<2>(texCoords, texCoordData);

            // What each form adds, three numbers for each vertex, and how much of it there is at rest.
            struct Form { std::vector<float> positions, normals; float weight = 0.0f; };
            std::vector<Form> forms;
            const int own = nodeOf.empty() ? -1 : nodeOf[cgltf_node_index(data, &node)];
            for (cgltf_size t = 0; own >= 0 && t < primitive.targets_count; ++t)
            {
                Form form;
                bool usable = true;
                for (cgltf_size i = 0; i < primitive.targets[t].attributes_count; ++i)
                {
                    const cgltf_attribute& attribute = primitive.targets[t].attributes[i];
                    const bool place = attribute.type == cgltf_attribute_type_position;
                    if (!place && (attribute.type != cgltf_attribute_type_normal || !hasNormals)) { continue; }
                    usable = usable && attribute.data->count == vertexCount && readAccessor<3>(attribute.data, place ? form.positions : form.normals);
                }
                if (!usable)
                {
                    addWarning(name, "one of its shapes (morph targets) could not be read");
                    form = {};
                }
                const std::vector<float>& weights = result.mesh.nodes[static_cast<std::size_t>(own)].weights;
                form.weight = t < weights.size() ? weights[t] : 0.0f;
                for (std::size_t i = 0; i < form.positions.size(); ++i) { positionData[i] += form.positions[i] * form.weight; }
                for (std::size_t i = 0; i < form.normals.size(); ++i) { normalData[i] += form.normals[i] * form.weight; }
                forms.push_back(std::move(form));
            }

            const std::optional<std::vector<std::uint32_t>> indices =
                readTriangleIndices(primitive, vertexCount);
            if (!indices)
            {
                ++result.skippedPrimitives;
                addWarning(name, "it is drawn as lines or points rather than triangles, which this "
                                 "Studio has nothing to draw it with");
                return;
            }
            if (indices->empty()) { return; }

            MeshPart part;
            part.name = name;
            part.node = own;
            const bool skinned = readSkin(node, primitive, vertexCount, part);
            std::vector<StudioMatrix> palette;
            // A skin places its vertices by its joints alone; what the mesh hangs on does not count.
            StudioMatrix world = nodeWorld;
            if (skinned)
            {
                palette = skinPalette(result.mesh.skins[static_cast<std::size_t>(part.skin)], restPlaces);
                world = palette[part.influences.front().joints[0]];
            }

            // Normals do not transform by the matrix that moves positions. Under non-uniform scale
            // the inverse transpose is what keeps them perpendicular to the surface; a node scaled
            // to nothing on some axis has no such matrix, and the file's normals are used unchanged
            // rather than dropped -- a flattened model with its original normals is a better
            // failure than one lit as if it had none.
            const std::optional<StudioMatrix> normalMatrix = inverseTranspose(world);

            part.materialIndex = -1;
            if (settings.importMaterials && primitive.material != nullptr)
            {
                part.materialIndex =
                    static_cast<int>(cgltf_material_index(data, primitive.material));
            }

            part.vertices.resize(vertexCount);
            for (std::size_t i = 0; i < vertexCount; ++i)
            {
                MeshVertex& vertex = part.vertices[i];

                const StudioVector3 local{positionData[i * 3], positionData[i * 3 + 1],
                                          positionData[i * 3 + 2]};
                StudioVector3 placed = transformPosition(world, local);
                if (skinned)
                {
                    placed = {};
                    for (std::size_t k = 0; k < 4; ++k)
                    {
                        const float weight = part.influences[i].weights[k];
                        if (weight > 0.0f) { placed = add(placed, scale(transformPosition(palette[part.influences[i].joints[k]], local), weight)); }
                    }
                }
                vertex.position = scale(mirrorY(placed), settings.scaleFactor);

                if (hasNormals)
                {
                    const StudioVector3 sourceNormal{normalData[i * 3], normalData[i * 3 + 1],
                                                     normalData[i * 3 + 2]};
                    StudioVector3 transformed =
                        normalMatrix ? transformDirection(*normalMatrix, sourceNormal) : sourceNormal;
                    if (skinned)
                    {
                        transformed = {};
                        for (std::size_t k = 0; k < 4; ++k)
                        {
                            const float weight = part.influences[i].weights[k];
                            if (weight > 0.0f) { transformed = add(transformed, scale(transformDirection(palette[part.influences[i].joints[k]], sourceNormal), weight)); }
                        }
                    }
                    const StudioVector3 mirrored = mirrorY(transformed);
                    vertex.normal = dot(mirrored, mirrored) > 0.0f ? normalize(mirrored)
                                                                   : StudioVector3{0.0f, 0.0f, 1.0f};
                }

                if (hasTexCoords)
                {
                    // No V flip. glTF puts its texture origin at the top left, and so do XNA and
                    // every backend CNA has; the one convention in this file that already agrees.
                    vertex.texCoord = StudioVector2{texCoordData[i * 2], texCoordData[i * 2 + 1]};
                }
            }

            part.indices = *indices;

            // Mirroring one axis reverses the handedness of every triangle in the file, so a
            // winding that was counter-clockwise-from-outside is now clockwise and the model is
            // inside-out under backface culling. A node that was *already* mirrored -- a negative
            // scale on one axis, which authoring tools produce routinely -- has flipped once
            // already, and the two flips cancel. So the test is on the sign of the total
            // transform, not on the mirror alone.
            const bool turnedOver = determinant3x3(world) * -1.0f < 0.0f;
            if (turnedOver)
            {
                for (std::size_t triangle = 0; triangle + 2 < part.indices.size(); triangle += 3)
                {
                    std::swap(part.indices[triangle + 1], part.indices[triangle + 2]);
                }
            }

            const std::vector<std::uint32_t> before = part.indices;
            if (!hasNormals) { computeFlatNormals(part); }
            part.flat = !hasNormals;
            const auto original = [&](std::size_t i) { return hasNormals ? i : static_cast<std::size_t>(before[i]); };
            for (const Form& form : forms)
            {
                const auto of = [&](const std::vector<float>& all, std::size_t i) { const std::size_t from = original(i) * 3; return StudioVector3{all[from], all[from + 1], all[from + 2]}; };
                MeshShape shape;
                for (std::size_t i = 0; !form.positions.empty() && i < part.vertices.size(); ++i)
                {
                    const StudioVector3 added = of(form.positions, i);
                    shape.positions.push_back(skinned ? added : scale(mirrorY(transformDirection(world, added)), settings.scaleFactor));
                }
                for (std::size_t i = 0; !form.normals.empty() && i < part.vertices.size(); ++i)
                {
                    const StudioVector3 added = of(form.normals, i);
                    if (skinned || !normalMatrix) { shape.normals.push_back(skinned ? added : mirrorY(added)); continue; }
                    // As much as the normal it is added to was made shorter or longer.
                    const float size = length(transformDirection(*normalMatrix, of(normalData, i)));
                    shape.normals.push_back(size > 0.0f ? scale(mirrorY(transformDirection(*normalMatrix, added)), 1.0f / size) : StudioVector3{});
                }
                part.shapes.push_back(std::move(shape));
                part.shapeWeights.push_back(form.weight);
            }
            if (skinned)
            {
                part.bound = part.vertices;
                const auto at = [&](std::size_t i) { const std::size_t from = original(i) * 3; return StudioVector3{positionData[from], positionData[from + 1], positionData[from + 2]}; };
                std::vector<MeshInfluence> influences;
                for (std::size_t i = 0; i < part.bound.size(); ++i)
                {
                    MeshVertex& vertex = part.bound[i];
                    vertex.position = at(i);
                    influences.push_back(part.influences[original(i)]);
                    StudioVector3 normal;
                    if (hasNormals) { normal = {normalData[i * 3], normalData[i * 3 + 1], normalData[i * 3 + 2]}; }
                    else
                    {
                        const std::size_t corner = i / 3 * 3;
                        normal = cross(subtract(at(corner + 1), at(corner)), subtract(at(corner + 2), at(corner)));
                        if (turnedOver) { normal = scale(normal, -1.0f); }
                    }
                    vertex.normal = dot(normal, normal) > 0.0f ? normalize(normal) : StudioVector3{0.0f, 0.0f, 1.0f};
                }
                part.influences = std::move(influences);
            }

            result.mesh.parts.push_back(std::move(part));
        }

        void Loader::addNode(const cgltf_node& node)
        {
            // glTF's node graph is meant to be a tree, and a file whose parent pointers form a
            // cycle would send `cgltf_node_transform_world` and this walk round it forever.
            // Validation catches most such files; this catches the rest, cheaply.
            if (!visited.insert(&node).second) { return; }

            if (node.mesh != nullptr)
            {
                cgltf_float worldValues[16];
                cgltf_node_transform_world(&node, worldValues);
                const StudioMatrix world = toStudioMatrix(worldValues);

                const std::string meshName = node.mesh->name != nullptr ? node.mesh->name
                                             : node.name != nullptr     ? node.name
                                                                        : std::string{"mesh"};

                for (cgltf_size i = 0; i < node.mesh->primitives_count; ++i)
                {
                    // Suffixed only when there is more than one, so the common case -- a mesh with
                    // a single primitive -- keeps the name the author gave it.
                    const std::string partName =
                        node.mesh->primitives_count > 1
                            ? meshName + "." + std::to_string(static_cast<unsigned long long>(i))
                            : meshName;
                    addPrimitive(node, node.mesh->primitives[i], partName, world);
                }
            }

            for (cgltf_size i = 0; i < node.children_count; ++i)
            {
                if (node.children[i] != nullptr) { addNode(*node.children[i]); }
            }
        }
    }

    std::vector<std::string> modelFiles(const std::string& absolutePath)
    {
        std::vector<std::string> files;
        cgltf_options options{};
        GltfHandle handle;
        if (cgltf_parse_file(&options, absolutePath.c_str(), &handle.data) != cgltf_result_success) { return files; }
        const auto note = [&files](const char* uri) {
            if (uri == nullptr || isData(uri)) { return; }
            if (std::string file = decodedUri(uri); std::ranges::find(files, file) == files.end()) { files.push_back(std::move(file)); }
        };
        for (cgltf_size i = 0; i < handle.data->buffers_count; ++i) { note(handle.data->buffers[i].uri); }
        for (cgltf_size i = 0; i < handle.data->images_count; ++i) { note(handle.data->images[i].uri); }
        return files;
    }

    ModelImportResult loadModel(const std::string& absolutePath, const ModelImportSettings& settings)
    {
        ModelImportResult failure;
        // Bounds that mean "empty" rather than "a point at the origin", matching what
        // `recomputeMeshBounds` produces for a model with no vertices.
        recomputeMeshBounds(failure.mesh);

        cgltf_options options{};
        GltfHandle handle;

        if (cgltf_parse_file(&options, absolutePath.c_str(), &handle.data) != cgltf_result_success)
        {
            failure.warnings.push_back(
                ModelImportWarning{absolutePath, "the file could not be read as glTF or GLB"});
            return failure;
        }

        // Separate from the parse, and separately fatal: a `.gltf` whose `.bin` is missing parses
        // perfectly and has no vertices in it. Reporting that as a successful import of an empty
        // model is exactly the silent loss this importer is written to avoid.
        if (cgltf_load_buffers(&options, handle.data, absolutePath.c_str()) != cgltf_result_success)
        {
            failure.warnings.push_back(ModelImportWarning{
                absolutePath, "its buffers could not be loaded; a .bin file beside it may be missing"});
            return failure;
        }

        if (cgltf_validate(handle.data) != cgltf_result_success)
        {
            failure.warnings.push_back(
                ModelImportWarning{absolutePath, "the file is glTF but does not satisfy the spec"});
            return failure;
        }

        Loader loader;
        loader.data = handle.data;
        loader.settings = settings;
        loader.readSkeleton();
        loader.readClips();

        // The file's own default scene, when it names one. A glTF may carry several scenes and a
        // default; walking every node instead would import a variant set as though it were one
        // model, with every variant occupying the same space.
        if (handle.data->scene != nullptr)
        {
            for (cgltf_size i = 0; i < handle.data->scene->nodes_count; ++i)
            {
                loader.addNode(*handle.data->scene->nodes[i]);
            }
        }
        else if (handle.data->scenes_count > 0)
        {
            for (cgltf_size i = 0; i < handle.data->scenes[0].nodes_count; ++i)
            {
                loader.addNode(*handle.data->scenes[0].nodes[i]);
            }
        }
        else
        {
            // No scene at all is legal glTF -- the file is then a library of meshes rather than an
            // arrangement of them. Every node is the only available reading of it.
            for (cgltf_size i = 0; i < handle.data->nodes_count; ++i)
            {
                loader.addNode(handle.data->nodes[i]);
            }
        }

        if (settings.importMaterials)
        {
            for (cgltf_size i = 0; i < handle.data->images_count; ++i)
            {
                const cgltf_image& image = handle.data->images[i];
                loader.result.mesh.images.push_back({image.name != nullptr ? image.name : "image " + std::to_string(i), embeddedBytes(options, image)});
            }
            loader.result.mesh.materials.reserve(handle.data->materials_count);
            for (cgltf_size i = 0; i < handle.data->materials_count; ++i)
            {
                loader.result.mesh.materials.push_back(
                    convertMaterial(*handle.data, handle.data->materials[i], loader.result.warnings));
            }
        }

        loader.result.animationCount = static_cast<std::size_t>(handle.data->animations_count);

        if (loader.result.skippedPrimitives > 0)
        {
            loader.addWarning(absolutePath,
                              std::to_string(loader.result.skippedPrimitives)
                                  + " primitive(s) were left out of this model");
        }

        recomputeMeshBounds(loader.result.mesh);
        loader.result.succeeded = true;
        return loader.result;
    }

    std::optional<ModelDescription> readModelDescription(const std::string& absolutePath,
                                                         const ModelImportSettings& settings,
                                                         std::string* outProblem)
    {
        const ModelImportResult imported = loadModel(absolutePath, settings);
        if (!imported.succeeded)
        {
            // The loader already says why, in words aimed at the person who exported the file --
            // "a .bin file beside it may be missing" rather than "cgltf_load_buffers returned 3".
            // Carrying the first one out is what turns a silent nothing into something a user can
            // act on (`plan.md` STUDIO-10013).
            if (outProblem != nullptr && !imported.warnings.empty())
            {
                *outProblem = imported.warnings.front().reason;
            }
            return std::nullopt;
        }

        ModelDescription description;
        description.partCount = imported.mesh.parts.size();
        description.vertexCount = imported.mesh.getVertexCount();
        description.triangleCount = imported.mesh.getTriangleCount();
        description.materialCount = imported.mesh.materials.size();
        description.animationCount = imported.animationCount;
        description.skippedPrimitives = imported.skippedPrimitives;
        if (!imported.mesh.isEmpty())
        {
            description.size = subtract(imported.mesh.boundsMax, imported.mesh.boundsMin);
        }
        return description;
    }
}
