// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Scene/SceneCoordinates.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/SceneTransform.hpp"

namespace CNA::Studio
{
    namespace
    {
        StudioVector3 mirrored(const StudioVector3& v) { return {v.x, -v.y, v.z}; }
        StudioQuaternion mirrored(const StudioQuaternion& q) { return {-q.x, q.y, -q.z, q.w}; }

        /** @brief The rotation without roll whose -Z is @p direction. */
        StudioQuaternion facing(const StudioVector3& direction)
        {
            const StudioVector3 d = normalize(direction);
            const float yaw = std::atan2(-d.x, -d.z);
            const float pitch = std::asin(std::clamp(d.y, -1.0f, 1.0f));
            const StudioQuaternion aboutX{std::sin(pitch * 0.5f), 0.0f, 0.0f, std::cos(pitch * 0.5f)};
            const StudioQuaternion aboutY{0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f)};
            return multiply(aboutY, aboutX);
        }

        std::string enumOf(const StudioComponent& component, const char* name, const char* fallback)
        {
            const PropertyValue value = component.getProperty(name);
            if (value.getType() == PropertyType::Enum) { return value.get<PropertyValue::EnumValue>().name; }
            const std::string text = value.get<std::string>();
            return text.empty() ? fallback : text;
        }

        float numberOf(const PropertyValue& value)
        {
            return value.getType() == PropertyType::Integer ? static_cast<float>(value.get<std::int64_t>()) : value.get<float>();
        }

        bool isIdentity(const StudioVector3& v) { return v == StudioVector3{}; }
    }

    ConvertSceneCoordinatesCommand::ConvertSceneCoordinatesCommand(SceneDocument& document)
        : document_(&document), oldCoordinates_(document.getCoordinates())
    {
        if (oldCoordinates_ == SceneCoordinates::YUp) { return; }

        // Where everything ends up in the new world. Children of a camera that turned have to be
        // expressed anew, so parents come first.
        std::map<std::string, WorldTransform> placed;
        std::set<std::string> turned;
        std::set<std::string> foreign;
        const std::vector<StudioEntity>& entities = document.getEntities();

        const auto place = [&](const auto& self, const StudioEntity& entity) -> const WorldTransform& {
            const std::string key = entity.getId().toString();
            if (const auto found = placed.find(key); found != placed.end()) { return found->second; }

            const WorldTransform old = computeWorldTransform(document, entity.getId()).value_or(WorldTransform{});
            WorldTransform now{mirrored(old.position), mirrored(old.rotation), old.scale};
            placed[key] = now;  // Before the parent, so that a cycle in a damaged file ends.

            const StudioEntity* parent = document.findEntity(entity.getParentId());
            const WorldTransform* parentNow = parent != nullptr ? &self(self, *parent) : nullptr;
            const bool underTurned = parent != nullptr && turned.contains(parent->getId().toString());

            Change change{entity.getId(), entity, entity};
            StudioComponent* transform = change.after.findComponent(BuiltinComponentIds::kTransform);

            bool turns = false;
            if (StudioComponent* camera = change.after.findComponent(BuiltinComponentIds::kCamera))
            {
                turns = true;
                if (enumOf(*camera, "projection", "Orthographic") == "Orthographic")
                {
                    // It saw the depth range on both sides of itself. Now it stands in front of it.
                    const PropertyValue stored = camera->getProperty("farPlane");
                    const float farPlane = stored.isEmpty() ? 1000.0f : numberOf(stored);
                    now.rotation = {};
                    now.position.z += farPlane;
                    camera->setProperty("farPlane", PropertyValue{farPlane * 2.0f});
                }
                else { now.rotation = facing(mirrored(rotate(old.rotation, {0.0f, 0.0f, 1.0f}))); }
            }
            else if (const StudioComponent* light = entity.findComponent(BuiltinComponentIds::kLight);
                     light != nullptr && enumOf(*light, "kind", "Directional") != "Point")
            {
                turns = true;
                now.rotation = facing(mirrored(rotate(old.rotation, {0.0f, 0.0f, 1.0f})));
            }
            if (turns)
            {
                turned.insert(key);
                placed[key] = now;
                for (const char* shape : {BuiltinComponentIds::kModelRenderer, BuiltinComponentIds::kMeshRenderer,
                                          BuiltinComponentIds::kSpriteRenderer, BuiltinComponentIds::kText})
                {
                    if (entity.findComponent(shape) != nullptr)
                    {
                        warnings_.push_back("'" + entity.getName() + "' is drawn and is also a camera or a light. It was turned for the latter; check how it looks.");
                        break;
                    }
                }
            }

            if (transform == nullptr && turns)
            {
                transform = &change.after.addComponent(StudioComponent{BuiltinComponentIds::kTransform});
            }
            if (transform != nullptr)
            {
                if (turns || underTurned)
                {
                    const WorldTransform local = parentNow != nullptr ? localTransformUnder(now, *parentNow) : now;
                    transform->setProperty("position", PropertyValue{local.position});
                    transform->setProperty("rotation", PropertyValue{local.rotation});
                }
                else
                {
                    // Mirroring a local transform is exact, so nothing drifts and undo is not the only way back.
                    const PropertyValue position = transform->getProperty("position");
                    const PropertyValue rotation = transform->getProperty("rotation");
                    if (!position.isEmpty() && !isIdentity(position.get<StudioVector3>()))
                    {
                        transform->setProperty("position", PropertyValue{mirrored(position.get<StudioVector3>())});
                    }
                    if (!rotation.isEmpty() && rotation.get<StudioQuaternion>() != StudioQuaternion{})
                    {
                        transform->setProperty("rotation", PropertyValue{mirrored(rotation.get<StudioQuaternion>())});
                    }
                }
            }
            for (const StudioComponent& component : entity.getComponents())
            {
                if (component.getTypeId().rfind("CNA.", 0) != 0) { foreign.insert(component.getTypeId()); }
            }
            changes_.push_back(std::move(change));
            return placed[key];
        };
        for (const StudioEntity& entity : entities) { (void)place(place, entity); }

        for (const std::string& type : foreign)
        {
            warnings_.push_back("Directions and positions stored in '" + type + "' were left as they are; Studio does not know which they are.");
        }
    }

    void ConvertSceneCoordinatesCommand::apply(StudioEntity Change::* side, SceneCoordinates coordinates)
    {
        for (const Change& change : changes_)
        {
            if (StudioEntity* entity = document_->findEntityForEdit(change.id)) { *entity = change.*side; }
        }
        document_->setCoordinates(coordinates);
    }

    void ConvertSceneCoordinatesCommand::execute() { apply(&Change::after, SceneCoordinates::YUp); }
    void ConvertSceneCoordinatesCommand::undo() { apply(&Change::before, oldCoordinates_); }
}
