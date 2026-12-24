// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/SceneInstance.hpp"

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/PrefabDocument.hpp"

#include "CNA/Gameplay/Components.hpp"

#include <algorithm>
#include <array>
#include <filesystem>

namespace CNA::Gameplay
{
    using Studio::JsonValue;
    using Studio::StudioComponent;
    using Studio::StudioEntity;
    namespace Ids = Studio::BuiltinComponentIds;

    namespace
    {
        using IdMap = std::unordered_map<Uuid, Uuid>;

        std::string setTransformField(Transform& transform, std::string_view name, const PropertyValue& value)
        {
            if (name == "position" && value.getType() == PropertyType::Vector3) { transform.position = value.get<Vector3>(); }
            else if (name == "scale" && value.getType() == PropertyType::Vector3) { transform.scale = value.get<Vector3>(); }
            else if (name == "rotation" && value.getType() == PropertyType::Quaternion)
            {
                transform.rotation = normalizeRotation(value.get<Quaternion>());
            }
            else { return "the transform has no " + std::string{Studio::toString(value.getType())} + " '" + std::string{name} + "'"; }
            return {};
        }

        PropertyValue remap(const PropertyValue& value, const IdMap& ids)
        {
            if (value.getType() == PropertyType::EntityReference)
            {
                const auto found = ids.find(value.get<PropertyValue::EntityReference>().id);
                return found != ids.end() ? PropertyValue{PropertyValue::EntityReference{found->second}} : value;
            }
            if (value.getType() == PropertyType::List)
            {
                auto list = value.get<PropertyValue::ListValue>();
                for (PropertyValue& item : list.items) { item = remap(item, ids); }
                return PropertyValue{std::move(list)};
            }
            return value;
        }

        /**
         * @brief Gives a value the type its field declares.
         *
         * A scene read by a program that does not know the component holds what the JSON alone could
         * tell: an enum is a string there, a quaternion four numbers, a whole number a float.
         */
        PropertyValue retype(const PropertyValue& value, const ComponentTypeInfo& type, const std::string& name)
        {
            for (const PropertyDescriptor& property : type.descriptor.properties)
            {
                if (property.name != name && std::ranges::find(property.formerNames, name) == property.formerNames.end()) { continue; }
                if (value.getType() == property.type) { return value; }
                const JsonValue json = value.toJson();
                return Studio::studioJsonMatchesPropertyType(json, property) ? Studio::propertyValueFromJson(json, property) : value;
            }
            return value;
        }

        SceneInstance instantiate(World& world, const std::vector<StudioEntity>& source, Entity* root, const IdMap* ids)
        {
            SceneInstance result;
            std::unordered_map<Uuid, Entity*> made;
            const auto identity = [&](const Uuid& id) {
                if (ids == nullptr) { return id; }
                const auto found = ids->find(id);
                return found != ids->end() ? found->second : id;
            };

            for (const StudioEntity& entity : source)
            {
                Entity& created = world.createEntity(entity.getName(), nullptr, identity(entity.getId()));
                created.setSortOrder(entity.getSortOrder());
                created.setEnabled(entity.isEnabled());
                made.emplace(entity.getId(), &created);
            }
            for (const StudioEntity& entity : source)
            {
                Entity& created = *made.at(entity.getId());
                const auto parent = made.find(entity.getParentId());
                if (parent != made.end()) { created.setParent(parent->second, false); }
                else { created.setParent(root, false); result.roots.push_back(&created); }
            }

            std::vector<std::pair<Component*, const ComponentTypeInfo*>> connecting;
            for (const StudioEntity& entity : source)
            {
                Entity& created = *made.at(entity.getId());
                const auto problem = [&](SceneProblem::Kind kind, std::string text) {
                    result.problems.push_back({kind, created.id(), "entity '" + entity.getName() + "': " + std::move(text)});
                };
                for (const StudioComponent& stored : entity.getComponents())
                {
                    if (stored.getTypeId() == Ids::kTransform)
                    {
                        for (const auto& [name, value] : stored.getProperties())
                        {
                            if (const std::string why = setTransformField(created.transform(), name, value); !why.empty())
                            {
                                problem(SceneProblem::Kind::UnknownField, why);
                            }
                        }
                        continue;
                    }
                    const ComponentTypeInfo* type = world.types().find(stored.getTypeId());
                    if (type == nullptr)
                    {
                        problem(SceneProblem::Kind::MissingType, "there is no component type '" + stored.getTypeId() + "'");
                        continue;
                    }
                    std::unique_ptr<Component> component = type->create();
                    for (const auto& [name, raw] : stored.getProperties())
                    {
                        const PropertyValue value = retype(ids != nullptr ? remap(raw, *ids) : raw, *type, name);
                        const std::string why = type->setField(*component, name, value);
                        if (why.empty()) { continue; }
                        const bool unknown = why.find(" has no field ") != std::string::npos;
                        problem(unknown ? SceneProblem::Kind::UnknownField : SceneProblem::Kind::WrongValue, why);
                    }
                    // Before the component joins its entity: in a running world that initialises it.
                    type->connectReferences(*component, world);
                    connecting.emplace_back(&created.addComponent(std::move(component), type), type);
                }
            }

            for (const auto& [component, type] : connecting)
            {
                for (std::size_t i = 0; i < type->fields.size(); ++i)
                {
                    if (type->descriptor.properties[i].type != PropertyType::EntityReference) { continue; }
                    const Uuid target = type->fields[i].read(*component).get<PropertyValue::EntityReference>().id;
                    if (!target.isValid() || world.find(target) != nullptr) { continue; }
                    result.problems.push_back({SceneProblem::Kind::MissingEntity, component->entity().id(),
                        "entity '" + component->entity().name() + "': " + type->id() + "."
                            + type->descriptor.properties[i].name + " names an entity this scene does not have"});
                }
            }
            return result;
        }
    }

    namespace
    {
        /** @brief Always the same for the same two, and none that either of them has. */
        Uuid within(const Uuid& outer, const Uuid& inner)
        {
            std::uint64_t a = 0x9e3779b97f4a7c15ull, b = 0xc2b2ae3d27d4eb4full;
            for (const Uuid* one : {&outer, &inner})
            {
                for (const std::uint8_t byte : one->getBytes())
                {
                    a = (a ^ byte) * 0x100000001b3ull;
                    b = (b ^ (byte + (a >> 56))) * 0x9e3779b97f4a7c15ull;
                    b ^= b >> 29;
                }
            }
            std::array<std::uint8_t, 16> bytes{};
            for (std::size_t i = 0; i < 8; ++i) { bytes[i] = static_cast<std::uint8_t>(a >> (8 * i)); bytes[i + 8] = static_cast<std::uint8_t>(b >> (8 * i)); }
            bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0f) | 0x80);
            bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3f) | 0x80);
            return Uuid{bytes};
        }

        void include(World& world, SceneInstance& into, std::vector<std::string>& open)
        {
            std::vector<SceneInclude*> asked;
            for (Entity* root : into.roots)
            {
                std::vector<Entity*> below{root};
                for (std::size_t i = 0; i < below.size(); ++i)
                {
                    if (auto* one = below[i]->get<SceneInclude>(); one != nullptr && one->isEnabled() && !one->scene.empty()) { asked.push_back(one); }
                    below.insert(below.end(), below[i]->children().begin(), below[i]->children().end());
                }
            }
            for (SceneInclude* one : asked)
            {
                const auto problem = [&](const std::string& why) {
                    into.problems.push_back({SceneProblem::Kind::MissingScene, one->entity().id(), "entity '" + one->entity().name() + "': the scene '" + one->scene + "' " + why});
                };
                if (std::ranges::find(open, one->scene) != open.end()) { problem("includes itself"); continue; }
                const std::shared_ptr<const Studio::SceneDocument> scene = world.readScene(one->scene);
                if (scene == nullptr) { problem("cannot be read"); continue; }
                if (scene->getCoordinates() != world.coordinates()) { problem("has its Y axis the other way"); continue; }
                IdMap ids;
                for (const StudioEntity& entity : scene->getEntities()) { ids.emplace(entity.getId(), within(one->entity().id(), entity.getId())); }
                SceneInstance made = instantiate(world, scene->getEntities(), &one->entity(), &ids);
                open.push_back(one->scene);
                include(world, made, open);
                open.pop_back();
                into.problems.insert(into.problems.end(), made.problems.begin(), made.problems.end());
                for (Entity* root : made.roots)
                {
                    std::vector<Entity*> below{root};
                    for (std::size_t i = 0; i < below.size(); ++i)
                    {
                        if (auto* camera = below[i]->get<Camera>()) { camera->isPrimary = false; }
                        below.insert(below.end(), below[i]->children().begin(), below[i]->children().end());
                    }
                }
            }
        }
    }

    SceneInstance instantiateScene(World& world, const Studio::SceneDocument& scene)
    {
        world.setEnvironment(scene.getEnvironment());
        SceneInstance made = instantiate(world, scene.getEntities(), nullptr, nullptr);
        std::vector<std::string> open;
        include(world, made, open);
        return made;
    }

    World::SceneReader sceneReaderFor(std::string projectRoot, std::shared_ptr<const ComponentTypes> types)
    {
        struct Kept { std::filesystem::file_time_type written; std::shared_ptr<const Studio::SceneDocument> scene; };
        auto kept = std::make_shared<std::unordered_map<std::string, Kept>>();
        return [root = std::filesystem::path{std::move(projectRoot)}, types = std::move(types), kept](const std::string& path) -> std::shared_ptr<const Studio::SceneDocument> {
            const std::filesystem::path file = (root / path).lexically_normal();
            std::error_code error;
            const auto written = std::filesystem::last_write_time(file, error);
            if (error) { return nullptr; }
            if (const auto found = kept->find(path); found != kept->end() && found->second.written == written) { return found->second.scene; }
            Studio::ComponentRegistry registry;
            Studio::registerBuiltinComponents(registry);
            for (const ComponentTypeInfo* type : types->all()) { if (!type->builtIn) { registry.registerComponent(type->descriptor); } }
            auto scene = std::make_shared<Studio::SceneDocument>();
            if (!scene->loadFromFile(file.generic_string(), registry).succeeded) { return nullptr; }
            (*kept)[path] = {written, scene};
            return scene;
        };
    }

    SceneInstance instantiateEntities(World& world, const std::vector<StudioEntity>& entities, Entity* parent)
    {
        IdMap ids;
        for (const StudioEntity& entity : entities) { ids.emplace(entity.getId(), Uuid::generate()); }
        return instantiate(world, entities, parent, &ids);
    }

    World::PrefabFactory prefabFactoryFor(const Studio::AssetDatabase& assets)
    {
        // Read once per prefab: a game may create hundreds of the same one.
        auto cache = std::make_shared<std::unordered_map<Uuid, Studio::PrefabDocument>>();
        return [&assets, cache](World& world, const Uuid& id, Entity* parent) -> Entity* {
            auto found = cache->find(id);
            if (found == cache->end())
            {
                const Studio::AssetRecord* record = assets.find(id);
                if (record == nullptr) { return nullptr; }
                Studio::ComponentRegistry registry;
                Studio::registerBuiltinComponents(registry);
                for (const ComponentTypeInfo* type : world.types().all())
                {
                    if (!type->builtIn) { registry.registerComponent(type->descriptor); }
                }
                Studio::PrefabDocument prefab;
                const auto loaded = prefab.loadFromFile(assets.resolvePath(record->sourcePath), registry);
                if (!loaded.succeeded) { world.log(LogLevel::Error, loaded.errorMessage); return nullptr; }
                found = cache->emplace(id, std::move(prefab)).first;
            }
            const SceneInstance made = instantiateEntities(world, found->second.getEntities(), parent);
            for (const SceneProblem& problem : made.problems) { world.log(LogLevel::Warning, problem.message); }
            return made.roots.empty() ? nullptr : made.roots.front();
        };
    }

    std::string setLiveProperty(World& world, const Uuid& id, std::string_view typeId, std::string_view property,
                                const PropertyValue& value)
    {
        Entity* entity = world.find(id);
        if (entity == nullptr) { return "there is no entity " + id.toString(); }
        if (typeId == Ids::kTransform) { return setTransformField(entity->transform(), property, value); }
        Component* component = entity->findComponent(typeId);
        if (component == nullptr) { return "'" + entity->name() + "' has no " + std::string{typeId}; }
        const ComponentTypeInfo& type = *component->type();
        const std::string why = type.setField(*component, property, retype(value, type, std::string{property}));
        if (why.empty()) { type.connectReferences(*component, world); }
        return why;
    }

    JsonValue describeWorld(const World& world)
    {
        JsonValue root = JsonValue::makeObject();
        root.set("coordinates", JsonValue{Studio::toString(world.coordinates())});
        root.set("time", JsonValue{world.time()});
        root.set("fixedSteps", JsonValue{static_cast<std::int64_t>(world.fixedStepCount())});
        JsonValue list = JsonValue::makeArray();
        for (const Entity* entity : world.entities())
        {
            JsonValue entry = JsonValue::makeObject();
            entry.set("id", JsonValue{entity->id().toString()});
            entry.set("name", JsonValue{entity->name()});
            entry.set("active", JsonValue{entity->isActive()});
            const Studio::WorldTransform at = entity->transform().world();
            entry.set("position", PropertyValue{at.position}.toJson());
            entry.set("rotation", PropertyValue{at.rotation}.toJson());
            entry.set("scale", PropertyValue{at.scale}.toJson());
            JsonValue components = JsonValue::makeObject();
            for (const std::unique_ptr<Component>& component : entity->components())
            {
                if (component->type() == nullptr) { continue; }
                JsonValue fields = JsonValue::makeObject();
                for (std::size_t i = 0; i < component->type()->fields.size(); ++i)
                {
                    fields.set(component->type()->descriptor.properties[i].name,
                               component->type()->fields[i].read(*component).toJson());
                }
                components.set(component->type()->id(), std::move(fields));
            }
            entry.set("components", std::move(components));
            list.append(std::move(entry));
        }
        root.set("entities", std::move(list));
        return root;
    }
}
