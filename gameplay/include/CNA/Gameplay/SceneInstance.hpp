// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file SceneInstance.hpp
 * @brief Turns a scene document into live entities. The only place that does.
 *
 * Entities are created first, then parents, then components with their values, then references
 * between entities are connected. Nothing is called on a behaviour before `World::start()`.
 */

#include "CNA/Gameplay/World.hpp"

#include <functional>

namespace CNA::Studio { class AssetDatabase; }

namespace CNA::Gameplay
{
    struct SceneProblem
    {
        enum class Kind
        {
            MissingType,     ///< The game has no component of that type; its data stays in the file.
            UnknownField,    ///< The component exists and has no such field.
            WrongValue,      ///< The value does not fit the field, which kept its default.
            MissingEntity,   ///< A reference names an entity the scene does not have.
            MissingScene,    ///< A `SceneInclude` names one that is not there, or that cannot be part of this one.
        };
        Kind kind;
        Uuid entity;
        std::string message;
    };

    struct SceneInstance
    {
        std::vector<Entity*> roots;
        std::vector<SceneProblem> problems;
    };

    /** @brief Adds the scene's entities and environment to @p world, keeping their UUIDs, and the scenes it includes. */
    SceneInstance instantiateScene(World& world, const Studio::SceneDocument& scene);

    /**
     * @brief Adds copies of @p entities with new UUIDs, as a prefab needs.
     *
     * References between the copied entities point at the copies; others stay as they are.
     */
    SceneInstance instantiateEntities(World& world, const std::vector<Studio::StudioEntity>& entities,
                                      Entity* parent);

    /** @brief Creates prefabs from the `.cnaprefab` assets of @p assets, which must outlive the world. */
    [[nodiscard]] World::PrefabFactory prefabFactoryFor(const Studio::AssetDatabase& assets);

    /** @brief Reads scenes by their project-relative paths, each once until its file changes. */
    [[nodiscard]] World::SceneReader sceneReaderFor(std::string projectRoot, std::shared_ptr<const ComponentTypes> types);

    /**
     * @brief Changes one stored property of a live entity, `CNA.Transform` included.
     * @return Why not, or an empty string.
     */
    [[nodiscard]] std::string setLiveProperty(World& world, const Uuid& entity, std::string_view typeId,
                                              std::string_view property, const PropertyValue& value);

    /**
     * @brief The world's entities, transforms and registered fields as JSON, in creation order.
     *
     * For tests and diagnostics: two runs of one game can be compared line by line.
     */
    [[nodiscard]] Studio::JsonValue describeWorld(const World& world);
}
