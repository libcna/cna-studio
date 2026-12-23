// SPDX-License-Identifier: MS-PL
#include "Physics.hpp"

#include "CNA/Gameplay/Components.hpp"

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <array>
#include <mutex>
#include <set>

namespace CNA::Gameplay
{
    struct ModelShapes::Shape
    {
        const void* madeFrom = nullptr;  ///< The first vertices: a model that was read again has others.
        int number = 0;
        JPH::ShapeRefC shape;  ///< One unit of the model is one metre.
        std::vector<std::pair<Vector3, Vector3>> outline;
    };

    namespace
    {
        // Jolt is made for things between 0.1 and 10 metres. This many pixels count as one.
        constexpr float kPixelsPerMetre = 32.0f;
        constexpr float kFlatHalfDepth = 2.0f;  // Of a box in a flat world, where depth decides nothing.
        constexpr float kSmallest = 0.001f;

        constexpr JPH::ObjectLayer kFixed = 0;
        constexpr JPH::ObjectLayer kMoving = 1;

        class Layers final : public JPH::BroadPhaseLayerInterface
        {
        public:
            JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
            JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override { return JPH::BroadPhaseLayer{static_cast<JPH::BroadPhaseLayer::Type>(layer)}; }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
            const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer) const override { return "layer"; }
#endif
        };
        class LayerPairs final : public JPH::ObjectLayerPairFilter
        {
        public:
            bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override { return a == kMoving || b == kMoving; }
        };
        class LayerTrees final : public JPH::ObjectVsBroadPhaseLayerFilter
        {
        public:
            bool ShouldCollide(JPH::ObjectLayer a, JPH::BroadPhaseLayer b) const override { return a == kMoving || b == JPH::BroadPhaseLayer{kMoving}; }
        };

        void prepareJolt()
        {
            static std::once_flag once;
            std::call_once(once, [] {
                JPH::RegisterDefaultAllocator();
                JPH::Factory::sInstance = new JPH::Factory;
                JPH::RegisterTypes();
            });
        }

        JPH::Vec3 toJolt(const Vector3& v) { return {v.x, v.y, v.z}; }
        JPH::Quat toJolt(const Quaternion& q) { return JPH::Quat{q.x, q.y, q.z, q.w}.Normalized(); }
        Vector3 fromJolt(JPH::Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
        Quaternion fromJolt(JPH::QuatArg q) { return {q.GetX(), q.GetY(), q.GetZ(), q.GetW()}; }

        /** @brief What a collider's shape is made from, in Jolt's metres and without its place. */
        struct ShapeSize
        {
            enum Kind { Box, Sphere, Capsule, Model } kind = Box;
            JPH::Vec3 half = JPH::Vec3::sZero();  // Of a capsule: radius, half of its straight part, nothing. Of a model: its scale.
            const ModelShapes::Shape* model = nullptr;
            bool hollow = false;  // Triangles, which cannot meet others.

            [[nodiscard]] JPH::Ref<JPH::Shape> make() const
            {
                if (kind == Model) { return new JPH::ScaledShape{model->shape, half}; }
                if (kind == Sphere) { return new JPH::SphereShape{half.GetX()}; }
                if (kind == Capsule && half.GetY() > kSmallest) { return new JPH::CapsuleShape{half.GetY(), half.GetX()}; }
                if (kind == Capsule) { return new JPH::SphereShape{half.GetX()}; }
                return new JPH::BoxShape{half, std::min(JPH::cDefaultConvexRadius, 0.2f * half.ReduceMin())};
            }
        };

        bool needsHull(const ModelCollider& collider, bool moves) { return collider.convex || collider.trigger || moves; }
        const ModelShapes::Shape* shapeOf(const ModelCollider& collider, bool flat, bool moves)
        {
            const auto* shown = collider.entity().get<ModelRenderer>();
            if (shown == nullptr) { return nullptr; }
            World& world = collider.entity().world();
            using Kind = ModelShapes::Kind;
            return world.modelShapes().get(world.model(shown->model), flat ? Kind::Silhouette : needsHull(collider, moves) ? Kind::Hull : Kind::Triangles);
        }

        /** @brief One of the shapes a collider consists of, and where in its entity, before the scale. */
        struct Piece
        {
            ShapeSize size;
            Vector3 center;
        };

        std::vector<Piece> piecesOf(const Collider& collider, const Vector3& scale, float metres, bool flat, bool yUp, bool moves)
        {
            if (const auto* shown = dynamic_cast<const ModelCollider*>(&collider))
            {
                ShapeSize size;
                size.kind = ShapeSize::Model;
                size.model = shapeOf(*shown, flat, moves);
                size.hollow = !flat && !needsHull(*shown, moves);
                if (size.model == nullptr) { return {}; }
                const auto by = [&](float value) { return std::copysign(std::max(std::fabs(value) * metres, 1.0e-5f), value); };
                size.half = {by(scale.x), by(scale.y), flat ? kFlatHalfDepth : by(scale.z)};
                return {{size, collider.center}};
            }
            const Vector3 s{std::fabs(scale.x), std::fabs(scale.y), std::fabs(scale.z)};
            const auto length = [&](float value, float by) { return std::max(kSmallest, std::fabs(value) * by * metres); };
            // What is round stays round, whatever the scale.
            const float across = flat ? std::max(s.x, s.y) : std::max({s.x, s.y, s.z});
            if (const auto* tiles = dynamic_cast<const TilemapCollider*>(&collider))
            {
                std::vector<Piece> pieces;
                for (const Rectangle& area : tiles->solidAreas())
                {
                    const auto width = static_cast<float>(area.width), height = static_cast<float>(area.height);
                    ShapeSize size;
                    size.half = {length(width, s.x * 0.5f), length(height, s.y * 0.5f), flat ? kFlatHalfDepth : length(std::min(width, height), s.z * 0.5f)};
                    // A map hangs down from its entity, whichever way Y points.
                    const float down = static_cast<float>(area.y) + height * 0.5f;
                    pieces.push_back({size, collider.center + Vector3{static_cast<float>(area.x) + width * 0.5f, yUp ? -down : down, 0.0f}});
                }
                return pieces;
            }
            ShapeSize size;
            if (const auto* sphere = dynamic_cast<const SphereCollider*>(&collider))
            {
                size.kind = ShapeSize::Sphere;
                size.half = {length(sphere->radius, across), 0, 0};
            }
            else if (const auto* capsule = dynamic_cast<const CapsuleCollider*>(&collider))
            {
                size.kind = ShapeSize::Capsule;
                const float radius = length(capsule->radius, flat ? s.x : std::max(s.x, s.z));
                size.half = {radius, std::max(0.0f, length(capsule->height, s.y) * 0.5f - radius), 0};
            }
            else if (const auto* box = dynamic_cast<const BoxCollider*>(&collider))
            {
                size.half = {length(box->size.x, s.x * 0.5f), length(box->size.y, s.y * 0.5f), flat ? kFlatHalfDepth : length(box->size.z, s.z * 0.5f)};
            }
            return {{size, collider.center}};
        }

        struct Place
        {
            JPH::Vec3 position = JPH::Vec3::sZero();
            JPH::Quat rotation = JPH::Quat::sIdentity();
        };

        Place placeOf(const Studio::WorldTransform& at, float metres, bool flat)
        {
            if (!flat) { return {toJolt(at.position) * metres, toJolt(at.rotation)}; }
            return {JPH::Vec3{at.position.x * metres, at.position.y * metres, 0}, toJolt(Studio::quaternionFromZRotation(Studio::zRotationOf(at.rotation)))};
        }

        /** @brief Where the middle of a piece is, for the place and scale of its entity. */
        Place middleOf(const Piece& piece, const Place& entity, const Vector3& scale, float metres, bool flat)
        {
            JPH::Vec3 offset = toJolt(piece.center) * toJolt(scale) * metres;
            if (flat) { offset.SetZ(0); }
            return {entity.position + entity.rotation * offset, entity.rotation};
        }

        RigidBody* bodyOn(const Entity& entity)
        {
            for (const std::unique_ptr<Component>& component : entity.components())
            {
                if (auto* body = dynamic_cast<RigidBody*>(component.get()); body != nullptr && body->isActive()) { return body; }
            }
            return nullptr;
        }
        /** @brief The body an entity's colliders are part of; null for a wall. */
        RigidBody* bodyAbove(const Entity& entity)
        {
            for (const Entity* at = &entity; at != nullptr; at = at->parent())
            {
                if (RigidBody* body = bodyOn(*at)) { return body; }
            }
            return nullptr;
        }

        bool same(const std::vector<float>& a, const std::vector<float>& b)
        {
            // Not exactly: the place of a child in its body is computed from two that both move.
            return std::ranges::equal(a, b, [](float x, float y) { return std::fabs(x - y) <= 1.0e-4f * std::max(1.0f, std::fabs(x)); });
        }
        bool samePlace(const Studio::WorldTransform& a, const Studio::WorldTransform& b)
        {
            return a.position.x == b.position.x && a.position.y == b.position.y && a.position.z == b.position.z && a.rotation == b.rotation;
        }
        bool sameVector(const Vector3& a, const Vector3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

        void add(World::Touches& touches, const Uuid& one, const Uuid& other, const World::Touch& touch)
        {
            // The normal points at the first of the pair.
            const bool turned = other < one;
            World::Touch kept = touch;
            if (turned) { kept.normal = -kept.normal; }
            const auto [at, isNew] = touches.try_emplace(turned ? std::pair{other, one} : std::pair{one, other}, kept);
            if (!isNew && at->second.trigger && !kept.trigger) { at->second = kept; }
        }
    }

    struct Physics::Impl final : JPH::ContactListener
    {
        struct Surface { Uuid entity; bool trigger; float friction; float bounciness; std::string layer; };
        struct Pose { Vector3 position; Quaternion rotation; };
        struct Record
        {
            Uuid entity;
            JPH::BodyID body;
            bool dynamic = false;
            bool carried = false;  ///< A wall that the last step moved.
            int depth = 0;         ///< Entities above it.
            std::vector<float> made;  ///< What the shape and the settings were made from.
            std::vector<Surface> surfaces;
            Studio::WorldTransform place;  ///< The entity's, as Jolt knows it.
            Vector3 velocity, angularVelocity;
            std::uint64_t seen = 0;
            Pose before, after, shown;  ///< Round the last step, under its parent; and what the transform has now.
            bool between = false;       ///< The transform has `shown`.
            bool stepped = false;
        };

        explicit Impl(World& of) : world(of), flat(!of.isYUp()), metres(flat ? 1.0f / kPixelsPerMetre : 1.0f), jobs(JPH::cMaxPhysicsJobs)
        {
            system.Init(65536, 0, 65536, 16384, layers, layerTrees, layerPairs);
            JPH::PhysicsSettings settings;
            settings.mPenetrationSlop = 0.005f;
            settings.mSpeculativeContactDistance = 0.01f;
            system.SetPhysicsSettings(settings);
            system.SetContactListener(this);
        }
        ~Impl() override
        {
            for (auto& [id, record] : records) { remove(*record); }
        }

        void remove(Record& record)
        {
            if (record.body.IsInvalid()) { return; }
            JPH::BodyInterface& bodies = system.GetBodyInterface();
            wakeAround(record.body);
            bodies.RemoveBody(record.body);
            bodies.DestroyBody(record.body);
            record.body = {};
        }

        /** @brief What rested on a body that moves away or disappears must notice. */
        void wakeAround(const JPH::BodyID& body)
        {
            JPH::AABox bounds = system.GetBodyInterface().GetTransformedShape(body).GetWorldSpaceBounds();
            bounds.ExpandBy(JPH::Vec3::sReplicate(0.05f));
            system.GetBodyInterface().ActivateBodiesInAABox(bounds, {}, {});
        }

        void create(Record& record, const std::vector<Collider*>& colliders, const RigidBody* rigid, const Place& at, std::vector<float> made)
        {
            remove(record);
            record.made = std::move(made);
            JPH::StaticCompoundShapeSettings parts;
            bool edges = false;
            for (std::size_t i = 0; i < colliders.size(); ++i)
            {
                const Studio::WorldTransform transform = colliders[i]->transform().world();
                edges = edges || dynamic_cast<const TilemapCollider*>(colliders[i]) != nullptr;
                for (const Piece& piece : piecesOf(*colliders[i], transform.scale, metres, flat, !flat, rigid != nullptr))
                {
                    edges = edges || piece.size.hollow;
                    const Place middle = relative(piece, colliders[i]->entity().id() == record.entity, transform, at);
                    parts.AddShape(middle.position, middle.rotation, piece.size.make(), static_cast<JPH::uint32>(i + 1));
                }
            }
            if (parts.mSubShapes.empty() && rigid == nullptr) { return; }  // A map without tiles, a model that is not there.
            // Something without a shape falls too, through everything.
            if (parts.mSubShapes.empty()) { parts.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), new JPH::SphereShape{0.05f}); }

            JPH::ShapeRefC whole;
            if (parts.mSubShapes.size() == 1)
            {
                const auto& only = parts.mSubShapes[0];
                JPH::Ref<JPH::Shape> alone = only.mPosition.IsNearZero() && only.mRotation.IsClose(JPH::Quat::sIdentity())
                                                 ? const_cast<JPH::Shape*>(only.mShapePtr.GetPtr())  // Made above, for this body.
                                                 : new JPH::RotatedTranslatedShape{only.mPosition, only.mRotation, only.mShapePtr};
                alone->SetUserData(only.mUserData);
                whole = alone;
            }
            else if (const auto result = parts.Create(); result.IsValid()) { whole = result.Get(); }
            else
            {
                world.log(LogLevel::Error, "The colliders of an entity make no body: " + std::string{result.GetError().c_str()});
                return;
            }

            JPH::BodyCreationSettings settings{whole, at.position, at.rotation, rigid != nullptr ? JPH::EMotionType::Dynamic : JPH::EMotionType::Static,
                                               rigid != nullptr ? kMoving : kFixed};
            settings.mAllowDynamicOrKinematic = true;
            settings.mEnhancedInternalEdgeRemoval = edges;  // Nothing may stumble where two areas meet.
            settings.mUserData = reinterpret_cast<JPH::uint64>(&record);
            if (rigid != nullptr)
            {
                using Free = JPH::EAllowedDOFs;
                settings.mAllowedDOFs = flat ? Free::TranslationX | Free::TranslationY : Free::TranslationX | Free::TranslationY | Free::TranslationZ;
                if (!rigid->freezeRotation) { settings.mAllowedDOFs |= flat ? Free::RotationZ : Free::RotationX | Free::RotationY | Free::RotationZ; }
                settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
                settings.mMassPropertiesOverride.mMass = std::max(kSmallest, rigid->mass);
                settings.mGravityFactor = rigid->gravityScale;
                settings.mLinearDamping = std::max(0.0f, rigid->drag);
                settings.mAngularDamping = std::max(0.0f, rigid->angularDrag);
                settings.mMotionQuality = rigid->continuous ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
                settings.mLinearVelocity = toJolt(rigid->velocity) * metres;
                settings.mAngularVelocity = toJolt(rigid->angularVelocity);
                record.velocity = rigid->velocity;
                record.angularVelocity = rigid->angularVelocity;
            }
            else
            {
                // Triangles have no inside to weigh, and a wall is never asked.
                settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
                settings.mMassPropertiesOverride.mMass = 1.0f;
                settings.mMassPropertiesOverride.mInertia = JPH::Mat44::sIdentity();
            }
            record.dynamic = rigid != nullptr;
            record.body = system.GetBodyInterface().CreateAndAddBody(settings, JPH::EActivation::Activate);
            if (record.body.IsInvalid() && !std::exchange(toldFull, true))
            {
                world.log(LogLevel::Error, "There are too many colliders; the rest stops nothing.");
            }
        }

        /** @brief A piece's middle as its body sees it. Exact for those on the body's own entity, which are most. */
        Place relative(const Piece& piece, bool own, const Studio::WorldTransform& transform, const Place& body) const
        {
            if (own) { return middleOf(piece, {}, transform.scale, metres, flat); }
            const Place middle = middleOf(piece, placeOf(transform, metres, flat), transform.scale, metres, flat);
            const JPH::Quat back = body.rotation.Conjugated();
            return {back * (middle.position - body.position), (back * middle.rotation).Normalized()};
        }

        const std::string& layerOf(const Collider& collider, const RigidBody* rigid) const
        {
            return world.layerOf(rigid != nullptr && collider.entity().get<Layer>() == nullptr ? rigid->entity() : collider.entity());
        }

        std::vector<float> ingredients(const std::vector<Collider*>& colliders, const RigidBody* rigid, const Uuid& owner, const Place& at) const
        {
            std::vector<float> made{static_cast<float>(world.separations_)};
            const auto put = [&](JPH::Vec3Arg v) { made.insert(made.end(), {v.GetX(), v.GetY(), v.GetZ()}); };
            for (const Collider* collider : colliders)
            {
                const Studio::WorldTransform transform = collider->transform().world();
                if (!world.separateLayers_.empty())
                {
                    made.push_back(static_cast<float>(std::hash<std::string>{}(layerOf(*collider, rigid)) % 1000003));
                }
                for (const Piece& piece : piecesOf(*collider, transform.scale, metres, flat, !flat, rigid != nullptr))
                {
                    const Place middle = relative(piece, collider->entity().id() == owner, transform, at);
                    made.push_back(static_cast<float>(piece.size.kind));
                    made.push_back(piece.size.model != nullptr ? static_cast<float>(piece.size.model->number) : 0.0f);
                    put(piece.size.half);
                    put(middle.position);
                    const JPH::Quat q = middle.rotation.EnsureWPositive();
                    made.insert(made.end(), {q.GetX(), q.GetY(), q.GetZ(), q.GetW()});
                }
            }
            if (rigid != nullptr)
            {
                made.insert(made.end(), {rigid->mass, rigid->gravityScale, rigid->drag, rigid->angularDrag,
                                         rigid->freezeRotation ? 1.0f : 0.0f, rigid->continuous ? 1.0f : 0.0f, 1.0f});
            }
            return made;
        }

        /** @brief Tells Jolt what the world has become. @param seconds Until the next step ends; 0 only looks. */
        void sync(float seconds)
        {
            ++pass;
            struct Owner { Entity* entity; RigidBody* rigid; std::vector<Collider*> colliders; };
            std::vector<Owner> owners;
            std::unordered_map<const Entity*, std::size_t> index;
            const auto ownerOf = [&](Entity& entity, RigidBody* rigid) -> Owner& {
                const auto [at, isNew] = index.try_emplace(&entity, owners.size());
                if (isNew) { owners.push_back({&entity, rigid, {}}); }
                return owners[at->second];
            };
            for (Entity* entity : world.entities())
            {
                if (!entity->isActive()) { continue; }
                if (RigidBody* own = bodyOn(*entity)) { (void)ownerOf(*entity, own); }
                for (const std::unique_ptr<Component>& component : entity->components())
                {
                    auto* collider = dynamic_cast<Collider*>(component.get());
                    if (collider == nullptr || !collider->isActive()) { continue; }
                    RigidBody* rigid = bodyAbove(*entity);
                    ownerOf(rigid != nullptr ? rigid->entity() : *entity, rigid).colliders.push_back(collider);
                }
            }

            JPH::BodyInterface& bodies = system.GetBodyInterface();
            for (const Owner& owner : owners)
            {
                std::unique_ptr<Record>& slot = records[owner.entity->id()];
                const bool isNew = slot == nullptr;
                if (isNew) { slot = std::make_unique<Record>(); slot->entity = owner.entity->id(); }
                Record& record = *slot;
                record.seen = pass;
                record.depth = 0;
                for (const Entity* above = owner.entity->parent(); above != nullptr; above = above->parent()) { ++record.depth; }
                record.surfaces.clear();
                for (const Collider* collider : owner.colliders)
                {
                    record.surfaces.push_back({collider->entity().id(), collider->trigger, std::max(0.0f, collider->friction), std::clamp(collider->bounciness, 0.0f, 1.0f), layerOf(*collider, owner.rigid)});
                }

                const Studio::WorldTransform transform = owner.entity->transform().world();
                const Place at = placeOf(transform, metres, flat);
                std::vector<float> made = ingredients(owner.colliders, owner.rigid, record.entity, at);
                if (isNew || !same(record.made, made))
                {
                    create(record, owner.colliders, owner.rigid, at, std::move(made));
                    record.place = transform;
                    record.carried = false;
                    continue;
                }
                if (record.body.IsInvalid()) { continue; }

                const bool moved = !samePlace(record.place, transform);
                if (moved) { wakeAround(record.body); }
                if (record.dynamic)
                {
                    if (moved) { bodies.SetPositionAndRotation(record.body, at.position, at.rotation, JPH::EActivation::Activate); }
                }
                else if (moved && seconds > 0.0f && (at.position - bodies.GetPosition(record.body)).Length() < 1.0f)
                {
                    // A wall that moves takes along what stands on it and pushes what is in its way.
                    if (!record.carried) { bodies.SetMotionType(record.body, JPH::EMotionType::Kinematic, JPH::EActivation::Activate); }
                    bodies.MoveKinematic(record.body, at.position, at.rotation, seconds);
                    record.carried = true;
                }
                else if (moved || record.carried)
                {
                    if (record.carried) { bodies.SetLinearAndAngularVelocity(record.body, JPH::Vec3::sZero(), JPH::Vec3::sZero()); }
                    if (moved) { bodies.SetPositionAndRotation(record.body, at.position, at.rotation, JPH::EActivation::DontActivate); }
                    bodies.SetMotionType(record.body, JPH::EMotionType::Static, JPH::EActivation::DontActivate);
                    record.carried = false;
                }
                record.place = transform;
            }
            std::erase_if(records, [&](auto& item) {
                if (item.second->seen == pass) { return false; }
                remove(*item.second);
                return true;
            });
        }

        void step(float seconds)
        {
            sync(seconds);
            JPH::BodyInterface& bodies = system.GetBodyInterface();
            const JPH::Vec3 gravity = toJolt(world.gravity()) * metres;
            const bool otherGravity = !gravity.IsClose(system.GetGravity());
            if (otherGravity) { system.SetGravity(gravity); }

            std::vector<std::pair<Record*, RigidBody*>> moving;
            for (auto& [id, record] : records)
            {
                if (!record->dynamic || record->body.IsInvalid()) { continue; }
                RigidBody* rigid = bodyOn(*world.find(id));
                if (rigid == nullptr) { continue; }
                moving.emplace_back(record.get(), rigid);
                if (otherGravity) { bodies.ActivateBody(record->body); }
                if (!sameVector(rigid->velocity, record->velocity)) { bodies.SetLinearVelocity(record->body, toJolt(rigid->velocity) * metres); }
                if (!sameVector(rigid->angularVelocity, record->angularVelocity)) { bodies.SetAngularVelocity(record->body, toJolt(rigid->angularVelocity)); }
                if (!sameVector(rigid->force_, {})) { bodies.AddForce(record->body, toJolt(rigid->force_) * metres); }
                rigid->force_ = {};
                record->before = {rigid->transform().position, rigid->transform().rotation};
            }

            const World::Touches before = std::exchange(touching, {});
            const JPH::EPhysicsUpdateError wrong = system.Update(seconds, std::max(1, static_cast<int>(std::ceil(seconds * 60.0f - 0.01f))), &memory, &jobs);
            if (wrong != JPH::EPhysicsUpdateError::None && !std::exchange(toldFull, true))
            {
                world.log(LogLevel::Error, "Too many things touch each other at once; some pass through.");
            }

            // A body at rest falls asleep and Jolt says no more of it, though it touches what it touched.
            const auto awake = [&](const Record& record) { return bodies.IsActive(record.body); };
            for (const auto& [pair, touch] : before)
            {
                const auto a = records.find(pair.first), b = records.find(pair.second);
                if (a == records.end() || b == records.end() || a->second->body.IsInvalid() || b->second->body.IsInvalid()) { continue; }
                if (!awake(*a->second) && !awake(*b->second)) { touching.try_emplace(pair, touch); }
            }

            // Parents first: where a child is written depends on where its parent is.
            std::ranges::stable_sort(moving, {}, [](const auto& item) { return item.first->depth; });
            for (const auto& [record, rigid] : moving)
            {
                const bool active = awake(*record);
                if (!active && record->depth == 0 && sameVector(rigid->velocity, {}) && sameVector(rigid->angularVelocity, {})) { continue; }
                JPH::Vec3 position;
                JPH::Quat rotation;
                bodies.GetPositionAndRotation(record->body, position, rotation);
                Transform& transform = rigid->transform();
                Studio::WorldTransform to = transform.world();
                const float depth = to.position.z;
                to.position = fromJolt(position / metres);
                to.rotation = fromJolt(rotation);
                if (flat) { to.position.z = depth; }
                if (const Entity* parent = rigid->entity().parent()) { to = Studio::localTransformUnder(to, parent->transform().world()); }
                transform.position = to.position;
                transform.rotation = normalizeRotation(to.rotation);
                record->place = transform.world();
                rigid->velocity = record->velocity = active ? fromJolt(bodies.GetLinearVelocity(record->body) / metres) : Vector3{};
                rigid->angularVelocity = record->angularVelocity = active ? fromJolt(bodies.GetAngularVelocity(record->body)) : Vector3{};
            }

            for (const auto& [record, rigid] : moving)
            {
                record->after = {rigid->transform().position, rigid->transform().rotation};
                record->stepped = true;
            }

            const Vector3 up{0.0f, flat ? -1.0f : 1.0f, 0.0f};
            for (const auto& [record, rigid] : moving) { rigid->onGround_ = false; }
            for (const auto& [pair, touch] : touching)
            {
                if (touch.trigger) { continue; }
                const float upwards = dot(touch.normal, up);  // Of what holds the first.
                if (std::fabs(upwards) < 0.6f) { continue; }
                const Entity* held = world.find(upwards > 0.0f ? pair.first : pair.second);
                if (RigidBody* rigid = held != nullptr ? bodyOn(*held) : nullptr) { rigid->onGround_ = true; }
            }
        }

        void settle()
        {
            for (auto& [id, record] : records)
            {
                if (!std::exchange(record->between, false)) { continue; }
                Entity* entity = world.find(id);
                if (entity == nullptr) { continue; }
                Transform& at = entity->transform();
                const bool stays = sameVector(at.position, record->shown.position), faces = at.rotation == record->shown.rotation;
                if (stays) { at.position = record->after.position; }
                if (faces) { at.rotation = record->after.rotation; }
                if (!stays || !faces) { record->stepped = false; }  // Somebody put it elsewhere, and not by way of anything.
            }
        }

        void showBetweenSteps(float share)
        {
            for (auto& [id, record] : records)
            {
                if (!record->dynamic || !record->stepped) { continue; }
                Entity* entity = world.find(id);
                const RigidBody* rigid = entity != nullptr ? bodyOn(*entity) : nullptr;
                if (rigid == nullptr || !rigid->smooth) { continue; }
                Transform& at = entity->transform();
                record->shown = {record->before.position + (record->after.position - record->before.position) * share, Studio::slerp(record->before.rotation, record->after.rotation, share)};
                at.position = record->shown.position;
                at.rotation = record->shown.rotation;
                record->between = true;
            }
        }

        std::optional<RayHit> raycast(const Vector3& from, const Vector3& direction, float maximumDistance, const Entity* ignore)
        {
            if (pass == 0) { sync(0.0f); }
            Vector3 start = from, along = direction;
            if (flat) { start.z = 0; along.z = 0; }
            along = normalize(along);
            if (!(length(along) > 0.0f) || !(maximumDistance > 0.0f)) { return std::nullopt; }
            const JPH::RRayCast ray{toJolt(start) * metres, toJolt(along) * (maximumDistance * metres)};
            JPH::RayCastSettings settings;
            settings.mTreatConvexAsSolid = false;
            JPH::AllHitCollisionCollector<JPH::CastRayCollector> hits;
            system.GetNarrowPhaseQuery().CastRay(ray, settings, hits);
            hits.Sort();
            for (const JPH::RayCastResult& hit : hits.mHits)
            {
                const JPH::BodyLockRead lock{system.GetBodyLockInterface(), hit.mBodyID};
                if (!lock.Succeeded()) { continue; }
                const Record& record = recordOf(lock.GetBody());
                const Surface* surface = surfaceOf(lock.GetBody(), hit.mSubShapeID2);
                if (surface == nullptr || surface->trigger) { continue; }
                if (ignore != nullptr && (record.entity == ignore->id() || surface->entity == ignore->id())) { continue; }
                Entity* entity = world.find(record.entity);
                if (entity == nullptr) { continue; }
                const JPH::Vec3 point = ray.GetPointOnRay(hit.mFraction);
                return RayHit{entity, fromJolt(point / metres), fromJolt(lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, point)), hit.mFraction * maximumDistance};
            }
            return std::nullopt;
        }

        static const Record& recordOf(const JPH::Body& body) { return *reinterpret_cast<const Record*>(body.GetUserData()); }
        /** @brief Null for the shape of a body that has none. */
        static const Surface* surfaceOf(const JPH::Body& body, const JPH::SubShapeID& part)
        {
            JPH::uint64 number = body.GetShape()->GetUserData();
            if (body.GetShape()->GetSubType() == JPH::EShapeSubType::StaticCompound)
            {
                const auto& parts = *static_cast<const JPH::StaticCompoundShape*>(body.GetShape());
                JPH::SubShapeID within;
                number = parts.GetCompoundUserData(parts.GetSubShapeIndexFromID(part, within));
            }
            const Record& record = recordOf(body);
            return number >= 1 && number <= record.surfaces.size() ? &record.surfaces[number - 1] : nullptr;
        }

        JPH::ValidateResult OnContactValidate(const JPH::Body& a, const JPH::Body& b, JPH::RVec3Arg, const JPH::CollideShapeResult& where) override
        {
            if (recordOf(a).surfaces.empty() || recordOf(b).surfaces.empty()) { return JPH::ValidateResult::RejectAllContactsForThisBodyPair; }
            if (world.separateLayers_.empty()) { return JPH::ValidateResult::AcceptAllContactsForThisBodyPair; }
            const Surface* one = surfaceOf(a, where.mSubShapeID1);
            const Surface* other = surfaceOf(b, where.mSubShapeID2);
            return one != nullptr && other != nullptr && world.layersCollide(one->layer, other->layer) ? JPH::ValidateResult::AcceptContact : JPH::ValidateResult::RejectContact;
        }
        void OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) override
        {
            const Surface* one = surfaceOf(a, manifold.mSubShapeID1);
            const Surface* other = surfaceOf(b, manifold.mSubShapeID2);
            if (one == nullptr || other == nullptr) { settings.mIsSensor = true; return; }
            settings.mCombinedFriction = std::sqrt(one->friction * other->friction);
            settings.mCombinedRestitution = std::max(one->bounciness, other->bounciness);
            settings.mIsSensor = one->trigger || other->trigger;
            // Jolt reports things that will touch soon, too. For a push that is right; a trigger waits.
            if (settings.mIsSensor && manifold.mPenetrationDepth < 0.0f) { return; }
            add(touching, recordOf(a).entity, recordOf(b).entity,
                {fromJolt(manifold.GetWorldSpaceContactPointOn1(0) / metres), -fromJolt(manifold.mWorldSpaceNormal), settings.mIsSensor});
        }
        void OnContactPersisted(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) override
        {
            OnContactAdded(a, b, manifold, settings);
        }

        World& world;
        const bool flat;
        const float metres;  ///< In one unit of the scene.
        Layers layers;
        LayerTrees layerTrees;
        LayerPairs layerPairs;
        JPH::TempAllocatorImplWithMallocFallback memory{4 * 1024 * 1024};
        // One thread: the same steps give the same game, and the callbacks above need no locks.
        JPH::JobSystemSingleThreaded jobs;
        JPH::PhysicsSystem system;
        std::unordered_map<Uuid, std::unique_ptr<Record>> records;
        World::Touches touching;
        std::uint64_t pass = 0;
        bool toldFull = false;
    };

    Physics::Physics(World& world)
    {
        prepareJolt();
        impl_ = std::make_unique<Impl>(world);
    }
    Physics::~Physics() = default;
    void Physics::step(float seconds) { impl_->step(seconds); }
    void Physics::settle() { impl_->settle(); }
    void Physics::showBetweenSteps(float share) { impl_->showBetweenSteps(share); }
    const World::Touches& Physics::touches() const { return impl_->touching; }
    std::optional<RayHit> Physics::raycast(const Vector3& from, const Vector3& direction, float maximumDistance, const Entity* ignore)
    {
        return impl_->raycast(from, direction, maximumDistance, ignore);
    }

    ModelShapes::ModelShapes(bool yUp) : yUp_(yUp) {}
    ModelShapes::~ModelShapes() = default;

    const ModelShapes::Shape* ModelShapes::get(const Studio::MeshData* model, Kind kind)
    {
        if (model == nullptr) { return nullptr; }
        const auto first = std::ranges::find_if(model->parts, [](const Studio::MeshPart& part) { return !part.indices.empty(); });
        if (first == model->parts.end()) { return nullptr; }
        std::unique_ptr<Shape>& slot = shapes_[{model, kind}];
        if (slot != nullptr && slot->madeFrom == first->vertices.data()) { return slot->shape != nullptr ? slot.get() : nullptr; }
        static int numbers = 0;
        slot = std::make_unique<Shape>();
        slot->madeFrom = first->vertices.data();
        slot->number = ++numbers;
        prepareJolt();

        // An imported model has Y down; whose scene has it up, sees it mirrored, and the triangles turn round.
        const float y = yUp_ ? -1.0f : 1.0f;
        JPH::VertexList points;
        JPH::IndexedTriangleList triangles;
        JPH::AABox bounds;
        for (const Studio::MeshPart& part : model->parts)
        {
            const auto from = static_cast<JPH::uint32>(points.size());
            for (const Studio::MeshVertex& vertex : part.vertices)
            {
                points.emplace_back(vertex.position.x, vertex.position.y * y, vertex.position.z);
                bounds.Encapsulate(JPH::Vec3{points.back()});
            }
            for (std::size_t i = 0; i + 2 < part.indices.size(); i += 3)
            {
                const JPH::uint32 a = from + part.indices[i], b = from + part.indices[i + 1], c = from + part.indices[i + 2];
                triangles.emplace_back(a, yUp_ ? c : b, yUp_ ? b : c, 0u);
            }
        }

        const auto edge = [&](JPH::Vec3Arg a, JPH::Vec3Arg b) { slot->outline.emplace_back(fromJolt(a), fromJolt(b)); };
        const auto asBox = [&] {
            slot->outline.clear();
            std::array<JPH::Vec3, 8> corners;
            for (JPH::uint i = 0; i < 8; ++i) { corners[i] = {((i & 1) != 0 ? bounds.mMax : bounds.mMin).GetX(), ((i & 2) != 0 ? bounds.mMax : bounds.mMin).GetY(), ((i & 4) != 0 ? bounds.mMax : bounds.mMin).GetZ()}; }
            for (JPH::uint i = 0; i < 8; ++i) { for (const JPH::uint bit : {1u, 2u, 4u}) { if ((i & bit) == 0) { edge(corners[i], corners[i | bit]); } } }
        };
        if (kind == Kind::Triangles)
        {
            constexpr std::size_t kMostEdges = 6000;
            std::set<std::pair<JPH::uint32, JPH::uint32>> edges;
            for (const JPH::IndexedTriangle& t : triangles)
            {
                for (int i = 0; i < 3 && edges.size() <= kMostEdges; ++i) { edges.insert(std::minmax(t.mIdx[i], t.mIdx[(i + 1) % 3])); }
            }
            if (edges.size() > kMostEdges) { asBox(); }
            else { for (const auto& [a, b] : edges) { edge(JPH::Vec3{points[a]}, JPH::Vec3{points[b]}); } }
            JPH::MeshShapeSettings settings{std::move(points), std::move(triangles)};
            if (const auto result = settings.Create(); result.IsValid()) { slot->shape = result.Get(); }
            return slot->shape != nullptr ? slot.get() : nullptr;
        }

        JPH::Array<JPH::Vec3> all;
        for (const JPH::Float3& point : points)
        {
            const JPH::Vec3 at{point};
            if (kind == Kind::Hull) { all.push_back(at); continue; }
            all.push_back({at.GetX(), at.GetY(), -1.0f});
            all.push_back({at.GetX(), at.GetY(), 1.0f});
        }
        const JPH::ConvexHullShapeSettings settings{all, 0.02f * bounds.GetExtent().ReduceMin()};
        if (const auto result = settings.Create(); result.IsValid())
        {
            slot->shape = result.Get();
            const auto& hull = *static_cast<const JPH::ConvexHullShape*>(slot->shape.GetPtr());
            for (JPH::uint face = 0; face < hull.GetNumFaces(); ++face)
            {
                std::array<JPH::uint, 256> around{};
                const JPH::uint count = hull.GetFaceVertices(face, 256, around.data());
                for (JPH::uint i = 0; i < count; ++i)
                {
                    const JPH::uint a = around[i], b = around[(i + 1) % count];
                    if (a < b) { edge(hull.GetPoint(a) + hull.GetCenterOfMass(), hull.GetPoint(b) + hull.GetCenterOfMass()); }
                }
            }
            return slot.get();
        }
        // Something without a thickness, such as a sheet of paper.
        const JPH::Vec3 half = JPH::Vec3::sMax(bounds.GetExtent(), JPH::Vec3::sReplicate(std::max(kSmallest, 0.005f * bounds.GetExtent().ReduceMax())));
        bounds = {bounds.GetCenter() - half, bounds.GetCenter() + half};
        slot->shape = new JPH::RotatedTranslatedShape{bounds.GetCenter(), JPH::Quat::sIdentity(), new JPH::BoxShape{half, 0.0f}};
        asBox();
        return slot.get();
    }

    const std::vector<std::pair<Vector3, Vector3>>& ModelShapes::outline(const Studio::MeshData* model, Kind kind)
    {
        static const std::vector<std::pair<Vector3, Vector3>> kNone;
        const Shape* shape = get(model, kind);
        return shape != nullptr ? shape->outline : kNone;
    }

    const std::vector<std::pair<Vector3, Vector3>>& ModelCollider::outline() const
    {
        static const std::vector<std::pair<Vector3, Vector3>> kNone;
        const ModelShapes::Shape* shape = shapeOf(*this, !entity().world().isYUp(), bodyAbove(entity()) != nullptr);
        return shape != nullptr ? shape->outline : kNone;
    }

    void findOverlaps(World& world, World::Touches& into)
    {
        struct Solid
        {
            JPH::AABox bounds;
            bool upright;  ///< The bounds are the shape.
            ShapeSize size;
            Place middle;
            const Collider* collider;
        };
        const float metres = world.isYUp() ? 1.0f : 1.0f / kPixelsPerMetre;
        std::vector<Solid> solids;
        world.each<Collider>([&](Collider& collider) {
            if (bodyAbove(collider.entity()) != nullptr) { return; }
            const Studio::WorldTransform transform = collider.transform().world();
            const Place at = placeOf(transform, metres, false);
            for (const Piece& piece : piecesOf(collider, transform.scale, metres, false, world.isYUp(), false))
            {
                Solid solid;
                solid.collider = &collider;
                solid.size = piece.size;
                solid.middle = middleOf(piece, at, transform.scale, metres, false);
                if (piece.size.kind == ShapeSize::Model)
                {
                    const JPH::Ref<JPH::Shape> shape = piece.size.make();
                    solid.upright = false;
                    solid.bounds = shape->GetWorldSpaceBounds(JPH::Mat44::sRotationTranslation(solid.middle.rotation, solid.middle.position).PreTranslated(shape->GetCenterOfMass()), JPH::Vec3::sOne());
                    solids.push_back(solid);
                    continue;
                }
                const JPH::Mat44 turn = JPH::Mat44::sRotation(solid.middle.rotation);
                JPH::Vec3 extent;
                if (solid.size.kind == ShapeSize::Box)
                {
                    extent = turn.GetAxisX().Abs() * solid.size.half.GetX() + turn.GetAxisY().Abs() * solid.size.half.GetY() + turn.GetAxisZ().Abs() * solid.size.half.GetZ();
                }
                else { extent = JPH::Vec3::sReplicate(solid.size.half.GetX()) + turn.GetAxisY().Abs() * solid.size.half.GetY(); }
                solid.upright = solid.size.kind == ShapeSize::Box && std::fabs(solid.middle.rotation.GetW()) > 0.9999999f;
                solid.bounds = {solid.middle.position - extent, solid.middle.position + extent};
                solids.push_back(solid);
            }
        });

        std::ranges::sort(solids, {}, [](const Solid& solid) { return solid.bounds.mMin.GetX(); });
        for (std::size_t i = 0; i < solids.size(); ++i)
        {
            const Solid& a = solids[i];
            for (std::size_t j = i + 1; j < solids.size() && solids[j].bounds.mMin.GetX() < a.bounds.mMax.GetX(); ++j)
            {
                const Solid& b = solids[j];
                const Entity& one = a.collider->entity();
                const Entity& other = b.collider->entity();
                if (&one == &other || (a.size.hollow && b.size.hollow) || !world.layersCollide(world.layerOf(one), world.layerOf(other))) { continue; }
                const JPH::Vec3 low = JPH::Vec3::sMax(a.bounds.mMin, b.bounds.mMin), high = JPH::Vec3::sMin(a.bounds.mMax, b.bounds.mMax);
                const JPH::Vec3 shared = high - low;
                if (shared.ReduceMin() <= 0.0f) { continue; }

                World::Touch touch;
                touch.trigger = a.collider->trigger || b.collider->trigger;
                if (a.upright && b.upright)
                {
                    const int axis = shared.GetLowestComponentIndex();
                    JPH::Vec3 normal = JPH::Vec3::sZero();
                    normal.SetComponent(static_cast<JPH::uint>(axis), a.middle.position[static_cast<JPH::uint>(axis)] < b.middle.position[static_cast<JPH::uint>(axis)] ? -1.0f : 1.0f);
                    touch.normal = fromJolt(normal);
                    touch.point = fromJolt((low + high) * (0.5f / metres));
                }
                else
                {
                    prepareJolt();
                    JPH::ClosestHitCollisionCollector<JPH::CollideShapeCollector> deepest;
                    const JPH::Ref<JPH::Shape> first = a.size.make(), second = b.size.make();
                    JPH::CollisionDispatch::sCollideShapeVsShape(
                        first, second, JPH::Vec3::sOne(), JPH::Vec3::sOne(),
                        JPH::Mat44::sRotationTranslation(a.middle.rotation, a.middle.position).PreTranslated(first->GetCenterOfMass()),
                        JPH::Mat44::sRotationTranslation(b.middle.rotation, b.middle.position).PreTranslated(second->GetCenterOfMass()),
                        {}, {}, {}, deepest);
                    if (!deepest.HadHit() || deepest.mHit.mPenetrationDepth <= 1.0e-5f) { continue; }
                    touch.normal = fromJolt(-deepest.mHit.mPenetrationAxis.NormalizedOr(JPH::Vec3::sAxisY()));
                    touch.point = fromJolt(deepest.mHit.mContactPointOn1 / metres);
                }
                add(into, one.id(), other.id(), touch);
            }
        }
    }
}
