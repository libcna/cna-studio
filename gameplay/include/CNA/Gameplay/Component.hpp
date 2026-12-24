// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file Component.hpp
 * @brief `Component`, the data half, and `Behaviour`, the base class for gameplay code.
 *
 * ## Lifecycle
 *
 *     onInitialize   once, when the whole scene exists and references are connected
 *     onEnable       whenever the behaviour becomes active, first after onInitialize
 *     onStart        once, before the first update it takes part in
 *     every frame:
 *       onFixedUpdate   zero or more times, always with the same step
 *         bodies move, then onCollisionEnter / onCollisionExit
 *       onUpdate        once
 *       onLateUpdate    once, after every onUpdate
 *     onDisable      whenever it stops being active, and before onDestroy
 *     onDestroy      once
 *
 * Within a phase, behaviours run by `executionOrder`, then in the order they were created, which
 * for a scene is the order of the file. All callbacks run on the main thread.
 *
 * Creating an entity or component inside a callback takes effect at once, and its own updates begin
 * in the next phase. Destroying one hides it at once (`isActive()` is false and it gets no more
 * updates) and frees it at the end of the phase, so references held by the running callback stay
 * valid until then.
 *
 * A callback that throws is reported and its behaviour is switched off. The game goes on.
 */

#include "CNA/Gameplay/Entity.hpp"

namespace CNA::Gameplay
{
    class Input;
    struct UiEvent;

    class Component
    {
    public:
        virtual ~Component() = default;
        Component(const Component&) = delete;
        Component& operator=(const Component&) = delete;

        /** @brief Valid from `onInitialize` on, not in a constructor. */
        [[nodiscard]] Entity& entity() const { return *entity_; }
        [[nodiscard]] World& world() const { return entity_->world(); }
        [[nodiscard]] Transform& transform() const { return entity_->transform(); }

        /** @brief The registered type, or null for a component added in code without registration. */
        [[nodiscard]] const ComponentTypeInfo* type() const { return type_; }

        [[nodiscard]] bool isEnabled() const { return enabled_; }
        void setEnabled(bool enabled);
        /** @brief Enabled, on an active entity, and not being destroyed. */
        [[nodiscard]] bool isActive() const { return enabled_ && !destroyed_ && entity_->isActive(); }

    protected:
        Component() = default;

    private:
        friend class Entity;
        friend class World;
        Entity* entity_ = nullptr;
        const ComponentTypeInfo* type_ = nullptr;
        bool enabled_ = true;
        bool destroyed_ = false;
    };

    /** @brief What a collision callback is told. Of an end, where they touched when it was last told. */
    struct Collision
    {
        Entity& other;  ///< The one with the `RigidBody`, or with the collider where there is none.
        Vector3 point;
        Vector3 normal;  ///< From the other to this one.
        bool trigger = false;  ///< One of the two only reports.
    };

    class Behaviour : public Component
    {
    protected:
        virtual void onInitialize() {}
        virtual void onEnable() {}
        virtual void onStart() {}
        virtual void onFixedUpdate(float /*step*/) {}
        virtual void onUpdate(float /*elapsed*/) {}
        virtual void onLateUpdate(float /*elapsed*/) {}
        virtual void onCollisionEnter(const Collision&) {}
        virtual void onCollisionExit(const Collision&) {}
        /** @brief The player used an element of the interface: this entity's, or one inside it. See `Ui.hpp`. */
        virtual void onUi(const UiEvent&) {}
        virtual void onDisable() {}
        virtual void onDestroy() {}

        /** @brief Shorthand for `world().input()`. */
        [[nodiscard]] Input& input() const;
        /** @brief Writes to the game's log, which Studio shows in its Console. */
        void log(const std::string& message) const;

    private:
        friend class World;
        std::uint64_t sequence_ = 0;
        int executionOrder_ = 0;
        bool initialized_ = false;
        bool notifiedActive_ = false;
        bool started_ = false;
        bool faulted_ = false;
    };
}
