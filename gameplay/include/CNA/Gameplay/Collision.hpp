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

    /** @brief What a question about the scene is about. As it is, all colliders but the triggers. */
    struct QueryFilter
    {
        const Entity* ignore = nullptr;   ///< Looked through, usually the one that asks.
        std::vector<std::string> layers;  ///< Only what is on one of these; empty for all.
        std::string as;                   ///< Only what collides with this layer; empty for all.
        bool triggers = false;            ///< Triggers too.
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
    [[nodiscard]] std::optional<RayHit> raycast(World& world, const Vector3& from, const Vector3& direction,
                                                float maximumDistance, const QueryFilter& filter);

    /**
     * @brief What reaches into a sphere, or in a flat scene into a circle, in the order it was created.
     *
     * Each once: the one with the `RigidBody`, or with the collider where there is none. As the colliders
     * stood after the last fixed step.
     */
    [[nodiscard]] std::vector<Entity*> overlapSphere(World& world, const Vector3& center, float radius, const QueryFilter& filter = {});
}
