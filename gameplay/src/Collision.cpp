// SPDX-License-Identifier: MS-PL
#include "Physics.hpp"

#include "CNA/Gameplay/Components.hpp"

namespace CNA::Gameplay
{
    std::optional<RayHit> raycast(World& world, const Vector3& from, const Vector3& direction, float maximumDistance, const Entity* ignore)
    {
        return world.physics().raycast(from, direction, maximumDistance, ignore);
    }

    Physics& World::physics()
    {
        if (physics_ == nullptr) { physics_ = std::make_unique<Physics>(*this); }
        return *physics_;
    }

    Vector3 World::gravity() const
    {
        // Pixels: a hundred of them to a metre, which looks right for figures of about that size.
        const float strength = environment_.gravityScale;
        return {0.0f, isYUp() ? -9.81f * strength : 981.0f * strength, 0.0f};
    }
}
