// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/PrimitiveMesh.hpp"

#include <array>

namespace CNA::Gameplay
{
    namespace
    {
        using Studio::MeshPart;

        /** @brief A quad whose corners run clockwise seen from the side @p normal points to. */
        void addQuad(MeshPart& part, const std::array<Vector3, 4>& corners, const Vector3& normal)
        {
            static constexpr std::array<Vector2, 4> kUv{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
            const auto first = static_cast<std::uint32_t>(part.vertices.size());
            for (std::size_t i = 0; i < 4; ++i) { part.vertices.push_back({corners[i], normal, kUv[i]}); }
            for (const std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) { part.indices.push_back(first + i); }
        }

        MeshPart box()
        {
            MeshPart part;
            struct Face { Vector3 normal; Vector3 up; };
            static constexpr std::array<Face, 6> kFaces{{{{0, 0, 1}, {0, 1, 0}}, {{0, 0, -1}, {0, 1, 0}},
                                                         {{1, 0, 0}, {0, 1, 0}}, {{-1, 0, 0}, {0, 1, 0}},
                                                         {{0, 1, 0}, {0, 0, -1}}, {{0, -1, 0}, {0, 0, 1}}}};
            for (const Face& face : kFaces)
            {
                const Vector3 right = cross(face.up, face.normal);
                const Vector3 c = face.normal * 0.5f;
                const Vector3 u = face.up * 0.5f;
                const Vector3 r = right * 0.5f;
                addQuad(part, {c + u - r, c + u + r, c - u + r, c - u - r}, face.normal);
            }
            return part;
        }

        MeshPart plane()
        {
            MeshPart part;
            addQuad(part, {{{-0.5f, 0, -0.5f}, {0.5f, 0, -0.5f}, {0.5f, 0, 0.5f}, {-0.5f, 0, 0.5f}}}, {0, 1, 0});
            return part;
        }

        constexpr int kSlices = 32;
        constexpr int kStacks = 16;

        MeshPart sphere()
        {
            MeshPart part;
            for (int stack = 0; stack <= kStacks; ++stack)
            {
                const float v = static_cast<float>(stack) / kStacks;
                const float ring = std::sin(v * kPi);
                for (int slice = 0; slice <= kSlices; ++slice)
                {
                    const float u = static_cast<float>(slice) / kSlices;
                    const float angle = u * 2.0f * kPi;
                    const Vector3 n{std::sin(angle) * ring, std::cos(v * kPi), std::cos(angle) * ring};
                    part.vertices.push_back({n * 0.5f, n, {u, v}});
                }
            }
            for (int stack = 0; stack < kStacks; ++stack)
            {
                for (int slice = 0; slice < kSlices; ++slice)
                {
                    const auto a = static_cast<std::uint32_t>(stack * (kSlices + 1) + slice);
                    const std::uint32_t below = a + kSlices + 1;
                    if (stack > 0) { for (const std::uint32_t i : {a, a + 1, below + 1}) { part.indices.push_back(i); } }
                    if (stack + 1 < kStacks) { for (const std::uint32_t i : {a, below + 1, below}) { part.indices.push_back(i); } }
                }
            }
            return part;
        }

        MeshPart cylinder()
        {
            MeshPart part;
            const auto rim = [](int slice) {
                const float angle = static_cast<float>(slice) / kSlices * 2.0f * kPi;
                return Vector3{std::sin(angle), 0.0f, std::cos(angle)};
            };
            for (int slice = 0; slice <= kSlices; ++slice)
            {
                const Vector3 n = rim(slice);
                const float u = static_cast<float>(slice) / kSlices;
                part.vertices.push_back({n * 0.5f + Vector3{0, 0.5f, 0}, n, {u, 0}});
                part.vertices.push_back({n * 0.5f - Vector3{0, 0.5f, 0}, n, {u, 1}});
            }
            for (std::uint32_t i = 0; i < kSlices * 2; i += 2)
            {
                for (const std::uint32_t at : {i, i + 2, i + 3, i, i + 3, i + 1}) { part.indices.push_back(at); }
            }
            for (const float side : {1.0f, -1.0f})
            {
                const auto center = static_cast<std::uint32_t>(part.vertices.size());
                const Vector3 normal{0, side, 0};
                part.vertices.push_back({normal * 0.5f, normal, {0.5f, 0.5f}});
                for (int slice = 0; slice <= kSlices; ++slice)
                {
                    const Vector3 r = rim(slice);
                    part.vertices.push_back({r * 0.5f + normal * 0.5f, normal, {0.5f + r.x * 0.5f, 0.5f + r.z * side * 0.5f}});
                }
                for (std::uint32_t i = 0; i < kSlices; ++i)
                {
                    const std::uint32_t a = center + 1 + i;
                    if (side > 0) { for (const std::uint32_t at : {center, a + 1, a}) { part.indices.push_back(at); } }
                    else { for (const std::uint32_t at : {center, a, a + 1}) { part.indices.push_back(at); } }
                }
            }
            return part;
        }

        Studio::MeshData finish(MeshPart part)
        {
            Studio::MeshData mesh;
            part.name = "Primitive";
            mesh.parts.push_back(std::move(part));
            Studio::recomputeMeshBounds(mesh);
            return mesh;
        }
    }

    const Studio::MeshData& primitiveMesh(PrimitiveShape shape)
    {
        static const Studio::MeshData kBox = finish(box());
        static const Studio::MeshData kSphere = finish(sphere());
        static const Studio::MeshData kCylinder = finish(cylinder());
        static const Studio::MeshData kPlane = finish(plane());
        switch (shape)
        {
            case PrimitiveShape::Sphere: return kSphere;
            case PrimitiveShape::Cylinder: return kCylinder;
            case PrimitiveShape::Plane: return kPlane;
            case PrimitiveShape::Box: break;
        }
        return kBox;
    }
}
