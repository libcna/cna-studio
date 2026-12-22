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

namespace CNA::Gameplay
{
    class Physics
    {
    public:
        explicit Physics(World& world);
        ~Physics();
        Physics(const Physics&) = delete;
        Physics& operator=(const Physics&) = delete;

        void step(float seconds);
        /** @brief What touches a body. */
        [[nodiscard]] const World::Touches& touches() const;
        [[nodiscard]] std::optional<RayHit> raycast(const Vector3& from, const Vector3& direction, float maximumDistance, const Entity* ignore);

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

    /** @brief Adds the colliders without bodies that overlap each other. Nothing stops them; they are only told. */
    void findOverlaps(const World& world, World::Touches& into);
}
