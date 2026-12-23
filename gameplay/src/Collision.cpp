// SPDX-License-Identifier: MS-PL
#include "Physics.hpp"

#include "CNA/Gameplay/Components.hpp"

#include <algorithm>

namespace CNA::Gameplay
{
    std::optional<RayHit> raycast(World& world, const Vector3& from, const Vector3& direction, float maximumDistance, const Entity* ignore)
    {
        QueryFilter filter;
        filter.ignore = ignore;
        return raycast(world, from, direction, maximumDistance, filter);
    }
    std::optional<RayHit> raycast(World& world, const Vector3& from, const Vector3& direction, float maximumDistance, const QueryFilter& filter)
    {
        return world.physics().raycast(from, direction, maximumDistance, filter);
    }
    std::vector<Entity*> overlapSphere(World& world, const Vector3& center, float radius, const QueryFilter& filter)
    {
        return world.physics().overlapSphere(center, radius, filter);
    }

    Physics& World::physics()
    {
        if (physics_ == nullptr) { physics_ = std::make_unique<Physics>(*this); }
        return *physics_;
    }

    ModelShapes& World::modelShapes()
    {
        if (modelShapes_ == nullptr) { modelShapes_ = std::make_unique<ModelShapes>(isYUp()); }
        return *modelShapes_;
    }

    const std::string& World::layerOf(const Entity& entity) const
    {
        const Layer* own = entity.get<Layer>();
        return own != nullptr && !own->layer.empty() ? own->layer : defaultLayer_;
    }
    void World::setLayersCollide(const std::string& one, const std::string& other, bool collide)
    {
        const std::pair<std::string, std::string> both = std::minmax(one, other);
        if (collide ? separateLayers_.erase(both) > 0 : separateLayers_.insert(both).second) { ++separations_; }
    }
    bool World::layersCollide(const std::string& one, const std::string& other) const
    {
        return separateLayers_.empty() || !separateLayers_.contains(std::minmax(one, other));
    }

    Vector3 World::gravity() const
    {
        // Pixels: a hundred of them to a metre, which looks right for figures of about that size.
        const float strength = environment_.gravityScale;
        return {0.0f, isYUp() ? -9.81f * strength : 981.0f * strength, 0.0f};
    }
}
