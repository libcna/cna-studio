// SPDX-License-Identifier: MS-PL
#include "Physics.hpp"

#include "CNA/Gameplay/Components.hpp"

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>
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
            if (shown == nullptr && !collider.model.isSet()) { return nullptr; }
            World& world = collider.entity().world();
            using Kind = ModelShapes::Kind;
            return world.modelShapes().get(world.model(collider.model.isSet() ? collider.model : shown->model), flat ? Kind::Silhouette : needsHull(collider, moves) ? Kind::Hull : Kind::Triangles);
        }

        /** @brief One of the shapes a collider consists of, and where in its entity, before the scale. */
        struct Piece
        {
            ShapeSize size;
            Vector3 center;
        };

        std::vector<Piece> piecesOf(const Collider& collider, const Vector3& scale, float metres, bool flat, bool yUp, bool moves)
        {
            if (const auto* shown = componentAs<ModelCollider>(const_cast<Collider*>(&collider)))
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
            if (const auto* tiles = componentAs<TilemapCollider>(const_cast<Collider*>(&collider)))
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
            if (const auto* sphere = componentAs<SphereCollider>(const_cast<Collider*>(&collider)))
            {
                size.kind = ShapeSize::Sphere;
                size.half = {length(sphere->radius, across), 0, 0};
            }
            else if (const auto* capsule = componentAs<CapsuleCollider>(const_cast<Collider*>(&collider)))
            {
                size.kind = ShapeSize::Capsule;
                const float radius = length(capsule->radius, flat ? s.x : std::max(s.x, s.z));
                size.half = {radius, std::max(0.0f, length(capsule->height, s.y) * 0.5f - radius), 0};
            }
            else if (const auto* box = componentAs<BoxCollider>(const_cast<Collider*>(&collider)))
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
                if (auto* body = componentAs<RigidBody>(component.get()); body != nullptr && body->isActive()) { return body; }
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

        /** @brief Null without a body to drive. */
        Vehicle* vehicleOn(const Entity& entity)
        {
            Vehicle* vehicle = entity.get<Vehicle>();
            return vehicle != nullptr && vehicle->isActive() && bodyOn(entity) != nullptr ? vehicle : nullptr;
        }
        /** @brief Whether the entity turns with a wheel, and so is no part of the body. */
        bool isOnWheel(const Entity& entity)
        {
            bool wheel = false;
            for (const Entity* at = &entity; at != nullptr; at = at->parent())
            {
                if (bodyOn(*at) != nullptr) { return wheel && vehicleOn(*at) != nullptr; }
                const Wheel* own = at->get<Wheel>();
                wheel = wheel || (own != nullptr && own->isActive());
            }
            return false;
        }

        /** @brief Null too where a body does the moving. */
        Character* characterOn(const Entity& entity)
        {
            Character* character = entity.get<Character>();
            return character != nullptr && character->isActive() && bodyAbove(entity) == nullptr ? character : nullptr;
        }

        bool same(const std::vector<float>& a, const std::vector<float>& b)
        {
            // Not exactly: sizes and places go through a few multiplications on the way here.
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

    struct Physics::Impl final : JPH::ContactListener, JPH::CharacterContactListener
    {
        struct Surface { Uuid entity; bool trigger; float friction; float bounciness; std::string layer; };
        struct Pose { Vector3 position; Quaternion rotation; };
        /** @brief What shows an entity between two steps. */
        struct Motion
        {
            Pose before, after, shown;  ///< Round the last step, under its parent; and what the transform has now.
            bool between = false;       ///< The transform has `shown`.
            bool stepped = false;

            void settle(Transform& at)
            {
                if (!std::exchange(between, false)) { return; }
                const bool stays = sameVector(at.position, shown.position), faces = at.rotation == shown.rotation;
                if (stays) { at.position = after.position; }
                if (faces) { at.rotation = after.rotation; }
                if (!stays || !faces) { stepped = false; }  // Somebody put it elsewhere, and not by way of anything.
            }
            void show(Transform& at, float share)
            {
                if (!stepped) { return; }
                shown = {before.position + (after.position - before.position) * share, Studio::slerp(before.rotation, after.rotation, share)};
                at.position = shown.position;
                at.rotation = shown.rotation;
                between = true;
            }
        };
        struct Record : Motion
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
            JPH::Ref<JPH::CharacterVirtual> figure;  ///< Of a `Character`: what walks. The body only shows the others where it is.
            float rising = 0.0f;  ///< Metres per second, of its own.
            JPH::Vec3 drift = JPH::Vec3::sZero();  ///< What carried it when it left the ground.
        };

        /** @brief Where a joint holds a body, from the body's position. */
        struct Grip { JPH::Vec3 point = JPH::Vec3::sZero(), axis = JPH::Vec3::sAxisY(), normal = JPH::Vec3::sAxisX(); };
        struct Bond
        {
            JPH::Ref<JPH::TwoBodyConstraint> constraint;
            JPH::BodyID own, other;  ///< The other is invalid for the world itself.
            std::vector<float> asked;  ///< What the grips were made from; they stay when a body is made anew.
            std::vector<float> made;
            Uuid otherEntity;
            Grip ownGrip, otherGrip;
            float distance = 0.0f;
            bool collide = false;
            std::uint64_t seen = 0;
        };

        /** @brief A wheel as its body sees it, in metres. */
        struct Rest { Place place; float radius = 0.0f, width = 0.0f; };
        struct Rolling : Motion
        {
            Uuid entity;
            Rest rest;
            JPH::Ref<JPH::WheelSettingsWV> settings;
            float holds = 1.0f;  ///< The friction of the tyre with what is below it.
        };
        /** @brief How often the engine turns for one turn of the shaft: backwards, and the five gears. */
        static constexpr float kBackwards = 2.66f;
        static constexpr std::array<float, 5> kGears{2.66f, 1.78f, 1.3f, 1.0f, 0.74f};
        struct Drive
        {
            JPH::Ref<JPH::VehicleConstraint> constraint;
            JPH::BodyID body;
            std::vector<float> made;
            std::vector<Rolling> wheels;
            float topSpeed = 0.0f;  ///< In metres, as `braking`: a force for the whole vehicle.
            float braking = 0.0f;
            std::array<float, 4> driver{};  ///< Throttle, steering, brake and hand brake of the last step.
            int gear = 0;
            float shifting = 0.0f;  ///< Seconds until the clutch holds again.
            std::uint64_t seen = 0;
        };

        /** @brief Finds the ground below a wheel, and only what the vehicle would collide with. */
        class Tyres final : public JPH::VehicleCollisionTester
        {
        public:
            explicit Tyres(const Impl& impl) : JPH::VehicleCollisionTester(kMoving), impl_(impl) {}

            bool Collide(JPH::PhysicsSystem& system, const JPH::VehicleConstraint& vehicle, JPH::uint wheel, JPH::RVec3Arg from, JPH::Vec3Arg down, const JPH::BodyID& own,
                         JPH::Body*& body, JPH::SubShapeID& part, JPH::RVec3& point, JPH::Vec3& normal, float& length) const override
            {
                const JPH::WheelSettings& its = *vehicle.GetWheel(wheel)->GetSettings();
                const JPH::CylinderShape shape{its.mWidth * 0.5f, its.mRadius, 0.1f * std::min(its.mWidth, its.mRadius)};
                shape.SetEmbedded();
                JPH::RMat44 at = vehicle.GetWheelWorldTransform(wheel, JPH::Vec3::sAxisY(), JPH::Vec3::sAxisX());
                at.SetTranslation(from);
                const JPH::RShapeCast cast{&shape, JPH::Vec3::sOne(), at, down * its.mSuspensionMaxLength};
                JPH::ShapeCastSettings how;
                how.mUseShrunkenShapeAndConvexRadius = true;
                how.mReturnDeepestPoint = true;

                struct Nearest final : JPH::CastShapeCollector
                {
                    const Impl& impl;
                    const Record& vehicle;
                    JPH::Vec3 down;
                    JPH::ShapeCastResult found;
                    Nearest(const Impl& of, const Record& record, JPH::Vec3Arg way) : impl(of), vehicle(record), down(way) {}
                    void AddHit(const JPH::ShapeCastResult& hit) override
                    {
                        if (hit.GetEarlyOutFraction() >= GetEarlyOutFraction()) { return; }
                        const JPH::Body* met = impl.system.GetBodyLockInterfaceNoLock().TryGetBody(hit.mBodyID2);
                        const Surface* surface = met != nullptr ? surfaceOf(*met, hit.mSubShapeID2) : nullptr;
                        if (surface == nullptr || surface->trigger || impl.joined(vehicle.body, hit.mBodyID2)) { return; }
                        if (!impl.world.separateLayers_.empty() && !impl.world.layersCollide(impl.world.layerOf(*impl.world.find(vehicle.entity)), surface->layer)) { return; }
                        if (hit.mPenetrationAxis.Normalized().Dot(down) < 0.17f) { return; }  // A wall is not driven on.
                        found = hit;
                        UpdateEarlyOutFraction(hit.GetEarlyOutFraction());
                    }
                } nearest{impl_, recordOf(*vehicle.GetVehicleBody()), down};
                system.GetNarrowPhaseQueryNoLock().CastShape(cast, how, from, nearest, system.GetDefaultBroadPhaseLayerFilter(kMoving), system.GetDefaultLayerFilter(kMoving), JPH::IgnoreSingleBodyFilter{own});
                if (nearest.found.mBodyID2.IsInvalid()) { return false; }
                body = system.GetBodyLockInterfaceNoLock().TryGetBody(nearest.found.mBodyID2);
                part = nearest.found.mSubShapeID2;
                point = from + nearest.found.mContactPointOn2;
                normal = -nearest.found.mPenetrationAxis.Normalized();
                length = its.mSuspensionMaxLength * nearest.found.mFraction;
                return true;
            }
            /** @brief Only for wheels that are not looked at in every step, and all are. */
            void PredictContactProperties(JPH::PhysicsSystem&, const JPH::VehicleConstraint&, JPH::uint, JPH::RVec3Arg, JPH::Vec3Arg, const JPH::BodyID&, JPH::Body*&, JPH::SubShapeID&, JPH::RVec3&, JPH::Vec3&, float&) const override {}

        private:
            const Impl& impl_;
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
            for (auto& [id, bond] : bonds) { release(bond); }
            for (auto& [id, drive] : drives) { release(drive); }
            for (auto& [id, record] : records) { remove(*record); }
        }

        void release(Bond& bond)
        {
            if (bond.constraint == nullptr) { return; }
            system.RemoveConstraint(bond.constraint);
            bond.constraint = nullptr;
            for (const JPH::BodyID& body : {bond.own, bond.other})
            {
                if (body.IsInvalid()) { continue; }
                system.GetBodyInterface().InvalidateContactCache(body);
                if (system.GetBodyInterface().GetMotionType(body) == JPH::EMotionType::Dynamic) { system.GetBodyInterface().ActivateBody(body); }
            }
        }

        void release(Drive& drive)
        {
            if (drive.constraint == nullptr) { return; }
            system.RemoveStepListener(drive.constraint);
            system.RemoveConstraint(drive.constraint);
            drive.constraint = nullptr;
            system.GetBodyInterface().ActivateBody(drive.body);
        }

        void remove(Record& record)
        {
            if (record.body.IsInvalid()) { return; }
            JPH::BodyInterface& bodies = system.GetBodyInterface();
            for (auto& [id, bond] : bonds) { if (bond.own == record.body || bond.other == record.body) { release(bond); } }
            for (auto& [id, drive] : drives) { if (drive.body == record.body) { release(drive); } }
            wakeAround(record.body);
            bodies.RemoveBody(record.body);
            bodies.DestroyBody(record.body);
            record.body = {};
            record.figure = nullptr;
        }

        /** @brief What rested on a body that moves away or disappears must notice. */
        void wakeAround(const JPH::BodyID& body)
        {
            JPH::AABox bounds = system.GetBodyInterface().GetTransformedShape(body).GetWorldSpaceBounds();
            bounds.ExpandBy(JPH::Vec3::sReplicate(0.05f));
            system.GetBodyInterface().ActivateBodiesInAABox(bounds, {}, {});
        }

        void create(Record& record, const std::vector<Collider*>& colliders, const RigidBody* rigid, const Character* character, const Place& at, std::vector<float> made)
        {
            const bool moves = rigid != nullptr || character != nullptr;
            remove(record);
            record.made = std::move(made);
            JPH::StaticCompoundShapeSettings parts;
            bool edges = false;
            for (std::size_t i = 0; i < colliders.size(); ++i)
            {
                const Studio::WorldTransform transform = colliders[i]->transform().world();
                edges = edges || dynamic_cast<const TilemapCollider*>(colliders[i]) != nullptr;
                for (const Piece& piece : piecesOf(*colliders[i], transform.scale, metres, flat, !flat, moves))
                {
                    edges = edges || piece.size.hollow;
                    const Place middle = relative(piece, *colliders[i], record.entity, transform);
                    parts.AddShape(middle.position, middle.rotation, piece.size.make(), static_cast<JPH::uint32>(i + 1));
                }
            }
            if (parts.mSubShapes.empty() && !moves) { return; }  // A map without tiles, a model that is not there.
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

            const Vehicle* vehicle = rigid != nullptr ? vehicleOn(rigid->entity()) : nullptr;
            if (vehicle != nullptr && !sameVector(vehicle->centerOfMass, {}))
            {
                whole = new JPH::OffsetCenterOfMassShape{whole, weightOf(*vehicle)};
            }

            JPH::BodyCreationSettings settings{whole, at.position, at.rotation,
                                               rigid != nullptr ? JPH::EMotionType::Dynamic : character != nullptr ? JPH::EMotionType::Kinematic : JPH::EMotionType::Static,
                                               moves ? kMoving : kFixed};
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
            if (character == nullptr || record.body.IsInvalid()) { return; }

            JPH::CharacterVirtualSettings figure;
            figure.mShape = whole;
            figure.mUp = upwards();
            figure.mSupportingVolume = JPH::Plane{figure.mUp, -1.0e10f};
            figure.mEnhancedInternalEdgeRemoval = true;
            record.figure = new JPH::CharacterVirtual{&figure, at.position, at.rotation, 0, &system};
            record.figure->SetListener(this);
            touchAnew(record);
        }

        [[nodiscard]] JPH::Vec3 weightOf(const Vehicle& vehicle) const
        {
            JPH::Vec3 offset = toJolt(vehicle.centerOfMass) * toJolt(vehicle.transform().world().scale) * metres;
            if (flat) { offset.SetZ(0); }
            return offset;
        }

        [[nodiscard]] JPH::Vec3 upwards() const { return {0.0f, flat ? -1.0f : 1.0f, 0.0f}; }

        /** @brief After it was put somewhere. */
        void touchAnew(const Record& record)
        {
            record.figure->RefreshContacts(system.GetDefaultBroadPhaseLayerFilter(kMoving), system.GetDefaultLayerFilter(kMoving), JPH::IgnoreSingleBodyFilter{record.body}, {}, memory);
        }

        /** @brief A piece's middle as its body sees it. Exact for those on the body's own entity, which are most. */
        Place relative(const Piece& piece, const Collider& collider, const Uuid& owner, const Studio::WorldTransform& transform) const
        {
            const Entity* body = collider.entity().id() == owner ? nullptr : world.find(owner);
            if (body == nullptr) { return middleOf(piece, {}, transform.scale, metres, flat); }
            // By the entities between the two, not by where both are in the world. A kilometre from the origin that
            // difference wavers by more than a shape may, the body would be made anew every few steps, and a vehicle
            // with it: it would lose its wheels' turning each time and brake by itself.
            const Studio::WorldTransform inside = collider.transform().within(*body);
            return middleOf(piece, placeOf(inside, metres, flat), inside.scale, metres, flat);
        }

        const std::string& layerOf(const Collider& collider, const RigidBody* rigid) const
        {
            return world.layerOf(rigid != nullptr && collider.entity().get<Layer>() == nullptr ? rigid->entity() : collider.entity());
        }

        std::vector<float> ingredients(const std::vector<Collider*>& colliders, const RigidBody* rigid, const Character* character, const Uuid& owner) const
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
                for (const Piece& piece : piecesOf(*collider, transform.scale, metres, flat, !flat, rigid != nullptr || character != nullptr))
                {
                    const Place middle = relative(piece, *collider, owner, transform);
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
                if (const Vehicle* vehicle = vehicleOn(rigid->entity())) { put(weightOf(*vehicle)); }
            }
            if (character != nullptr) { made.push_back(2.0f); }
            return made;
        }

        std::vector<Entity*> concerned;  ///< The entities `sync` has to look at, in the world's order.
        std::uint64_t concernedAt = 0;   ///< The world's census they were found at.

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
            bool vehicles = false;
            world.each<Vehicle>([&](Vehicle&) { vehicles = true; });
            // Only an entity with a body, a figure or a collider on it has anything to say here, and those are a few
            // hundred of a town's thousands. Which they are changes only when a component comes or goes.
            if (concernedAt != world.censusOf_)
            {
                concerned.clear();
                for (Entity* entity : world.entities())
                {
                    for (const std::unique_ptr<Component>& component : entity->components())
                    {
                        Component* const one = component.get();
                        if (componentAs<Collider>(one) != nullptr || componentAs<RigidBody>(one) != nullptr || componentAs<Character>(one) != nullptr) { concerned.push_back(entity); break; }
                    }
                }
                concernedAt = world.censusOf_;
            }
            for (Entity* entity : concerned)
            {
                if (entity->isDestroyed() || !entity->isActive()) { continue; }
                if (vehicles && isOnWheel(*entity)) { continue; }
                if (RigidBody* own = bodyOn(*entity)) { (void)ownerOf(*entity, own); }
                else if (characterOn(*entity) != nullptr) { (void)ownerOf(*entity, nullptr); }
                for (const std::unique_ptr<Component>& component : entity->components())
                {
                    auto* collider = componentAs<Collider>(component.get());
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
                const Character* character = owner.rigid == nullptr ? characterOn(*owner.entity) : nullptr;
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
                std::vector<float> made = ingredients(owner.colliders, owner.rigid, character, record.entity);
                if (isNew || !same(record.made, made))
                {
                    create(record, owner.colliders, owner.rigid, character, at, std::move(made));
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
                else if (record.figure != nullptr)
                {
                    if (moved)
                    {
                        bodies.SetPositionAndRotation(record.body, at.position, at.rotation, JPH::EActivation::Activate);
                        const bool elsewhere = !at.position.IsClose(record.figure->GetPosition(), 1.0e-6f);
                        record.figure->SetPosition(at.position);
                        record.figure->SetRotation(at.rotation);
                        if (elsewhere) { touchAnew(record); }
                    }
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
            world.each<Vehicle>([this](Vehicle& vehicle) { if (vehicleOn(vehicle.entity()) == &vehicle) { roll(vehicle); } });
            std::erase_if(drives, [&](auto& item) {
                if (item.second.seen == pass) { return false; }
                release(item.second);
                return true;
            });
            warnAboutWheels();
            std::erase_if(rests, [&](const auto& item) { return world.find(item.first) == nullptr; });
            world.each<Joint>([this](Joint& joint) { if (!joint.broken_) { hold(joint); } });
            std::erase_if(bonds, [&](auto& item) {
                if (item.second.seen == pass) { return false; }
                release(item.second);
                return true;
            });
        }

        /** @brief What was put together wrongly does nothing, and says so once. */
        void warnAboutWheels()
        {
            world.each<Vehicle>([this](const Vehicle& vehicle) {
                if (vehicle.entity().get<RigidBody>() != nullptr || !toldWheels.insert(vehicle.entity().id()).second) { return; }
                world.log(LogLevel::Warning, "The Vehicle '" + vehicle.entity().name() + "' has no Rigid Body and stays where it is.");
            });
            world.each<Wheel>([this](const Wheel& wheel) {
                for (const Entity* at = &wheel.entity(); at != nullptr; at = at->parent()) { if (at->get<Vehicle>() != nullptr) { return; } }
                if (toldWheels.insert(wheel.entity().id()).second) { world.log(LogLevel::Warning, "The Wheel '" + wheel.entity().name() + "' is below no Vehicle and does not turn."); }
            });
        }

        /** @brief Gives a vehicle its wheels, and anew when something about them changed. */
        void roll(Vehicle& vehicle)
        {
            const auto at = records.find(vehicle.entity().id());
            if (at == records.end() || at->second->body.IsInvalid()) { return; }
            const RigidBody& rigid = *bodyOn(vehicle.entity());
            const Place chassis = placeOf(vehicle.transform().world(), metres, flat);
            const JPH::Quat back = chassis.rotation.Conjugated();
            std::vector<std::pair<const Wheel*, Rest>> wheels;
            world.each<Wheel>([&](Wheel& wheel) {
                if (bodyAbove(wheel.entity()) != &rigid) { return; }
                const auto [rest, isNew] = rests.try_emplace(wheel.entity().id());
                const Wheel::Size size = isNew ? wheel.size() : Wheel::Size{};
                if (isNew)
                {
                    const Studio::WorldTransform stands = wheel.transform().world();
                    rest->second.place = {back * (toJolt(stands.position) * metres - chassis.position), (back * toJolt(stands.rotation)).Normalized()};
                    if (flat) { rest->second.place.position.SetZ(0); }
                    // What the scale does to the two; the fields may change while it is turned.
                    rest->second.radius = wheel.radius != 0.0f ? size.radius / std::fabs(wheel.radius) : 1.0f;
                    rest->second.width = wheel.width != 0.0f ? size.width / std::fabs(wheel.width) : 1.0f;
                }
                wheels.emplace_back(&wheel, rest->second);
            });

            Drive& drive = drives[vehicle.entity().id()];
            drive.seen = pass;
            const float gravity = length(world.gravity()) * metres * std::fabs(rigid.gravityScale);
            std::vector<float> made{vehicle.topSpeed, vehicle.acceleration, vehicle.braking, vehicle.steepestLean, gravity};
            for (const auto& [wheel, rest] : wheels)
            {
                made.insert(made.end(), {static_cast<float>(std::hash<Uuid>{}(wheel->entity().id()) % 1000003), wheel->radius, wheel->width, wheel->steer, wheel->driven ? 1.0f : 0.0f, wheel->handBrake ? 1.0f : 0.0f,
                                         wheel->travel, wheel->spring, wheel->damping});
            }
            if (drive.constraint != nullptr && drive.body == at->second->body && same(drive.made, made)) { return; }
            const JPH::Ref<JPH::VehicleConstraint> old = drive.constraint;
            const std::vector<Rolling> oldWheels = std::exchange(drive.wheels, {});
            release(drive);
            drive.body = at->second->body;
            drive.made = std::move(made);
            JPH::Body* body = system.GetBodyLockInterfaceNoLock().TryGetBody(drive.body);
            if (body == nullptr || wheels.empty()) { return; }

            const JPH::Vec3 up = upwards(), forward = flat ? JPH::Vec3::sAxisX() : -JPH::Vec3::sAxisZ(), right = forward.Cross(up);
            const JPH::Vec3 weight = body->GetShape()->GetCenterOfMass();
            // Each wheel carries what it has to for the vehicle to stand level: the evenest shares that
            // balance about its weight, share = a + b * ahead + c * beside.
            double sums[3][3]{};
            for (const auto& [wheel, rest] : wheels)
            {
                const double at3[3]{1.0, (rest.place.position - weight).Dot(forward), (rest.place.position - weight).Dot(right)};
                for (int i = 0; i < 3; ++i) { for (int k = 0; k < 3; ++k) { sums[i][k] += at3[i] * at3[k]; } }
            }
            // A row of wheels, as of a motorcycle, says nothing about one of the ways.
            const double little = 1.0e-6 * (sums[1][1] + sums[2][2]) + 1.0e-12;
            sums[1][1] += little;
            sums[2][2] += little;
            const auto minor = [&](int i, int k) { return sums[(i + 1) % 3][(k + 1) % 3] * sums[(i + 2) % 3][(k + 2) % 3] - sums[(i + 1) % 3][(k + 2) % 3] * sums[(i + 2) % 3][(k + 1) % 3]; };
            const double whole = sums[0][0] * minor(0, 0) + sums[0][1] * minor(0, 1) + sums[0][2] * minor(0, 2);

            const float mass = std::max(kSmallest, rigid.mass);
            // The highest gear reaches a little more than the top speed; steer() sees to the rest.
            constexpr float kIdle = 1000.0f, kMost = 6000.0f, kFirst = kGears.front(), kLast = kGears.back();
            const float turns = kMost / JPH::VehicleEngine::cAngularVelocityToRPM;
            drive.topSpeed = std::max(0.01f, std::fabs(vehicle.topSpeed) * metres);
            drive.braking = mass * std::fabs(vehicle.braking) * metres;
            const float geared = 1.1f * drive.topSpeed;
            JPH::Ref<JPH::WheeledVehicleControllerSettings> engine = new JPH::WheeledVehicleControllerSettings;
            // A quarter goes into the wheels and the engine, or is not there when it turns slowly.
            const float torque = std::max(1.0e-6f, 1.25f * mass * std::fabs(vehicle.acceleration) * metres * kLast * geared / (kFirst * turns));
            engine->mEngine.mMaxTorque = torque;
            engine->mEngine.mMinRPM = kIdle;
            engine->mEngine.mMaxRPM = kMost;
            engine->mEngine.mInertia = torque / 4000.0f;
            engine->mDifferentialLimitedSlipRatio = 4.0f;  // Of single wheels. Less would throw the force from one to the other.
            engine->mTransmission.mMode = JPH::ETransmissionMode::Manual;
            engine->mTransmission.mGearRatios.assign(kGears.begin(), kGears.end());
            engine->mTransmission.mReverseGearRatios = {-kBackwards};
            engine->mTransmission.mClutchStrength = torque / 50.0f;

            JPH::VehicleConstraintSettings settings;
            settings.mUp = up;
            settings.mForward = forward;
            settings.mMaxPitchRollAngle = JPH::DegreesToRadians(std::clamp(vehicle.steepestLean, 0.0f, 180.0f));
            settings.mController = engine;
            const auto driven = static_cast<float>(std::ranges::count_if(wheels, [](const auto& item) { return item.first->driven; }));
            for (const auto& [wheel, rest] : wheels)
            {
                const JPH::Vec3 from = rest.place.position - weight;
                const double carried = (minor(0, 0) + minor(0, 1) * from.Dot(forward) + minor(0, 2) * from.Dot(right)) / whole;
                const float share = std::clamp(static_cast<float>(carried), 0.1f / static_cast<float>(wheels.size()), 1.0f);
                JPH::Ref<JPH::WheelSettingsWV> its = new JPH::WheelSettingsWV;
                its->mRadius = std::max(kSmallest, std::fabs(wheel->radius) * rest.radius * metres);
                its->mWidth = std::max(kSmallest, std::fabs(wheel->width) * rest.width * metres);
                const float travel = std::max(kSmallest, wheel->travel * metres);
                const float swing = 2.0f * JPH::JPH_PI * std::max(0.1f, wheel->spring);
                // So far the weight presses the spring. It hangs down no further than the spring reaches.
                const float pressed = gravity / (swing * swing), hangs = std::min(travel, pressed);
                const float above = travel + 0.5f * its->mRadius;
                its->mPosition = rest.place.position + up * above;
                its->mSuspensionDirection = -up;
                its->mSteeringAxis = up;
                its->mWheelUp = up;
                its->mWheelForward = forward;
                its->mSuspensionMinLength = above - travel;
                its->mSuspensionMaxLength = above + hangs;
                its->mSuspensionPreloadLength = pressed - hangs;
                its->mSuspensionSpring = {JPH::ESpringMode::StiffnessAndDamping, share * mass * swing * swing, 2.0f * std::max(0.0f, wheel->damping) * swing * share * mass};
                // A tyre that rolls holds as well; from nothing it would spin and catch in turns.
                its->mLongitudinalFriction.Clear();
                for (const auto& [slip, friction] : {std::pair{0.0f, 1.1f}, {0.06f, 1.2f}, {0.2f, 1.0f}}) { its->mLongitudinalFriction.AddPoint(slip, friction); }
                its->mInertia = 0.5f * 0.04f * mass * its->mRadius * its->mRadius;
                its->mMaxSteerAngle = JPH::DegreesToRadians(std::clamp(wheel->steer, -80.0f, 80.0f));
                const float stops = share * mass * its->mRadius;
                its->mMaxHandBrakeTorque = wheel->handBrake ? stops * std::max(3.0f * gravity, std::fabs(vehicle.braking) * metres) : 0.0f;
                if (wheel->driven)
                {
                    JPH::VehicleDifferentialSettings shaft;
                    shaft.mLeftWheel = static_cast<int>(settings.mWheels.size());
                    shaft.mDifferentialRatio = turns * its->mRadius / (kLast * geared);
                    shaft.mEngineTorqueRatio = 1.0f / driven;
                    engine->mDifferentials.push_back(shaft);
                }
                settings.mWheels.push_back(its.GetPtr());
                Rolling rolling;
                rolling.entity = wheel->entity().id();
                rolling.rest = rest;
                rolling.settings = its;
                rolling.before = rolling.after = {wheel->transform().position, wheel->transform().rotation};
                drive.wheels.push_back(rolling);
            }
            drive.constraint = new JPH::VehicleConstraint{*body, settings};
            drive.constraint->SetVehicleCollisionTester(new Tyres{*this});
            drive.constraint->SetCombineFriction([this, id = vehicle.entity().id()](JPH::uint number, float& along, float& across, const JPH::Body& ground, const JPH::SubShapeID& part) {
                Rolling& rolling = drives.at(id).wheels[number];
                const Entity* entity = world.find(rolling.entity);
                const Wheel* wheel = entity != nullptr ? entity->get<Wheel>() : nullptr;
                const Surface* surface = surfaceOf(ground, part);
                const float holds = std::sqrt(std::max(0.0f, wheel != nullptr ? wheel->grip : 1.0f) * (surface != nullptr ? surface->friction : 0.0f));
                rolling.holds = holds;
                along *= holds;
                across *= holds;
            });
            // What rolled goes on rolling.
            if (old != nullptr)
            {
                const auto& was = *static_cast<const JPH::WheeledVehicleController*>(old->GetController());
                auto& is = *static_cast<JPH::WheeledVehicleController*>(drive.constraint->GetController());
                is.GetEngine().SetCurrentRPM(was.GetEngine().GetCurrentRPM());
                for (JPH::uint i = 0; i < drive.wheels.size(); ++i)
                {
                    const auto same = std::ranges::find(oldWheels, drive.wheels[i].entity, &Rolling::entity);
                    if (same == oldWheels.end()) { continue; }
                    const JPH::Wheel& from = *old->GetWheel(static_cast<JPH::uint>(same - oldWheels.begin()));
                    drive.constraint->GetWheel(i)->SetAngularVelocity(from.GetAngularVelocity());
                    drive.constraint->GetWheel(i)->SetRotationAngle(from.GetRotationAngle());
                }
            }
            system.AddConstraint(drive.constraint);
            system.AddStepListener(drive.constraint);
            system.GetBodyInterface().ActivateBody(drive.body);
        }

        /** @brief Chooses the gear for a speed. @return How much the clutch holds. */
        static float shift(Drive& drive, float throttle, float speed, float seconds)
        {
            constexpr float kShift = 0.1f, kCatch = 0.15f;  // Seconds without the engine, and until all of it is back.
            // The speed at which the engine turns fastest.
            const auto most = [&](int gear) { return 1.1f * drive.topSpeed * kGears.back() / (gear > 0 ? kGears[static_cast<std::size_t>(gear) - 1] : kBackwards); };
            const int before = drive.gear;
            if (throttle != 0.0f && throttle * static_cast<float>(before) <= 0.0f) { drive.gear = throttle > 0.0f ? 1 : -1; }
            // An idling engine would push it on.
            else if (throttle == 0.0f && speed < 0.2f * most(1)) { drive.gear = 0; }
            else if (before > 0 && before < static_cast<int>(kGears.size()) && speed > 0.85f * most(before)) { ++drive.gear; }
            else if (before > 1 && speed < 0.65f * most(before - 1)) { --drive.gear; }
            if (drive.gear != before) { drive.shifting = before == 0 ? kCatch : kShift + kCatch; }
            else { drive.shifting = std::max(0.0f, drive.shifting - seconds); }
            return std::clamp(1.0f - drive.shifting / kCatch, 0.0f, 1.0f);
        }

        /** @brief Tells the vehicles what their drivers do. */
        void steer(float seconds)
        {
            for (auto& [id, drive] : drives)
            {
                const Vehicle* vehicle = drive.constraint != nullptr ? vehicleOn(*world.find(id)) : nullptr;
                if (vehicle == nullptr) { continue; }
                float throttle = std::clamp(vehicle->throttle, -1.0f, 1.0f), brake = std::clamp(vehicle->brake, 0.0f, 1.0f);
                const float steering = std::clamp(vehicle->steering, -1.0f, 1.0f);
                const JPH::Body& body = *drive.constraint->GetVehicleBody();
                const float rolls = body.GetLinearVelocity().Dot(body.GetRotation() * drive.constraint->GetLocalForward());
                // Who changes gears himself gives gas and nothing else with it: which way that drives is the gear's to say.
                const bool own = vehicle->manual;
                if (own) { throttle = std::fabs(throttle); }
                else if (throttle * rolls < 0.0f && std::fabs(rolls) > 0.5f)
                {
                    brake = std::max(brake, std::fabs(throttle));
                    throttle = 0.0f;
                }
                // No gas for more than the top speed, which backwards is a quarter.
                const float most = (own ? vehicle->shift < 0 : throttle < 0.0f) ? 0.25f * drive.topSpeed : drive.topSpeed;
                throttle *= std::clamp((most - std::fabs(rolls)) / (0.04f * most), 0.0f, 1.0f);
                // The brakes work where the weight is, and never harder than a sliding tyre holds: a locked wheel could not be steered.
                float loads = 0.0f;
                for (const JPH::Wheel* wheel : drive.constraint->GetWheels()) { loads += wheel->GetSuspensionLambda() / seconds; }
                for (JPH::uint i = 0; i < drive.wheels.size(); ++i)
                {
                    const float load = drive.constraint->GetWheel(i)->GetSuspensionLambda() / seconds;
                    const float force = loads > 0.0f ? std::min(drive.braking * load / loads, 0.95f * drive.wheels[i].holds * load) : drive.braking / static_cast<float>(drive.wheels.size());
                    drive.wheels[i].settings->mMaxBrakeTorque = std::max(0.0f, force) * drive.wheels[i].settings->mRadius;
                }
                const std::array<float, 4> driver{throttle, steering, brake, std::clamp(vehicle->handBrake, 0.0f, 1.0f)};
                // Who brakes takes the engine off, which would push against it.
                float holds = 0.0f;
                if (own)
                {
                    // The driver's gear, and as much of the engine as the pedal lets through.
                    drive.gear = std::clamp(vehicle->shift, -1, static_cast<int>(kGears.size()));
                    drive.shifting = 0.0f;
                    holds = drive.gear == 0 ? 0.0f : 1.0f - std::clamp(vehicle->clutch, 0.0f, 1.0f);
                }
                else { holds = shift(drive, throttle, std::fabs(rolls), seconds) * (brake > 0.0f || driver[3] > 0.0f ? 0.0f : 1.0f); }
                auto& engine = *static_cast<JPH::WheeledVehicleController*>(drive.constraint->GetController());
                engine.GetTransmission().Set(drive.gear, holds);
                // Without gas it soon turns slowly. With a driver who changes gears the gas is the engine's whether it drives or
                // not: in no gear, or with the pedal down, it is heard to turn up.
                const float gas = own ? throttle : throttle * holds;
                engine.GetEngine().mAngularDamping = gas != 0.0f ? 0.2f : 3.0f;
                engine.SetDriverInput(gas, steering, brake, driver[3]);
                if (throttle != 0.0f || driver != drive.driver) { system.GetBodyInterface().ActivateBody(drive.body); }
                drive.driver = driver;
                for (Rolling& rolling : drive.wheels)
                {
                    if (const Entity* wheel = world.find(rolling.entity)) { rolling.before = {wheel->transform().position, wheel->transform().rotation}; }
                }
            }
        }

        /** @brief Puts the wheels where the last step left them, after their vehicles. */
        void turnWheels()
        {
            for (auto& [id, drive] : drives)
            {
                Entity* entity = world.find(id);
                Vehicle* vehicle = drive.constraint != nullptr && entity != nullptr ? vehicleOn(*entity) : nullptr;
                if (vehicle == nullptr) { continue; }
                const JPH::VehicleConstraint& constraint = *drive.constraint;
                const JPH::Body& body = *constraint.GetVehicleBody();
                const auto& engine = *static_cast<const JPH::WheeledVehicleController*>(constraint.GetController());
                vehicle->speed_ = body.GetLinearVelocity().Dot(body.GetRotation() * constraint.GetLocalForward()) / metres;
                vehicle->gear_ = engine.GetTransmission().GetCurrentGear();
                vehicle->engine_ = (engine.GetEngine().GetCurrentRPM() - engine.GetEngine().mMinRPM) / (engine.GetEngine().mMaxRPM - engine.GetEngine().mMinRPM);
                const Studio::WorldTransform chassis = vehicle->transform().world();
                const JPH::Vec3 up = constraint.GetLocalUp(), right = constraint.GetLocalForward().Cross(up);
                for (JPH::uint i = 0; i < drive.wheels.size(); ++i)
                {
                    Rolling& rolling = drive.wheels[i];
                    Entity* turned = world.find(rolling.entity);
                    Wheel* wheel = turned != nullptr ? turned->get<Wheel>() : nullptr;
                    if (wheel == nullptr) { continue; }
                    const JPH::Quat own = rolling.rest.place.rotation.Conjugated();
                    const JPH::Mat44 now = constraint.GetWheelLocalTransform(i, own * right, own * up);
                    Transform& transform = turned->transform();
                    Studio::WorldTransform to = transform.world();
                    const float depth = to.position.z;
                    to.position = chassis.position + rotate(chassis.rotation, fromJolt(now.GetTranslation() / metres));
                    to.rotation = normalizeRotation(Studio::multiply(chassis.rotation, fromJolt(now.GetQuaternion().Normalized())));
                    if (flat) { to.position.z = depth; }
                    if (const Entity* parent = turned->parent()) { to = Studio::localTransformUnder(to, parent->transform().world()); }
                    transform.position = to.position;
                    transform.rotation = normalizeRotation(to.rotation);
                    rolling.after = {transform.position, transform.rotation};
                    rolling.stepped = true;

                    const JPH::Wheel& state = *constraint.GetWheel(i);
                    wheel->onGround_ = state.HasContact();
                    wheel->sliding_ = 0.0f;
                    if (!state.HasContact()) { continue; }
                    wheel->groundPoint_ = fromJolt(state.GetContactPosition() / metres);
                    const JPH::Vec3 over = body.GetPointVelocity(state.GetContactPosition()) - state.GetContactPointVelocity();
                    wheel->sliding_ = std::hypot(over.Dot(state.GetContactLongitudinal()) - state.GetAngularVelocity() * state.GetSettings()->mRadius, over.Dot(state.GetContactLateral())) / metres;
                    if (const JPH::Body* met = system.GetBodyLockInterfaceNoLock().TryGetBody(state.GetContactBodyID()))
                    {
                        add(touching, id, recordOf(*met).entity, {wheel->groundPoint_, fromJolt(state.GetContactNormal()), false});
                    }
                }
            }
        }

        void hold(Joint& joint)
        {
            const RigidBody* rigid = bodyAbove(joint.entity());
            const auto own = rigid != nullptr ? records.find(rigid->entity().id()) : records.end();
            if (own == records.end() || own->second->body.IsInvalid()) { return; }
            JPH::BodyID otherBody;
            if (joint.other.isSet())
            {
                const Entity* met = joint.other.get();
                if (met == nullptr) { return; }  // Gone, and nothing holds to it.
                const RigidBody* its = bodyAbove(*met);
                const auto there = records.find(its != nullptr ? its->entity().id() : met->id());
                if (there != records.end()) { otherBody = there->second->body; }
                if (otherBody == own->second->body) { return; }
            }
            Bond& bond = bonds[joint.entity().id()];
            bond.seen = pass;
            bond.collide = joint.collide;

            JPH::BodyInterface& bodies = system.GetBodyInterface();
            const Studio::WorldTransform at = joint.transform().world();
            const std::vector<float> asked{static_cast<float>(joint.kind), joint.anchor.x, joint.anchor.y, joint.anchor.z, joint.otherAnchor.x, joint.otherAnchor.y, joint.otherAnchor.z,
                                           joint.axis.x, joint.axis.y, joint.axis.z, at.scale.x, at.scale.y, at.scale.z};
            if (bond.constraint == nullptr && std::exchange(bond.made, {}).empty()) { bond.asked.clear(); }  // A new one, or a mended one.
            if (bond.otherEntity != joint.other.id() || !same(bond.asked, asked))
            {
                bond.asked = asked;
                bond.otherEntity = joint.other.id();
                const Place here = placeOf(at, metres, flat);
                const auto spot = [&](const Place& place, const Vector3& offset, const Vector3& scale) { return middleOf(Piece{{}, offset}, place, scale, metres, flat).position; };
                const JPH::Vec3 point = spot(here, joint.anchor, at.scale);
                JPH::Vec3 axis = (here.rotation * toJolt(joint.axis)).NormalizedOr(JPH::Vec3::sAxisY());
                if (flat)
                {
                    axis.SetZ(0);
                    axis = joint.kind == JointKind::Hinge ? JPH::Vec3::sAxisZ() : axis.NormalizedOr(JPH::Vec3::sAxisX());
                }
                JPH::Vec3 otherPoint = point;
                if (joint.kind == JointKind::Distance)
                {
                    const Entity* met = joint.other.get();
                    if (met != nullptr)
                    {
                        const Studio::WorldTransform there = met->transform().world();
                        otherPoint = spot(placeOf(there, metres, flat), joint.otherAnchor, there.scale);
                    }
                    else { otherPoint = spot(here, joint.otherAnchor, at.scale); }
                }
                const auto grip = [&](const JPH::BodyID& body, JPH::Vec3Arg where) {
                    JPH::Vec3 position = JPH::Vec3::sZero();
                    JPH::Quat rotation = JPH::Quat::sIdentity();
                    if (!body.IsInvalid()) { bodies.GetPositionAndRotation(body, position, rotation); }
                    const JPH::Quat back = rotation.Conjugated();
                    return Grip{back * (where - position), back * axis, back * axis.GetNormalizedPerpendicular()};
                };
                bond.ownGrip = grip(own->second->body, point);
                bond.otherGrip = grip(otherBody, otherPoint);
                bond.distance = (point - otherPoint).Length();
                bond.made.clear();
            }

            const std::vector<float> wanted{joint.limited ? 1.0f : 0.0f, joint.lowest, joint.highest, joint.spring, joint.damping, joint.collide ? 1.0f : 0.0f};
            if (bond.constraint == nullptr || bond.own != own->second->body || bond.other != otherBody || bond.made != wanted)
            {
                release(bond);
                bond.own = own->second->body;
                bond.other = otherBody;
                bond.made = wanted;
                bond.constraint = make(joint, bond);
                if (bond.constraint == nullptr) { return; }
                system.AddConstraint(bond.constraint);
                bodies.InvalidateContactCache(bond.own);
                if (!otherBody.IsInvalid()) { bodies.InvalidateContactCache(otherBody); }
                bodies.ActivateConstraint(bond.constraint);
            }

            // The motor may change with every step.
            const bool driven = joint.motorForce > 0.0f;
            const auto drive = [&](auto& constraint, float speed) {
                constraint.SetMotorState(driven ? JPH::EMotorState::Velocity : JPH::EMotorState::Off);
                if (driven && speed != 0.0f) { bodies.ActivateConstraint(bond.constraint); }
            };
            if (joint.kind == JointKind::Hinge)
            {
                auto& hinge = *static_cast<JPH::HingeConstraint*>(bond.constraint.GetPtr());
                hinge.GetMotorSettings().SetTorqueLimit(std::max(0.0f, joint.motorForce) * metres * metres);
                hinge.SetTargetAngularVelocity(JPH::DegreesToRadians(joint.motorSpeed));
                drive(hinge, joint.motorSpeed);
            }
            else if (joint.kind == JointKind::Slider)
            {
                auto& slider = *static_cast<JPH::SliderConstraint*>(bond.constraint.GetPtr());
                slider.GetMotorSettings().SetForceLimit(std::max(0.0f, joint.motorForce) * metres);
                slider.SetTargetVelocity(joint.motorSpeed * metres);
                drive(slider, joint.motorSpeed);
            }
        }

        /** @brief The other body is the first of the two, so that angles and ways count as this one goes. */
        JPH::Ref<JPH::TwoBodyConstraint> make(const Joint& joint, const Bond& bond)
        {
            const JPH::BodyLockInterface& access = system.GetBodyLockInterfaceNoLock();
            JPH::Body* own = access.TryGetBody(bond.own);
            JPH::Body* other = bond.other.IsInvalid() ? &JPH::Body::sFixedToWorld : access.TryGetBody(bond.other);
            if (own == nullptr || other == nullptr) { return nullptr; }
            const JPH::Vec3 first = bond.otherGrip.point - other->GetShape()->GetCenterOfMass();
            const JPH::Vec3 second = bond.ownGrip.point - own->GetShape()->GetCenterOfMass();
            const JPH::SpringSettings spring{JPH::ESpringMode::FrequencyAndDamping, std::max(0.0f, joint.spring), std::max(0.0f, joint.damping)};
            constexpr auto kLocal = JPH::EConstraintSpace::LocalToBodyCOM;
            const float low = std::min(joint.lowest, joint.highest), high = std::max(joint.lowest, joint.highest);
            switch (joint.kind)
            {
                case JointKind::Hinge:
                {
                    JPH::HingeConstraintSettings settings;
                    settings.mSpace = kLocal;
                    settings.mPoint1 = first;
                    settings.mPoint2 = second;
                    settings.mHingeAxis1 = bond.otherGrip.axis;
                    settings.mHingeAxis2 = bond.ownGrip.axis;
                    settings.mNormalAxis1 = bond.otherGrip.normal;
                    settings.mNormalAxis2 = bond.ownGrip.normal;
                    settings.mLimitsSpringSettings = spring;
                    if (joint.limited)
                    {
                        settings.mLimitsMin = std::clamp(JPH::DegreesToRadians(low), -JPH::JPH_PI, 0.0f);
                        settings.mLimitsMax = std::clamp(JPH::DegreesToRadians(high), 0.0f, JPH::JPH_PI);
                    }
                    return settings.Create(*other, *own);
                }
                case JointKind::Slider:
                {
                    JPH::SliderConstraintSettings settings;
                    settings.mSpace = kLocal;
                    settings.mPoint1 = first;
                    settings.mPoint2 = second;
                    settings.mSliderAxis1 = bond.otherGrip.axis;
                    settings.mSliderAxis2 = bond.ownGrip.axis;
                    settings.mNormalAxis1 = bond.otherGrip.normal;
                    settings.mNormalAxis2 = bond.ownGrip.normal;
                    settings.mLimitsSpringSettings = spring;
                    if (joint.limited)
                    {
                        settings.mLimitsMin = std::min(low, 0.0f) * metres;
                        settings.mLimitsMax = std::max(high, 0.0f) * metres;
                    }
                    return settings.Create(*other, *own);
                }
                case JointKind::Fixed:
                {
                    JPH::FixedConstraintSettings settings;
                    settings.mSpace = kLocal;
                    settings.mPoint1 = first;
                    settings.mPoint2 = second;
                    settings.mAxisX1 = bond.otherGrip.axis;
                    settings.mAxisX2 = bond.ownGrip.axis;
                    settings.mAxisY1 = bond.otherGrip.normal;
                    settings.mAxisY2 = bond.ownGrip.normal;
                    return settings.Create(*other, *own);
                }
                case JointKind::Distance:
                {
                    JPH::DistanceConstraintSettings settings;
                    settings.mSpace = kLocal;
                    settings.mPoint1 = first;
                    settings.mPoint2 = second;
                    settings.mMinDistance = joint.limited ? std::max(0.0f, low) * metres : bond.distance;
                    settings.mMaxDistance = joint.limited ? std::max(0.0f, high) * metres : bond.distance;
                    settings.mLimitsSpringSettings = spring;
                    return settings.Create(*other, *own);
                }
                case JointKind::Ball: break;
            }
            JPH::PointConstraintSettings settings;
            settings.mSpace = kLocal;
            settings.mPoint1 = first;
            settings.mPoint2 = second;
            return settings.Create(*other, *own);
        }

        /** @brief What the last step did to the joints: where they are, and whether they held. */
        void look(float seconds)
        {
            for (auto& [id, bond] : bonds)
            {
                const Entity* entity = world.find(id);
                Joint* joint = entity != nullptr ? entity->get<Joint>() : nullptr;
                if (joint == nullptr || bond.constraint == nullptr) { continue; }
                float pull = 0.0f;
                switch (bond.constraint->GetSubType())
                {
                    case JPH::EConstraintSubType::Hinge:
                    {
                        const auto& hinge = *static_cast<const JPH::HingeConstraint*>(bond.constraint.GetPtr());
                        joint->position_ = JPH::RadiansToDegrees(hinge.GetCurrentAngle());
                        pull = hinge.GetTotalLambdaPosition().Length();
                        break;
                    }
                    case JPH::EConstraintSubType::Slider:
                    {
                        const auto& slider = *static_cast<const JPH::SliderConstraint*>(bond.constraint.GetPtr());
                        joint->position_ = slider.GetCurrentPosition() / metres;
                        const auto across = slider.GetTotalLambdaPosition();
                        pull = JPH::Vec3{across[0], across[1], slider.GetTotalLambdaPositionLimits()}.Length();
                        break;
                    }
                    case JPH::EConstraintSubType::Fixed: pull = static_cast<const JPH::FixedConstraint*>(bond.constraint.GetPtr())->GetTotalLambdaPosition().Length(); break;
                    case JPH::EConstraintSubType::Distance: pull = std::fabs(static_cast<const JPH::DistanceConstraint*>(bond.constraint.GetPtr())->GetTotalLambdaPosition()); break;
                    case JPH::EConstraintSubType::Point: pull = static_cast<const JPH::PointConstraint*>(bond.constraint.GetPtr())->GetTotalLambdaPosition().Length(); break;
                    default: break;
                }
                if (joint->breakForce > 0.0f && pull / seconds / metres > joint->breakForce)
                {
                    joint->broken_ = true;
                    release(bond);
                    bond.made.clear();
                }
            }
        }

        [[nodiscard]] bool joined(const JPH::BodyID& a, const JPH::BodyID& b) const
        {
            return std::ranges::any_of(bonds, [&](const auto& item) {
                const Bond& bond = item.second;
                return bond.constraint != nullptr && !bond.collide && ((bond.own == a && bond.other == b) || (bond.own == b && bond.other == a));
            });
        }

        void walkAll(float seconds, JPH::Vec3Arg gravity)
        {
            // In the order of their making, so that the same steps give the same game.
            std::vector<std::pair<Record*, Character*>> figures;
            world.each<Character>([&](Character& character) {
                const auto at = records.find(character.entity().id());
                if (at != records.end() && at->second->figure != nullptr) { figures.emplace_back(at->second.get(), &character); }
            });
            std::ranges::stable_sort(figures, {}, [](const auto& item) { return item.first->depth; });
            for (const auto& [record, character] : figures) { walk(*record, *character, seconds, gravity); }
        }

        void walk(Record& record, Character& character, float seconds, JPH::Vec3Arg gravity)
        {
            using State = JPH::CharacterBase::EGroundState;
            JPH::CharacterVirtual& figure = *record.figure;
            const JPH::Vec3 up = upwards();
            figure.SetMaxSlopeAngle(JPH::DegreesToRadians(std::clamp(character.steepest, 0.0f, 89.0f)));
            figure.SetMass(std::max(kSmallest, character.mass));
            figure.SetMaxStrength(std::max(0.0f, character.strength) * std::max(kSmallest, character.mass) * 9.81f);

            figure.UpdateGroundVelocity();
            const bool stood = figure.GetGroundState() == State::OnGround;
            const JPH::Vec3 pull = gravity * character.gravityScale;
            JPH::Vec3 wanted = toJolt(character.walk) * metres;
            wanted -= up * wanted.Dot(up);
            if (flat) { wanted.SetZ(0); }
            const float pulled = pull.Dot(up) * seconds;
            JPH::Vec3 velocity;
            const bool jumps = character.jump_.has_value();
            if (stood && !jumps && record.rising <= 0.1f && pulled <= 0.0f)
            {
                record.drift = figure.GetGroundVelocity();
                record.rising = 0.0f;
                // Pressed to the ground while it walks. While it stands, that would make it creep down a slope.
                velocity = record.drift + wanted + up * (wanted.IsNearZero() ? 0.0f : pulled);
                record.drift -= up * record.drift.Dot(up);
            }
            else
            {
                if (jumps)
                {
                    record.rising = *character.jump_ * metres;
                    if (stood) { record.rising += std::max(0.0f, figure.GetGroundVelocity().Dot(up)); }
                }
                record.rising += pulled;
                velocity = record.drift + wanted + up * record.rising;
            }
            character.jump_.reset();

            const JPH::Vec3 before = figure.GetPosition();
            figure.SetLinearVelocity(velocity);
            JPH::CharacterVirtual::ExtendedUpdateSettings how;
            const float stair = std::max(0.0f, character.stepHeight) * metres;
            how.mWalkStairsStepUp = up * stair;
            how.mStickToFloorStepDown = -up * (jumps ? 0.0f : stair + 0.05f);
            figure.ExtendedUpdate(seconds, pull, how, system.GetDefaultBroadPhaseLayerFilter(kMoving), system.GetDefaultLayerFilter(kMoving), JPH::IgnoreSingleBodyFilter{record.body}, {}, memory);
            JPH::Vec3 after = figure.GetPosition();
            if (flat) { after.SetZ(0); figure.SetPosition(after); }

            const JPH::Vec3 went = (after - before) / seconds;
            const State state = figure.GetGroundState();
            const bool stands = state == State::OnGround && !(record.rising > 0.1f);
            // It hit its head, or slides down what is too steep to stand on.
            if (record.rising > 0.0f) { record.rising = std::min(record.rising, std::max(0.0f, went.Dot(up))); }
            else if (stands) { record.rising = 0.0f; }
            else if (state == State::OnSteepGround)
            {
                // Of a fall the slope leaves this part, which must not be taken off twice.
                const float along = 1.0f - JPH::Square(figure.GetGroundNormal().Dot(up));
                record.rising = std::max(record.rising, std::min(0.0f, went.Dot(up) / std::max(0.1f, along)));
            }

            // On the edge of a stair a round shape touches what is steep, though it walks down to the next.
            character.onGround_ = stands || (state == State::OnSteepGround && character.onGround_ && !jumps && walksDown(record, character, after, stair + 0.05f));
            character.groundNormal_ = figure.IsSupported() ? fromJolt(figure.GetGroundNormal()) : Vector3{};
            character.velocity_ = fromJolt((went - up * went.Dot(up) + up * (stands ? figure.GetGroundVelocity().Dot(up) : record.rising)) / metres);

            Transform& transform = character.transform();
            record.before = {transform.position, transform.rotation};
            if (!after.IsClose(before, 1.0e-12f))
            {
                Studio::WorldTransform to = transform.world();
                const float depth = to.position.z;
                to.position = fromJolt(after / metres);
                if (flat) { to.position.z = depth; }
                if (const Entity* parent = character.entity().parent()) { to = Studio::localTransformUnder(to, parent->transform().world()); }
                transform.position = to.position;
                record.place = transform.world();
                system.GetBodyInterface().SetPosition(record.body, after, JPH::EActivation::Activate);
            }
            record.after = {transform.position, transform.rotation};
            record.stepped = true;

            for (const JPH::CharacterContact& contact : figure.GetActiveContacts())
            {
                if (!contact.mHadCollision || contact.mWasDiscarded) { continue; }
                const JPH::Body* met = system.GetBodyLockInterfaceNoLock().TryGetBody(contact.mBodyB);
                if (met == nullptr) { continue; }
                add(touching, record.entity, recordOf(*met).entity, {fromJolt(contact.mPosition / metres), fromJolt(contact.mContactNormal), false});
            }
        }

        /** @brief Whether there is ground to walk on right below, not further than a stair. */
        [[nodiscard]] bool walksDown(const Record& record, const Character& character, JPH::Vec3Arg at, float stair)
        {
            const JPH::Vec3 up = upwards();
            const JPH::AABox bounds = record.figure->GetShape()->GetWorldSpaceBounds(record.figure->GetCenterOfMassTransform(), JPH::Vec3::sOne());
            const float down = up.GetY() > 0.0f ? at.GetY() - bounds.mMin.GetY() : bounds.mMax.GetY() - at.GetY();
            const std::optional<RayHit> below = raycast(fromJolt(at / metres), fromJolt(-up), (std::max(0.0f, down) + stair) / metres, {&character.entity(), {}, world.layerOf(character.entity()), false});
            return below && !record.figure->IsSlopeTooSteep(toJolt(below->normal));
        }

        bool OnContactValidate(const JPH::CharacterVirtual* figure, const JPH::CharacterContact& contact) override
        {
            const JPH::Body* met = system.GetBodyLockInterfaceNoLock().TryGetBody(contact.mBodyB);
            const Surface* surface = met != nullptr ? surfaceOf(*met, contact.mSubShapeIDB) : nullptr;
            if (surface == nullptr || surface->trigger) { return false; }
            const auto own = std::ranges::find_if(records, [&](const auto& item) { return item.second->figure == figure; });
            if (own == records.end()) { return true; }  // While it is being made; it touches anew at once.
            const std::vector<Surface>& surfaces = own->second->surfaces;
            if (std::ranges::all_of(surfaces, &Surface::trigger) || (!world.separateLayers_.empty() && !world.layersCollide(surfaces.front().layer, surface->layer))) { return false; }
            // What it carries is not in its way.
            for (const Entity* at = world.find(surface->entity); at != nullptr; at = at->parent()) { if (at->id() == own->first) { return false; } }
            return true;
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
            walkAll(seconds, gravity);
            steer(seconds);
            const JPH::EPhysicsUpdateError wrong = system.Update(seconds, std::max(1, static_cast<int>(std::ceil(seconds * 60.0f - 0.01f))), &memory, &jobs);
            if (wrong != JPH::EPhysicsUpdateError::None && !std::exchange(toldFull, true))
            {
                world.log(LogLevel::Error, "Too many things touch each other at once; some pass through.");
            }

            look(seconds);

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

            turnWheels();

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
                if (Entity* entity = record->between ? world.find(id) : nullptr) { record->settle(entity->transform()); }
            }
            for (auto& [id, drive] : drives)
            {
                for (Rolling& wheel : drive.wheels) { if (Entity* entity = wheel.between ? world.find(wheel.entity) : nullptr) { wheel.settle(entity->transform()); } }
            }
        }

        void showBetweenSteps(float share)
        {
            for (auto& [id, record] : records)
            {
                if ((!record->dynamic && record->figure == nullptr) || !record->stepped) { continue; }
                Entity* entity = world.find(id);
                if (entity == nullptr) { continue; }
                const RigidBody* rigid = bodyOn(*entity);
                const Character* character = rigid == nullptr ? characterOn(*entity) : nullptr;
                if (rigid != nullptr ? !rigid->smooth : character == nullptr || !character->smooth) { continue; }
                record->show(entity->transform(), share);
            }
            for (auto& [id, drive] : drives)
            {
                const Entity* vehicle = world.find(id);
                const RigidBody* rigid = vehicle != nullptr ? bodyOn(*vehicle) : nullptr;
                if (rigid == nullptr || !rigid->smooth) { continue; }
                for (Rolling& wheel : drive.wheels) { if (Entity* entity = world.find(wheel.entity)) { wheel.show(entity->transform(), share); } }
            }
        }

        /** @brief The entity a part of a body stands for, or null when it is not asked for. */
        [[nodiscard]] Entity* sought(const JPH::Body& body, const JPH::SubShapeID& part, const QueryFilter& filter) const
        {
            const Record& record = recordOf(body);
            const Surface* surface = surfaceOf(body, part);
            if (surface == nullptr || (surface->trigger && !filter.triggers)) { return nullptr; }
            if (filter.ignore != nullptr && (record.entity == filter.ignore->id() || surface->entity == filter.ignore->id())) { return nullptr; }
            if (!filter.layers.empty() && std::ranges::find(filter.layers, surface->layer) == filter.layers.end()) { return nullptr; }
            if (!filter.as.empty() && !world.layersCollide(filter.as, surface->layer)) { return nullptr; }
            return world.find(record.entity);
        }

        std::vector<Entity*> overlapSphere(const Vector3& center, float radius, const QueryFilter& filter)
        {
            if (pass == 0) { sync(0.0f); }
            JPH::Vec3 middle = toJolt(center) * metres;
            if (flat) { middle.SetZ(0); }
            if (!(radius > 0.0f)) { return {}; }
            const JPH::SphereShape sphere{radius * metres};
            JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> hits;
            system.GetNarrowPhaseQuery().CollideShape(&sphere, JPH::Vec3::sOne(), JPH::Mat44::sTranslation(middle), {}, middle, hits);
            std::set<const Entity*> found;
            for (const JPH::CollideShapeResult& hit : hits.mHits)
            {
                const JPH::BodyLockRead lock{system.GetBodyLockInterface(), hit.mBodyID2};
                if (!lock.Succeeded()) { continue; }
                if (const Entity* entity = sought(lock.GetBody(), hit.mSubShapeID2, filter)) { found.insert(entity); }
            }
            std::vector<Entity*> all;
            if (!found.empty()) { for (Entity* entity : world.entities()) { if (found.contains(entity)) { all.push_back(entity); } } }
            return all;
        }

        std::optional<RayHit> raycast(const Vector3& from, const Vector3& direction, float maximumDistance, const QueryFilter& filter)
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
                Entity* entity = sought(lock.GetBody(), hit.mSubShapeID2, filter);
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
            const JPH::Shape* shape = body.GetShape();
            if (shape->GetSubType() == JPH::EShapeSubType::OffsetCenterOfMass) { shape = static_cast<const JPH::OffsetCenterOfMassShape*>(shape)->GetInnerShape(); }
            JPH::uint64 number = shape->GetUserData();
            if (shape->GetSubType() == JPH::EShapeSubType::StaticCompound)
            {
                const auto& parts = *static_cast<const JPH::StaticCompoundShape*>(shape);
                JPH::SubShapeID within;
                number = parts.GetCompoundUserData(parts.GetSubShapeIndexFromID(part, within));
            }
            const Record& record = recordOf(body);
            return number >= 1 && number <= record.surfaces.size() ? &record.surfaces[number - 1] : nullptr;
        }

        JPH::ValidateResult OnContactValidate(const JPH::Body& a, const JPH::Body& b, JPH::RVec3Arg, const JPH::CollideShapeResult& where) override
        {
            if (recordOf(a).surfaces.empty() || recordOf(b).surfaces.empty()) { return JPH::ValidateResult::RejectAllContactsForThisBodyPair; }
            if (joined(a.GetID(), b.GetID())) { return JPH::ValidateResult::RejectAllContactsForThisBodyPair; }
            if (world.separateLayers_.empty()) { return JPH::ValidateResult::AcceptAllContactsForThisBodyPair; }
            const Surface* one = surfaceOf(a, where.mSubShapeID1);
            const Surface* other = surfaceOf(b, where.mSubShapeID2);
            return one != nullptr && other != nullptr && world.layersCollide(one->layer, other->layer) ? JPH::ValidateResult::AcceptContact : JPH::ValidateResult::RejectContact;
        }
        // Of what a figure touches, walk() asks the figure itself.
        using JPH::CharacterContactListener::OnContactAdded;
        using JPH::CharacterContactListener::OnContactPersisted;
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
        std::map<Uuid, Drive> drives;  ///< By the entity of the vehicle.
        std::unordered_map<Uuid, Rest> rests;  ///< Of every wheel, as it stood when it was first seen.
        std::map<Uuid, Bond> bonds;  ///< By the entity of the joint, in an order that is the same each time.
        World::Touches touching;
        std::uint64_t pass = 0;
        bool toldFull = false;
        std::set<Uuid> toldWheels;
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
    std::optional<RayHit> Physics::raycast(const Vector3& from, const Vector3& direction, float maximumDistance, const QueryFilter& filter)
    {
        return impl_->raycast(from, direction, maximumDistance, filter);
    }
    std::vector<Entity*> Physics::overlapSphere(const Vector3& center, float radius, const QueryFilter& filter) { return impl_->overlapSphere(center, radius, filter); }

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
        const ModelShapes::Shape* shape = shapeOf(*this, !entity().world().isYUp(), bodyAbove(entity()) != nullptr || characterOn(entity()) != nullptr);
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
                // What a figure carries, such as the zone it can reach, is always at the same place in it.
                const auto carries = [](const Entity& above, const Entity& below) {
                    const Entity* at = below.parent();
                    while (at != nullptr && at != &above) { at = at->parent(); }
                    return at != nullptr && characterOn(above) != nullptr;
                };
                if (carries(one, other) || carries(other, one)) { continue; }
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
