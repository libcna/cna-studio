// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file Entity.hpp
 * @brief Live objects: an identity, a transform, children and components.
 *
 * The world owns every entity and an entity owns its components. Gameplay code holds plain
 * references inside one callback and an `EntityRef` or `EntityHandle` across callbacks, because
 * either can tell that the entity has been destroyed and a pointer cannot.
 */

#include "CNA/Gameplay/Math.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <typeindex>
#include <vector>

namespace CNA::Gameplay
{
    class Component;
    class ComponentTypeInfo;
    class Entity;
    class World;

    /** @brief Names an entity for this run of the world. Slots are reused, generations are not. */
    struct EntityHandle
    {
        std::uint32_t index = 0;
        std::uint32_t generation = 0;  ///< Zero names nothing.
        friend bool operator==(const EntityHandle&, const EntityHandle&) = default;
    };

    /**
     * @brief A reference to another entity, exposed in the Inspector and stored by UUID.
     *
     * The scene loader connects it to its world after every entity exists, so the order entities
     * are stored in does not matter.
     */
    class EntityRef
    {
    public:
        EntityRef() = default;
        explicit EntityRef(const Uuid& id) : id_(id) {}
        explicit EntityRef(Entity& entity);

        [[nodiscard]] const Uuid& id() const { return id_; }
        [[nodiscard]] bool isSet() const { return id_.isValid(); }

        /** @brief The entity, or null when nothing is set, it is not in this world or it is gone. */
        [[nodiscard]] Entity* get() const;
        explicit operator bool() const { return get() != nullptr; }

        void bind(World* world) { world_ = world; }
        friend bool operator==(const EntityRef& a, const EntityRef& b) { return a.id_ == b.id_; }

    private:
        Uuid id_;
        World* world_ = nullptr;
    };

    /** @brief A reference to an asset of the project, exposed in the Inspector. */
    struct AssetRef
    {
        Uuid id;
        [[nodiscard]] bool isSet() const { return id.isValid(); }
        friend bool operator==(const AssetRef&, const AssetRef&) = default;
    };

    /**
     * @brief Where an entity is. The only place that is stored, for simulation and drawing alike.
     *
     * Values are in the scene's own coordinates: see `World::isYUp()`.
     */
    class Transform
    {
    public:
        explicit Transform(Entity& entity) : entity_(&entity) {}

        // Local: relative to the parent.
        Vector3 position;
        Quaternion rotation;
        Vector3 scale{1.0f, 1.0f, 1.0f};

        void translate(const Vector3& offset) { position += offset; }
        /** @brief Turns around one of the entity's own axes. */
        void rotate(const Vector3& axis, float radians)
        {
            rotation = normalizeRotation(Studio::multiply(rotation, axisAngle(axis, radians)));
        }

        [[nodiscard]] Studio::WorldTransform world() const;
        /**
         * @brief Where it is in an entity above it, as if that one stood unturned at the origin with the scale it has.
         *
         * Found from the places of the entities between the two, so it is the same wherever in the world they are.
         * The difference of two places in the world is not: far from the origin it wavers by a hair with every step.
         */
        [[nodiscard]] Studio::WorldTransform within(const Entity& above) const;
        [[nodiscard]] Vector3 worldPosition() const { return world().position; }
        void setWorldPosition(const Vector3& position);

        /** @brief Where a camera or light on this entity points: -Z in a +Y up scene, +Z otherwise. */
        [[nodiscard]] Vector3 forward() const;
        [[nodiscard]] Vector3 right() const;
        /** @brief Away from the ground: +Y in a +Y up scene, -Y otherwise. */
        [[nodiscard]] Vector3 up() const;

    private:
        Entity* entity_;
    };

    /**
     * @brief What `dynamic_cast<T*>(component)` says, asked of the language once for each type there is and remembered.
     *
     * A game asks its entities for their components some hundred thousand times a second, mostly for ones they do not have.
     */
    template <typename T>
    [[nodiscard]] T* componentAs(Component* component);

    class Entity
    {
    public:
        ~Entity();
        Entity(const Entity&) = delete;
        Entity& operator=(const Entity&) = delete;

        [[nodiscard]] const Uuid& id() const { return id_; }
        [[nodiscard]] EntityHandle handle() const { return handle_; }
        [[nodiscard]] World& world() const { return *world_; }
        [[nodiscard]] const std::string& name() const { return name_; }
        void setName(std::string name);

        [[nodiscard]] Transform& transform() { return transform_; }
        [[nodiscard]] const Transform& transform() const { return transform_; }

        [[nodiscard]] Entity* parent() const { return parent_; }
        [[nodiscard]] const std::vector<Entity*>& children() const { return children_; }
        /**
         * @brief Moves this entity under @p parent, or to the root for null.
         * @return False when @p parent is this entity or below it; nothing changes then.
         */
        bool setParent(Entity* parent, bool keepWorldTransform = true);

        /** @brief This entity's own switch. */
        [[nodiscard]] bool isEnabled() const { return enabled_; }
        void setEnabled(bool enabled);
        /** @brief Whether it and all its ancestors are enabled and none is being destroyed. */
        [[nodiscard]] bool isActive() const;
        /** @brief True from the call to `World::destroy` on. */
        [[nodiscard]] bool isDestroyed() const { return destroyed_; }

        [[nodiscard]] int sortOrder() const { return sortOrder_; }
        void setSortOrder(int order) { sortOrder_ = order; }

        /** @brief The first component that is a `T`, or null. */
        template <typename T>
        [[nodiscard]] T* get() const
        {
            for (const std::unique_ptr<Component>& component : components_)
            {
                if (T* found = componentAs<T>(component.get())) { return found; }
            }
            return nullptr;
        }

        /**
         * @brief Adds a component made with its C++ defaults.
         *
         * A behaviour added while the world runs is initialised before this returns and gets its
         * first `onStart` at the beginning of the next phase of the frame.
         */
        template <typename T>
        T& add()
        {
            return static_cast<T&>(addComponent(std::make_unique<T>(), nullptr));
        }
        Component& addComponent(std::unique_ptr<Component> component, const ComponentTypeInfo* type);

        /** @brief Destroys @p component at the end of the current phase; at once outside of one. */
        void remove(Component& component);

        [[nodiscard]] const std::vector<std::unique_ptr<Component>>& components() const { return components_; }
        [[nodiscard]] Component* findComponent(std::string_view typeId) const;

    private:
        friend class World;
        Entity(World& world, EntityHandle handle, Uuid id, std::string name);

        World* world_;
        EntityHandle handle_;
        Uuid id_;
        std::string name_;
        Transform transform_;
        Entity* parent_ = nullptr;
        std::vector<Entity*> children_;
        bool enabled_ = true;
        bool destroyed_ = false;
        int sortOrder_ = 0;
        std::vector<std::unique_ptr<Component>> components_;
    };
}
