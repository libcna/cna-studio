// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/World.hpp"

#include "Physics.hpp"
#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/Sequence.hpp"
#include "CNA/Gameplay/Ui.hpp"

#include <algorithm>
#include <exception>
#include <chrono>
#include <cstdlib>
#if __has_include(<cxxabi.h>)
#include <cxxabi.h>
#endif

namespace CNA::Gameplay
{
    World::World(std::shared_ptr<const ComponentTypes> types, Studio::SceneCoordinates coordinates, WorldMode mode)
        : types_(std::move(types)), coordinates_(coordinates), mode_(mode), ui_(std::make_unique<Ui>(*this))
    {
    }

    World::~World()
    {
        // Children before parents and in reverse, so that a callback can still reach what it was
        // built on. Nothing is freed until every behaviour has been told.
        const std::vector<Behaviour*> all = behaviours_;
        for (auto at = all.rbegin(); at != all.rend(); ++at) { retire(**at); }
        behaviours_.clear();
        Sequence::forget(*this);
        order_.clear();
        byId_.clear();
        byName_.clear();
        namesKnown_ = false;
        slots_.clear();
    }

    Entity& World::createEntity(std::string name, Entity* parent, const Uuid& id)
    {
        std::uint32_t index = 0;
        if (freeSlots_.empty())
        {
            index = static_cast<std::uint32_t>(slots_.size());
            slots_.emplace_back();
        }
        else
        {
            index = freeSlots_.back();
            freeSlots_.pop_back();
        }
        Slot& slot = slots_[index];
        ++slot.generation;
        const Uuid identity = id.isValid() && !byId_.contains(id) ? id : Uuid::generate();
        slot.entity.reset(new Entity{*this, EntityHandle{index, slot.generation}, identity, std::move(name)});
        Entity& entity = *slot.entity;
        order_.push_back(&entity);
        byId_.emplace(identity, &entity);
        if (namesKnown_) { byName_.try_emplace(entity.name_, &entity); }  // The last of the order: the first of its name only if there is no other.
        if (parent != nullptr) { entity.setParent(parent, false); }
        return entity;
    }

    void World::markDestroyed(Entity& entity)
    {
        entity.destroyed_ = true;
        byId_.erase(entity.id_);
        if (const auto first = byName_.find(entity.name_); first != byName_.end() && first->second == &entity) { namesKnown_ = false; }
        for (Entity* child : entity.children_)
        {
            if (!child->destroyed_) { markDestroyed(*child); }
        }
    }

    void World::destroy(Entity& entity)
    {
        if (entity.destroyed_) { return; }
        markDestroyed(entity);
        destructionPending_ = true;
        if (!inPhase()) { freeDestroyed(); }
    }

    void World::freeDestroyed()
    {
        // onDisable and onDestroy may destroy more, hence the loop.
        ++phaseDepth_;
        while (destructionPending_)
        {
            destructionPending_ = false;
            ++censusOf_;
            std::vector<Behaviour*> leaving;
            for (Behaviour* behaviour : behaviours_)
            {
                if (behaviour->destroyed_ || behaviour->entity_->destroyed_) { leaving.push_back(behaviour); }
            }
            std::erase_if(behaviours_, [](const Behaviour* b) { return b->destroyed_ || b->entity_->destroyed_; });
            for (auto at = leaving.rbegin(); at != leaving.rend(); ++at) { retire(**at); }

            std::vector<Entity*> dead;
            for (Entity* entity : order_)
            {
                if (entity->destroyed_) { dead.push_back(entity); continue; }
                std::erase_if(entity->components_, [&](const std::unique_ptr<Component>& component) {
                    if (!component->destroyed_) { return false; }
                    // One removed by a callback just now still has to be told; the next round does.
                    const auto* behaviour = dynamic_cast<const Behaviour*>(component.get());
                    return behaviour == nullptr || std::ranges::find(behaviours_, behaviour) == behaviours_.end();
                });
            }
            for (Entity* entity : dead)
            {
                const bool stillKnown = std::ranges::any_of(
                    behaviours_, [entity](const Behaviour* b) { return b->entity_ == entity; });
                if (stillKnown) { destructionPending_ = true; continue; }
                if (entity->parent_ != nullptr) { std::erase(entity->parent_->children_, entity); }
                for (Entity* child : entity->children_) { child->parent_ = nullptr; }
                std::erase(order_, entity);
                const std::uint32_t index = entity->handle_.index;
                slots_[index].entity.reset();
                freeSlots_.push_back(index);
            }
        }
        --phaseDepth_;
    }

    void World::retire(Behaviour& behaviour)
    {
        if (!behaviour.initialized_) { return; }
        if (behaviour.notifiedActive_)
        {
            behaviour.notifiedActive_ = false;
            guarded(behaviour, "onDisable", [&] { behaviour.onDisable(); });
        }
        behaviour.initialized_ = false;
        guarded(behaviour, "onDestroy", [&] { behaviour.onDestroy(); });
    }

    Entity* World::find(EntityHandle handle) const
    {
        if (handle.index >= slots_.size() || slots_[handle.index].generation != handle.generation) { return nullptr; }
        Entity* entity = slots_[handle.index].entity.get();
        return entity != nullptr && !entity->destroyed_ ? entity : nullptr;
    }

    bool World::holds(EntityHandle entity, const Component* component) const
    {
        const Entity* at = find(entity);
        return at != nullptr && std::ranges::any_of(at->components(), [component](const auto& one) { return one.get() == component; });
    }

    Entity* World::find(const Uuid& id) const
    {
        const auto found = byId_.find(id);
        return found != byId_.end() ? found->second : nullptr;
    }

    Entity* World::find(std::string_view name) const
    {
        if (!namesKnown_)
        {
            byName_.clear();
            for (Entity* entity : order_)
            {
                if (!entity->destroyed_) { byName_.try_emplace(entity->name_, entity); }
            }
            namesKnown_ = true;
        }
        const auto found = byName_.find(name);
        return found != byName_.end() ? found->second : nullptr;
    }

    std::vector<Entity*> World::entities() const
    {
        std::vector<Entity*> alive;
        alive.reserve(order_.size());
        for (Entity* entity : order_)
        {
            if (!entity->destroyed_) { alive.push_back(entity); }
        }
        return alive;
    }

    Entity* World::instantiate(const AssetRef& prefab, Entity* parent)
    {
        Entity* created = prefabFactory_ ? prefabFactory_(*this, prefab.id, parent) : nullptr;
        if (created == nullptr) { log(LogLevel::Error, "cannot instantiate prefab " + prefab.id.toString()); }
        return created;
    }

    void World::adopt(Behaviour& behaviour)
    {
        behaviour.sequence_ = nextSequence_++;
        behaviour.executionOrder_ = behaviour.type() != nullptr ? behaviour.type()->executionOrder : 0;
        behaviours_.push_back(&behaviour);
        behavioursUnsorted_ = true;
        if (!started_) { return; }
        behaviour.initialized_ = true;
        guarded(behaviour, "onInitialize", [&] { behaviour.onInitialize(); });
        refreshActivity(behaviour);
    }

    void World::refreshActivity(Behaviour& behaviour)
    {
        // Destruction is reported by `retire`, at the end of the phase, together with onDestroy.
        if (!behaviour.initialized_ || behaviour.destroyed_ || behaviour.entity_->destroyed_) { return; }
        const bool active = behaviour.isActive();
        if (active == behaviour.notifiedActive_) { return; }
        behaviour.notifiedActive_ = active;
        if (active) { guarded(behaviour, "onEnable", [&] { behaviour.onEnable(); }); }
        else { guarded(behaviour, "onDisable", [&] { behaviour.onDisable(); }); }
    }

    void World::refreshActivity(Entity& entity)
    {
        if (!started_) { return; }
        // By index and by handle: a callback may add components and children.
        for (std::size_t i = 0; i < entity.components_.size(); ++i)
        {
            if (auto* behaviour = dynamic_cast<Behaviour*>(entity.components_[i].get())) { refreshActivity(*behaviour); }
        }
        const std::vector<Entity*> children = entity.children_;
        for (Entity* child : children) { refreshActivity(*child); }
    }

    namespace
    {
        /** @brief The class as it is written, for a component that was never registered. */
        std::string nameOf(std::type_index type)
        {
#if __has_include(<cxxabi.h>)
            int status = 0;
            const std::unique_ptr<char, void (*)(void*)> name{abi::__cxa_demangle(type.name(), nullptr, nullptr, &status), std::free};
            if (status == 0 && name != nullptr) { return name.get(); }
#endif
            return type.name();
        }
    }

    World::Profile World::takeProfile()
    {
        Profile profile;
        profile.physics = std::exchange(physicsTime_, 0.0);
        profile.effects = std::exchange(effectsTime_, 0.0);
        profile.drawing = std::exchange(drawingTime_, 0.0);
        profile.draws = draws_;
        profile.triangles = triangles_;
        for (const auto& [type, of] : std::exchange(costs_, {}))
        {
            Cost& cost = profile.behaviours[of.first != nullptr ? of.first->id() : nameOf(type)];
            cost.seconds += of.second.seconds;
            cost.calls += of.second.calls;
        }
        return profile;
    }

    template <typename Call>
    void World::guarded(Behaviour& behaviour, const char* callback, Call&& call)
    {
        if (behaviour.faulted_) { return; }
        std::string reason;
        using Clock = std::chrono::steady_clock;
        const bool measured = profiling_;
        const Clock::time_point from = measured ? Clock::now() : Clock::time_point{};
        const double outside = std::exchange(profiledWithin_, 0.0);
        // Held for the call, so that whatever it destroys outlives it.
        ++phaseDepth_;
        try
        {
            call();
        }
        catch (const std::exception& exception)
        {
            reason = exception.what();
            behaviour.faulted_ = true;
        }
        catch (...)
        {
            reason = "an unknown exception";
            behaviour.faulted_ = true;
        }
        --phaseDepth_;
        if (measured)
        {
            const double took = std::chrono::duration<double>(Clock::now() - from).count();
            auto& [type, cost] = costs_[typeid(behaviour)];
            type = behaviour.type();
            cost.seconds += took - profiledWithin_;
            ++cost.calls;
            profiledWithin_ = took;
        }
        profiledWithin_ += outside;
        if (!behaviour.faulted_) { return; }
        behaviour.enabled_ = false;
        const std::string type = behaviour.type() != nullptr ? behaviour.type()->id() : nameOf(typeid(behaviour));
        log(LogLevel::Error, type + " on '" + behaviour.entity_->name_ + "' failed in " + callback + " and was switched off: " + reason);
    }

    void World::start()
    {
        if (started_ || mode_ == WorldMode::Preview) { return; }
        started_ = true;
        sortBehaviours();
        const std::vector<Behaviour*> initial = behaviours_;
        ++phaseDepth_;
        for (Behaviour* behaviour : initial)
        {
            if (behaviour->destroyed_ || behaviour->entity_->destroyed_ || behaviour->initialized_) { continue; }
            behaviour->initialized_ = true;
            guarded(*behaviour, "onInitialize", [&] { behaviour->onInitialize(); });
        }
        for (Behaviour* behaviour : initial) { refreshActivity(*behaviour); }
        --phaseDepth_;
        if (destructionPending_) { freeDestroyed(); }
    }

    void World::sortBehaviours()
    {
        if (!behavioursUnsorted_) { return; }
        behavioursUnsorted_ = false;
        std::ranges::sort(behaviours_, [](const Behaviour* a, const Behaviour* b) {
            return a->executionOrder_ != b->executionOrder_ ? a->executionOrder_ < b->executionOrder_
                                                            : a->sequence_ < b->sequence_;
        });
    }

    void World::startPending()
    {
        sortBehaviours();
        const std::vector<Behaviour*> current = behaviours_;
        ++phaseDepth_;
        for (Behaviour* behaviour : current)
        {
            if (behaviour->started_ || !behaviour->isActive()) { continue; }
            behaviour->started_ = true;
            guarded(*behaviour, "onStart", [&] { behaviour->onStart(); });
        }
        --phaseDepth_;
        if (destructionPending_) { freeDestroyed(); }
    }

    void World::runPhase(const char* name, void (Behaviour::*callback)(float), float seconds)
    {
        startPending();
        // Behaviours are freed only between phases, so the snapshot stays valid; those created on
        // the way are not in it and wait for the next phase.
        const std::vector<Behaviour*> current = behaviours_;
        ++phaseDepth_;
        for (Behaviour* behaviour : current)
        {
            if (!behaviour->started_ || !behaviour->isActive()) { continue; }
            guarded(*behaviour, name, [&] { (behaviour->*callback)(seconds); });
        }
        --phaseDepth_;
        if (destructionPending_) { freeDestroyed(); }
    }

    void World::setFixedStep(float seconds)
    {
        if (seconds > 0.0f) { fixedStep_ = seconds; }
    }

    void World::advance(float elapsedSeconds)
    {
        if (mode_ == WorldMode::Preview) { return; }
        start();
        realElapsed_ = std::max(0.0f, elapsedSeconds);
        // Before everything else, so that a click on a button is not also a shot. What a behaviour destroys
        // meanwhile lives until the interface is done with it.
        ++phaseDepth_;
        ui_->advance(realElapsed_);
        --phaseDepth_;
        if (destructionPending_) { freeDestroyed(); }
        const float elapsed = realElapsed_ * timeScale_;
        accumulator_ += elapsed;
        if (physics_ != nullptr) { physics_->settle(); }

        // The tolerance keeps sixty frames of a sixtieth from now and then giving 59 steps.
        const double step = fixedStep_;
        int steps = 0;
        while (accumulator_ + step * 1.0e-4 >= step && steps < kMaximumStepsPerFrame)
        {
            accumulator_ -= step;
            ++steps;
            runPhase("onFixedUpdate", &Behaviour::onFixedUpdate, fixedStep_);
            simulate();
            ++fixedSteps_;
        }
        if (steps == kMaximumStepsPerFrame) { accumulator_ = std::min(accumulator_, 0.0); }
        if (physics_ != nullptr) { physics_->showBetweenSteps(static_cast<float>(std::clamp(accumulator_ / step, 0.0, 1.0))); }

        runPhase("onUpdate", &Behaviour::onUpdate, elapsed);
        const auto effects = std::chrono::steady_clock::now();
        each<SpriteAnimation>([elapsed](SpriteAnimation& animation) { animation.advance(elapsed); });
        each<ModelAnimation>([elapsed](ModelAnimation& animation) { animation.advance(elapsed); });
        each<FollowJoint>([](FollowJoint& follower) { follower.follow(); });
        std::vector<EntityHandle> done;
        each<ParticleEmitter>([&](ParticleEmitter& emitter) {
            emitter.advance(elapsed);
            if (emitter.removeWhenDone && emitter.isDone()) { done.push_back(emitter.entity().handle()); }
        });
        if (profiling_) { effectsTime_ += std::chrono::duration<double>(std::chrono::steady_clock::now() - effects).count(); }
        for (const EntityHandle& handle : done) { if (Entity* entity = find(handle)) { destroy(*entity); } }
        runPhase("onLateUpdate", &Behaviour::onLateUpdate, elapsed);

        time_ += elapsed;
        ++frames_;
    }

    void World::simulate()
    {
        const auto from = std::chrono::steady_clock::now();
        bool bodies = physics_ != nullptr;
        if (!bodies) { each<RigidBody>([&](RigidBody&) { bodies = true; }); }
        if (!bodies) { each<Character>([&](Character&) { bodies = true; }); }
        Touches now;
        if (bodies)
        {
            physics().step(fixedStep_);
            now = physics().touches();
        }
        findOverlaps(*this, now);
        if (profiling_) { physicsTime_ += std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count(); }
        if (now.empty() && touching_.empty()) { return; }

        const auto tell = [&](const Pair& pair, const Touch& touch, bool enter) {
            const auto one = [&](const Uuid& self, const Uuid& other, const Vector3& normal) {
                Entity* entity = find(self);
                Entity* met = find(other);
                if (entity == nullptr || met == nullptr) { return; }
                for (std::size_t i = 0; i < entity->components_.size(); ++i)
                {
                    auto* behaviour = dynamic_cast<Behaviour*>(entity->components_[i].get());
                    if (behaviour == nullptr || !behaviour->initialized_ || !behaviour->isActive()) { continue; }
                    const Collision collision{*met, touch.point, normal, touch.trigger};
                    if (enter) { guarded(*behaviour, "onCollisionEnter", [&] { behaviour->onCollisionEnter(collision); }); }
                    else { guarded(*behaviour, "onCollisionExit", [&] { behaviour->onCollisionExit(collision); }); }
                }
            };
            one(pair.first, pair.second, touch.normal);
            one(pair.second, pair.first, -touch.normal);
        };

        const Touches before = std::exchange(touching_, now);
        ++phaseDepth_;
        for (const auto& [pair, touch] : before) { if (!now.contains(pair)) { tell(pair, touch, false); } }
        for (const auto& [pair, touch] : now) { if (!before.contains(pair)) { tell(pair, touch, true); } }
        --phaseDepth_;
        if (destructionPending_) { freeDestroyed(); }
    }

    void World::tell(const UiEvent& event)
    {
        for (Entity* entity = &event.element; entity != nullptr; entity = entity->parent())
        {
            for (std::size_t i = 0; i < entity->components_.size(); ++i)
            {
                auto* behaviour = dynamic_cast<Behaviour*>(entity->components_[i].get());
                if (behaviour == nullptr || !behaviour->initialized_ || !behaviour->isActive()) { continue; }
                guarded(*behaviour, "onUi", [&] { behaviour->onUi(event); });
            }
        }
    }

    void World::log(LogLevel level, const std::string& message) const
    {
        if (logSink_) { logSink_(level, message); }
    }

    bool World::rebind(std::string_view name, const std::vector<std::string>& keys)
    {
        const std::string setting = "input." + std::string{name};
        if (keys.empty())
        {
            settings().remove(setting);
            return !input().keysOf(name).empty();
        }
        if (!input().rebind(name, keys)) { return false; }
        Studio::JsonValue list = Studio::JsonValue::makeArray();
        for (const std::string& key : keys) { list.append(Studio::JsonValue{key}); }
        settings().set(setting, std::move(list));
        return true;
    }

    void World::applyBindings()
    {
        const auto apply = [this](const std::string& name) {
            if (!settings().has("input." + name)) { return; }
            std::vector<std::string> keys;
            for (const Studio::JsonValue& key : settings().value("input." + name).getElements()) { keys.push_back(key.asString()); }
            if (!keys.empty()) { (void)input().rebind(name, std::move(keys)); }
        };
        const InputMap map = input().map();
        for (const ActionBinding& action : map.actions) { apply(action.name); }
        for (const AxisBinding& axis : map.axes) { apply(axis.name + "+"); apply(axis.name + "-"); }
    }
}
