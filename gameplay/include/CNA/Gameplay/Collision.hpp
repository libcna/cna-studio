// SPDX-License-Identifier: MS-PL
#pragma once

/** @file Collision.hpp @brief Asking the scene what is where. What touches is told to `Behaviour::onCollisionEnter`. */

#include "CNA/Gameplay/World.hpp"

#include <optional>

namespace CNA::Gameplay
{
    struct RayHit
    {
        Entity* entity = nullptr;  ///< The one with the `RigidBody`, or with the collider where there is none.
        Vector3 point;
        Vector3 normal;  ///< Away from what was hit.
        float distance = 0.0f;
    };

    /**
     * @brief The first collider that a ray meets, as the colliders stood after the last fixed step.
     *
     * Triggers are passed through, and so is a collider the ray begins in. In a scene whose Y points down
     * the ray stays in the plane of the picture.
     *
     * @param ignore An entity to look through, usually the one that asks.
     */
    [[nodiscard]] std::optional<RayHit> raycast(World& world, const Vector3& from, const Vector3& direction,
                                                float maximumDistance, const Entity* ignore = nullptr);
}
