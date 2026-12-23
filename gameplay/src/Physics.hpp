// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file Physics.hpp
 * @brief A world's bodies in Jolt Physics. Not installed: games see `Components.hpp` and `Collision.hpp`.
 *
 * The transforms stay the authority. Before each step what a behaviour changed is given to Jolt, after it
 * the moving bodies' transforms are written. A world gets one of these with its first `RigidBody` or ray.
 */

#include "CNA/Gameplay/Collision.hpp"
#include "CNA/Studio/Core/MeshData.hpp"

#include <map>

namespace CNA::Gameplay
{
    /** @brief Models as shapes. Made once for each, however many entities show it. */
    class ModelShapes
    {
    public:
        enum class Kind { Triangles, Hull, Silhouette };  ///< The last is a hull seen from the front, for flat worlds.
        struct Shape;

        explicit ModelShapes(bool yUp);
        ~ModelShapes();
        /** @brief Null for a model without triangles. */
        [[nodiscard]] const Shape* get(const Studio::MeshData* model, Kind kind);
        [[nodiscard]] const std::vector<std::pair<Vector3, Vector3>>& outline(const Studio::MeshData* model, Kind kind);

    private:
        bool yUp_;
        std::map<std::pair<const Studio::MeshData*, Kind>, std::unique_ptr<Shape>> shapes_;
    };

    class Physics
    {
    public:
        explicit Physics(World& world);
        ~Physics();
        Physics(const Physics&) = delete;
        Physics& operator=(const Physics&) = delete;

        void step(float seconds);
        /** @brief Puts the bodies back where the last step left them, except those that were put elsewhere since. */
        void settle();
        /** @brief Shows the smooth ones that far on the way through the last step, 0 to 1. */
        void showBetweenSteps(float share);
        /** @brief What touches a body. */
        [[nodiscard]] const World::Touches& touches() const;
        [[nodiscard]] std::optional<RayHit> raycast(const Vector3& from, const Vector3& direction, float maximumDistance, const QueryFilter& filter);
        [[nodiscard]] std::vector<Entity*> overlapSphere(const Vector3& center, float radius, const QueryFilter& filter);

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

    /** @brief Adds the colliders without bodies that overlap each other. Nothing stops them; they are only told. */
    void findOverlaps(World& world, World::Touches& into);
}
