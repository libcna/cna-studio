// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Entity.hpp"

#include "CNA/Gameplay/World.hpp"

#include <algorithm>
#include <mutex>
#include <unordered_map>

namespace CNA::Gameplay
{
    EntityRef::EntityRef(Entity& entity) : id_(entity.id()), world_(&entity.world()) {}

    Entity* EntityRef::get() const { return world_ != nullptr ? world_->find(id_) : nullptr; }

    namespace
    {
        // The rule `Studio::computeWorldTransform` applies to a document, applied to live entities.
        Studio::WorldTransform compose(const Studio::WorldTransform& parent, const Transform& local)
        {
            const Vector3 scaled{local.position.x * parent.scale.x, local.position.y * parent.scale.y,
                                 local.position.z * parent.scale.z};
            Studio::WorldTransform world;
            world.position = parent.position + rotate(parent.rotation, scaled);
            world.rotation = Studio::multiply(parent.rotation, local.rotation);
            world.scale = {parent.scale.x * local.scale.x, parent.scale.y * local.scale.y,
                           parent.scale.z * local.scale.z};
            return world;
        }
    }

    Studio::WorldTransform Transform::world() const
    {
        const Entity* parent = entity_->parent();
        return compose(parent != nullptr ? parent->transform().world() : Studio::WorldTransform{}, *this);
    }

    Studio::WorldTransform Transform::within(const Entity& above) const
    {
        std::vector<const Transform*> chain;
        for (const Entity* at = entity_; at != nullptr && at != &above; at = at->parent()) { chain.push_back(&at->transform()); }
        Studio::WorldTransform inside;
        inside.scale = above.transform().world().scale;
        for (auto link = chain.rbegin(); link != chain.rend(); ++link) { inside = compose(inside, **link); }
        return inside;
    }

    void Transform::setWorldPosition(const Vector3& target)
    {
        const Entity* parent = entity_->parent();
        if (parent == nullptr) { position = target; return; }
        Studio::WorldTransform wanted = world();
        wanted.position = target;
        position = Studio::localTransformUnder(wanted, parent->transform().world()).position;
    }

    Vector3 Transform::forward() const
    {
        return Studio::rotate(world().rotation, Vector3{0.0f, 0.0f, entity_->world().isYUp() ? -1.0f : 1.0f});
    }
    Vector3 Transform::right() const
    {
        return Studio::rotate(world().rotation, Vector3{1.0f, 0.0f, 0.0f});
    }
    Vector3 Transform::up() const
    {
        return Studio::rotate(world().rotation, Vector3{0.0f, entity_->world().isYUp() ? 1.0f : -1.0f, 0.0f});
    }

    Entity::Entity(World& world, EntityHandle handle, Uuid id, std::string name)
        : world_(&world), handle_(handle), id_(id), name_(std::move(name)), transform_(*this)
    {
    }
    Entity::~Entity() = default;

    bool Entity::setParent(Entity* parent, bool keepWorldTransform)
    {
        for (const Entity* at = parent; at != nullptr; at = at->parent_)
        {
            if (at == this) { return false; }
        }
        if (parent == parent_ || (parent != nullptr && (parent->destroyed_ || parent->world_ != world_)))
        {
            return parent == parent_;
        }

        const Studio::WorldTransform before = transform_.world();
        if (parent_ != nullptr) { std::erase(parent_->children_, this); }
        parent_ = parent;
        if (parent_ != nullptr) { parent_->children_.push_back(this); }

        if (keepWorldTransform)
        {
            const Studio::WorldTransform local = Studio::localTransformUnder(
                before, parent_ != nullptr ? parent_->transform_.world() : Studio::WorldTransform{});
            transform_.position = local.position;
            transform_.rotation = local.rotation;
            transform_.scale = local.scale;
        }
        world_->refreshActivity(*this);
        return true;
    }

    void Entity::setEnabled(bool enabled)
    {
        if (enabled_ == enabled) { return; }
        enabled_ = enabled;
        world_->refreshActivity(*this);
    }

    bool Entity::isActive() const
    {
        for (const Entity* at = this; at != nullptr; at = at->parent_)
        {
            if (!at->enabled_ || at->destroyed_) { return false; }
        }
        return true;
    }

    void Entity::setName(std::string name)
    {
        name_ = std::move(name);
        world_->namesKnown_ = false;  // Which is the first of each name may be another now.
    }

    /** @brief The number of a C++ type of components: from one on, the same for as long as the program runs. */
    static std::uint16_t kindOf(const std::type_info& type)
    {
        static std::mutex door;
        static std::unordered_map<std::type_index, std::uint16_t> kinds;
        const std::lock_guard<std::mutex> alone{door};
        const auto [at, isNew] = kinds.try_emplace(type, std::uint16_t{0});
        // Past the last number there is none: such a one is asked the slow way.
        if (isNew && kinds.size() < 0xffff) { at->second = static_cast<std::uint16_t>(kinds.size()); }
        return at->second;
    }

    Component& Entity::addComponent(std::unique_ptr<Component> component, const ComponentTypeInfo* type)
    {
        Component& added = *component;
        added.entity_ = this;
        added.kind_ = kindOf(typeid(added));
        added.type_ = type != nullptr ? type : world_->types().find(typeid(added));
        components_.push_back(std::move(component));
        ++world_->censusOf_;
        if (auto* behaviour = componentAs<Behaviour>(&added)) { world_->adopt(*behaviour); }
        return added;
    }

    void Entity::remove(Component& component)
    {
        if (component.entity_ != this || component.destroyed_) { return; }
        component.destroyed_ = true;
        world_->destructionPending_ = true;
        if (!world_->inPhase()) { world_->freeDestroyed(); }
    }

    Component* Entity::findComponent(std::string_view typeId) const
    {
        for (const std::unique_ptr<Component>& component : components_)
        {
            if (component->type() != nullptr && component->type()->id() == typeId) { return component.get(); }
        }
        return nullptr;
    }

    void Component::setEnabled(bool enabled)
    {
        if (enabled_ == enabled) { return; }
        enabled_ = enabled;
        if (auto* behaviour = componentAs<Behaviour>(this)) { entity_->world().refreshActivity(*behaviour); }
    }

    Input& Behaviour::input() const { return world().input(); }
    void Behaviour::log(const std::string& message) const { world().log(LogLevel::Info, message); }
}
