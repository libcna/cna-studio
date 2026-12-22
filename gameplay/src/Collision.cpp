// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Collision.hpp"

#include "CNA/Gameplay/Components.hpp"

#include <algorithm>

namespace CNA::Gameplay
{
    std::set<std::pair<Uuid, Uuid>> overlappingEntities(const World& world)
    {
        struct Box { Vector3 min; Vector3 max; Entity* entity; };
        std::vector<Box> boxes;
        world.each<BoxCollider>([&](BoxCollider& collider) {
            const Matrix matrix = Studio::toWorldMatrix(collider.transform().world());
            const Vector3 center = Studio::transformPosition(matrix, collider.center);
            const Vector3 half = collider.size * 0.5f;
            // The extent of a transformed box along each world axis.
            const Vector3 extent{
                std::fabs(matrix.m11) * half.x + std::fabs(matrix.m21) * half.y + std::fabs(matrix.m31) * half.z,
                std::fabs(matrix.m12) * half.x + std::fabs(matrix.m22) * half.y + std::fabs(matrix.m32) * half.z,
                std::fabs(matrix.m13) * half.x + std::fabs(matrix.m23) * half.y + std::fabs(matrix.m33) * half.z};
            boxes.push_back({center - extent, center + extent, &collider.entity()});
        });

        std::ranges::sort(boxes, {}, [](const Box& box) { return box.min.x; });
        std::set<std::pair<Uuid, Uuid>> pairs;
        for (std::size_t i = 0; i < boxes.size(); ++i)
        {
            const Box& a = boxes[i];
            for (std::size_t j = i + 1; j < boxes.size() && boxes[j].min.x < a.max.x; ++j)
            {
                const Box& b = boxes[j];
                if (a.entity == b.entity) { continue; }
                if (a.min.y < b.max.y && b.min.y < a.max.y && a.min.z < b.max.z && b.min.z < a.max.z)
                {
                    pairs.insert(std::minmax(a.entity->id(), b.entity->id()));
                }
            }
        }
        return pairs;
    }
}
