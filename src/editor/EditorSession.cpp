// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Editor/EditorSession.hpp"

#include <algorithm>
#include <filesystem>

#include "CNA/Studio/Assets/AssetReimport.hpp"
#include "CNA/Studio/Project/ProjectCreation.hpp"
#include "CNA/Studio/Project/ProjectTemplate.hpp"
#include "CNA/Studio/Project/StudioExternalEditor.hpp"
#include "CNA/Studio/ProjectCommands.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/EntityArchetypes.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/Scene/SceneCoordinates.hpp"
#include "CNA/Studio/Scene/SceneLock.hpp"

namespace CNA::Studio::Editor
{
    EditorSession::EditorSession()
    {
        studio_.setLogSink([this](LogSeverity severity, const std::string& text) {
            const bool fromGame = text.starts_with("[game] ");
            log_.append(severity, fromGame ? LogSource::Game : LogSource::Studio, fromGame ? text.substr(7) : text);
        });
        StudioPreferencesDocument stored = preferencesStore_.load();
        if (!stored.problem.empty()) { studio_.log(LogSeverity::Warning, stored.problem); }
        preferences_ = std::move(stored.preferences);
        applyPreferences();
    }

    void EditorSession::applyPreferences()
    {
        recovery_.setIntervalSeconds(preferences_.autosaveSeconds);
        game_.setBuildJobs(preferences_.buildJobs);
    }

    std::string EditorSession::setPreferences(const StudioPreferences& preferences)
    {
        preferences_ = studioClampPreferences(preferences);
        applyPreferences();
        std::string problem;
        (void)preferencesStore_.save(preferences_, &problem);
        return problem;
    }

    std::string EditorSession::openInExternalEditor(const std::string& path, int line)
    {
        const std::filesystem::path root = studio_.getProject().getRootPath();
        std::string problem;
        (void)studioOpenInExternalEditor({preferences_.externalEditor, root.string(), path.empty() ? std::string{} : (root / path).string(), line}, nullptr, &problem);
        return problem;
    }

    bool EditorSession::openProject(const std::string& path)
    {
        game_.stop();
        std::string problem;
        const bool opened = studio_.openProject(path, &problem);
        if (!opened) { studio_.log(LogSeverity::Error, "Cannot open '" + path + "': " + problem); }
        folderTimes_.clear();
        toldFailures_.clear();
        (void)imports_.cancel(jobs_);
        assetChanged({});
        if (opened)
        {
            (void)imports_.request(studioAssetsNeedingReimport(studio_.getAssets()));
            shortcuts_ = StudioAssetShortcutStore{StudioAssetShortcutStore::defaultPathFor(studio_.getProject().getFilePath())}.load();
            if (shortcuts_.prune(studio_.getAssets()) > 0) { keepShortcuts(); }
            if (!projectLock_.take(studio_.getProject().getFilePath()))
            {
                studio_.log(LogSeverity::Warning, "The project is open in another Studio too" + (projectLock_.otherProcess() > 0 ? " (process " + std::to_string(projectLock_.otherProcess()) + ")" : std::string{})
                                                      + ". Each of the two overwrites what the other saves.");
            }
            // The other one is alive, and what it has not saved is no work left behind.
            if (projectLock_.isHeldElsewhere()) { recovery_.reset(); } else { (void)recovery_.scan(); }
            seenScene_ = {};
            (void)recent_.remember(studio_.getProject().getFilePath(), studio_.getProject().getName(), std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
        }
        ++sceneRevision_;
        changed();
        return opened;
    }

    std::string EditorSession::createProject(const std::string& name, const std::string& directory, const std::string& templateId)
    {
        StudioTemplateCatalogue templates;
        for (const std::string& path : studioTemplateSearchPaths({})) { (void)templates.addSearchPath(path); }
        const StudioNewProjectResult made = createStudioProject({name, directory, templateId, {}}, templates, studio_.getLanguages());
        if (!made.succeeded()) { return made.problems.empty() ? "the project was not created" : made.problems.front().message; }
        for (const std::string& warning : made.warnings) { studio_.log(LogSeverity::Warning, warning); }
        return openProject(made.projectFilePath) ? std::string{} : "the project was created and could not be opened";
    }

    bool EditorSession::openScene(const std::string& path)
    {
        std::string problem;
        const bool opened = studio_.openScene(path, &problem);
        if (opened && !projectLock_.isHeldElsewhere() && !recovery_.hasRecoverable()) { (void)recovery_.scan(); }
        if (!opened) { studio_.log(LogSeverity::Error, "Cannot open '" + path + "': " + problem); }
        ++sceneRevision_;
        changed();
        return opened;
    }

    void EditorSession::newScene(const std::string& name, SceneCoordinates coordinates)
    {
        studio_.newScene(name, coordinates);
        ++sceneRevision_;
        changed();
    }

    bool EditorSession::save(const std::string& path, bool overwrite)
    {
        if (path.empty() && studio_.getScenePath().empty()) { return false; }
        const bool saved = path.empty() ? studio_.saveScene({}, overwrite) : studio_.saveSceneAs(path);
        if (saved) { recovery_.discardForCurrentScene(); studio_.log(LogSeverity::Info, "Saved " + studio_.getScenePath()); }
        changed();
        return saved;
    }

    bool EditorSession::recover()
    {
        const bool recovered = recovery_.recover();
        ++sceneRevision_;
        changed();
        return recovered;
    }

    std::string EditorSession::title() const
    {
        if (!studio_.hasProject()) { return "CNA Studio"; }
        const std::string scene = studio_.getScenePath().empty() ? studio_.getScene().getName()
                                                                 : std::filesystem::path{studio_.getScenePath()}.filename().string();
        return scene + (isModified() ? "* - " : " - ") + studio_.getProject().getName() + " - CNA Studio";
    }

    bool EditorSession::execute(std::unique_ptr<StudioCommand> command, bool interaction)
    {
        if (command == nullptr) { return false; }
        CommandHistory& history = studio_.getHistory();
        if (!studio_.execute(std::move(command), interaction ? MergePolicy::MergeWithPrevious : MergePolicy::NewEntry)) { changed(); return false; }
        // A command that continued the one before was merged into it; either way it is the last one.
        if (history.getCursor() > 0) { mirror(history.getCommandAt(history.getCursor() - 1)); }
        changed();
        return true;
    }

    void EditorSession::resizeTilemap(const Uuid& entity, int columns, int rows, bool interaction)
    {
        const StudioEntity* found = scene().findEntity(entity);
        const StudioComponent* map = found != nullptr ? found->findComponent(BuiltinComponentIds::kTilemap) : nullptr;
        if (map == nullptr) { return; }
        if (!interaction || !resized_ || resized_->entity != entity || resized_->revision != revision())
        {
            resized_ = ResizedTilemap{entity, readTilemapGrid(*map, studio_.getComponentRegistry().find(BuiltinComponentIds::kTilemap)), 0};
        }
        const TilemapGrid grid = resizeTilemapGrid(resized_->before, std::clamp(columns, 0, 4096), std::clamp(rows, 0, 4096));
        auto command = std::make_unique<CompositeCommand>("Resize Tilemap", "resize-tilemap/" + entity.toString());
        const auto set = [&](const char* name, PropertyValue value) {
            command->add(std::make_unique<SetPropertyCommand>(studio_.getScene(), entity, BuiltinComponentIds::kTilemap, name, std::move(value)));
        };
        set(TilemapKeys::kColumns, PropertyValue{static_cast<std::int64_t>(grid.columns)});
        set(TilemapKeys::kRows, PropertyValue{static_cast<std::int64_t>(grid.rows)});
        set(TilemapKeys::kTiles, grid.toPropertyValue());
        execute(std::move(command), interaction);
        resized_->revision = revision();
    }

    void EditorSession::mirror(const StudioCommand* command)
    {
        const auto send = [this](const Uuid& entity, const std::string& component, const std::string& property) {
            const StudioEntity* found = scene().findEntity(entity);
            const StudioComponent* holder = found != nullptr ? found->findComponent(component) : nullptr;
            if (holder != nullptr && holder->hasProperty(property)) { (void)game_.mirrorEdit(entity, component, property, holder->getProperty(property)); }
        };
        if (const auto* set = dynamic_cast<const SetPropertyCommand*>(command)) { send(set->getEntityId(), set->getComponentTypeId(), set->getPropertyName()); }
        else if (const auto* painted = dynamic_cast<const PaintTilesCommand*>(command)) { send(painted->getEntityId(), BuiltinComponentIds::kTilemap, TilemapKeys::kTiles); }
        else if (const auto* several = dynamic_cast<const CompositeCommand*>(command))
        {
            for (const std::unique_ptr<StudioCommand>& one : several->getCommands()) { mirror(one.get()); }
        }
        else if (const auto* moved = dynamic_cast<const TransformEntitiesCommand*>(command))
        {
            for (const EntityTransformEdit& edit : moved->getEdits())
            {
                for (const char* property : {"position", "rotation", "scale"}) { send(edit.entityId, BuiltinComponentIds::kTransform, property); }
            }
        }
    }

    bool EditorSession::undo()
    {
        CommandHistory& history = studio_.getHistory();
        if (!history.undo())
        {
            if (const std::string why = history.takeFailure(); !why.empty()) { studio_.log(LogSeverity::Error, "Not undone: " + why); changed(); }
            return false;
        }
        mirror(history.getCommandAt(history.getCursor()));
        filesMayHaveChanged(history.getCommandAt(history.getCursor()));
        studio_.pruneSelection();
        changed();
        return true;
    }

    void EditorSession::goToStep(std::size_t steps)
    {
        const CommandHistory& history = studio_.getHistory();
        while (history.getCursor() > steps && undo()) {}
        while (history.getCursor() < steps && redo()) {}
    }

    bool EditorSession::redo()
    {
        CommandHistory& history = studio_.getHistory();
        if (!history.redo())
        {
            if (const std::string why = history.takeFailure(); !why.empty()) { studio_.log(LogSeverity::Error, "Not done again: " + why); changed(); }
            return false;
        }
        mirror(history.getCommandAt(history.getCursor() - 1));
        filesMayHaveChanged(history.getCommandAt(history.getCursor() - 1));
        studio_.pruneSelection();
        changed();
        return true;
    }

    void EditorSession::select(const Uuid& entity, bool toggle)
    {
        if (!entity.isValid()) { if (!toggle) { studio_.clearSelection(); studio_.selectAsset({}); } }
        else if (toggle) { studio_.toggleSelection(entity); }
        else { studio_.select(entity); }
        changed();
    }

    void EditorSession::setSelection(std::vector<Uuid> entities)
    {
        if (entities == studio_.getSelection()) { return; }
        studio_.setSelection(std::move(entities));
        changed();
    }

    std::vector<Uuid> EditorSession::selectedRoots() const
    {
        const std::vector<Uuid> chosen = withoutLocked(scene(), studio_.getSelection());
        std::vector<Uuid> roots;
        for (const Uuid& id : chosen)
        {
            if (scene().findEntity(id) != nullptr
                && std::none_of(chosen.begin(), chosen.end(), [&](const Uuid& other) { return other != id && scene().isAncestorOf(other, id); }))
            {
                roots.push_back(id);
            }
        }
        return roots;
    }

    Uuid EditorSession::create(const std::string& archetype, const Uuid& parent, const std::optional<StudioVector3>& position)
    {
        const StudioEntityArchetype* found = studioFindEntityArchetype(archetype);
        if (found == nullptr) { return {}; }
        StudioEntity entity = studioMakeArchetypeEntity(*found, studio_.getComponentRegistry());
        entity.setParentId(parent);
        const bool interface_ = entity.findComponent(BuiltinComponentIds::kUiElement) != nullptr;
        if (interface_ && !parent.isValid())
        {
            // Into the panel or menu that is selected, or beside the button that is.
            for (const StudioEntity* above = scene().findEntity(studio_.getPrimarySelection()); above != nullptr; above = scene().findEntity(above->getParentId()))
            {
                const auto has = [&](const char* type) { return above->findComponent(type) != nullptr; };
                if (!has(BuiltinComponentIds::kUiElement) || has(BuiltinComponentIds::kUiButton) || has(BuiltinComponentIds::kText) || has(BuiltinComponentIds::kUiSlider) || has(BuiltinComponentIds::kUiProgress)) { continue; }
                entity.setParentId(above->getId());
                break;
            }
        }
        if (scene().getCoordinates() == SceneCoordinates::YUp) { studioPrepareFor3D(entity); }
        if (StudioComponent* transform = entity.findComponent(BuiltinComponentIds::kTransform); transform != nullptr && position)
        {
            transform->setProperty("position", interface_ ? StudioVector3{} : *position);
            // Counted from a corner of the window: a little inside it.
            if (entity.findComponent(BuiltinComponentIds::kOnScreen) != nullptr)
            {
                // (An element of the interface hangs on the middle.)
                transform->setProperty("position", StudioVector3{20.0f, scene().getCoordinates() == SceneCoordinates::YUp ? -20.0f : 20.0f, 0.0f});
            }
        }
        if (StudioComponent* text = entity.findComponent(BuiltinComponentIds::kText)) { text->setProperty("font", PropertyValue::AssetReference{defaultFont()}); }
        const Uuid id = entity.getId();
        execute(std::make_unique<CreateEntityCommand>(studio_.getScene(), std::move(entity)));
        select(id);
        return id;
    }

    void EditorSession::deleteSelection()
    {
        const std::vector<Uuid> roots = selectedRoots();
        if (roots.empty()) { return; }
        auto all = std::make_unique<CompositeCommand>(roots.size() == 1 ? "Delete entity" : "Delete entities");
        for (const Uuid& id : roots) { all->add(std::make_unique<DeleteEntityCommand>(studio_.getScene(), id)); }
        execute(std::move(all));
        studio_.pruneSelection();
    }

    Uuid EditorSession::groupSelection()
    {
        const std::vector<Uuid> roots = selectedRoots();
        if (roots.empty()) { return {}; }
        // Beside its members when they have one parent, else at the top.
        Uuid parent = scene().findEntity(roots.front())->getParentId();
        StudioVector3 middle;
        for (const Uuid& id : roots)
        {
            if (scene().findEntity(id)->getParentId() != parent) { parent = {}; }
            if (const auto world = computeWorldTransform(scene(), id)) { middle = add(middle, scale(world->position, 1.0f / static_cast<float>(roots.size()))); }
        }
        WorldTransform above, here;
        here.position = middle;
        if (parent.isValid()) { above = computeWorldTransform(scene(), parent).value_or(WorldTransform{}); }
        const WorldTransform local = localTransformUnder(here, above);

        StudioEntity group = studioMakeArchetypeEntity(*studioFindEntityArchetype("empty"), studio_.getComponentRegistry());
        group.setName("Group");
        group.setParentId(parent);
        if (StudioComponent* transform = group.findComponent(BuiltinComponentIds::kTransform))
        {
            transform->setProperty("position", local.position);
            transform->setProperty("rotation", local.rotation);
            transform->setProperty("scale", local.scale);
        }
        const Uuid id = group.getId();
        auto all = std::make_unique<CompositeCommand>("Group");
        all->add(std::make_unique<CreateEntityCommand>(studio_.getScene(), std::move(group)));
        for (const Uuid& root : roots) { all->add(std::make_unique<ReparentEntityCommand>(studio_.getScene(), root, id)); }
        execute(std::move(all));
        select(id);
        return id;
    }

    bool EditorSession::canUngroup() const
    {
        const std::vector<Uuid> roots = selectedRoots();
        return std::any_of(roots.begin(), roots.end(), [this](const Uuid& id) { return !scene().getChildren(id).empty(); });
    }

    bool EditorSession::ungroupSelection()
    {
        auto all = std::make_unique<CompositeCommand>("Ungroup");
        std::vector<Uuid> freed;
        for (const Uuid& id : selectedRoots())
        {
            const std::vector<Uuid> children = scene().getChildren(id);
            if (children.empty()) { continue; }
            const StudioEntity* group = scene().findEntity(id);
            for (const Uuid& child : children) { all->add(std::make_unique<ReparentEntityCommand>(studio_.getScene(), child, group->getParentId())); }
            freed.insert(freed.end(), children.begin(), children.end());
            // Only what has nothing of its own is a mere group; a model with parts under it stays.
            if (group->getComponents().size() == 1 && group->findComponent(BuiltinComponentIds::kTransform) != nullptr)
            {
                all->add(std::make_unique<DeleteEntityCommand>(studio_.getScene(), id));
            }
        }
        if (all->isEmpty()) { return false; }
        execute(std::move(all));
        studio_.setSelection(std::move(freed));
        return true;
    }

    void EditorSession::duplicateSelection()
    {
        std::vector<Uuid> made;
        auto all = std::make_unique<CompositeCommand>("Duplicate");
        for (const Uuid& id : selectedRoots())
        {
            auto copy = std::make_unique<DuplicateEntityCommand>(studio_.getScene(), id);
            if (!copy->isValid()) { continue; }
            made.push_back(copy->getEntityId());
            all->add(std::move(copy));
        }
        if (all->isEmpty()) { return; }
        execute(std::move(all));
        studio_.setSelection(made);
        changed();
    }

    bool EditorSession::rename(const Uuid& entity, const std::string& name)
    {
        const StudioEntity* found = scene().findEntity(entity);
        if (found == nullptr || name.empty() || found->getName() == name) { return false; }
        execute(std::make_unique<RenameEntityCommand>(studio_.getScene(), entity, name));
        return true;
    }

    bool EditorSession::reparent(const Uuid& entity, const Uuid& parent)
    {
        const StudioEntity* found = scene().findEntity(entity);
        if (found == nullptr || entity == parent || found->getParentId() == parent || scene().isAncestorOf(entity, parent)) { return false; }
        execute(std::make_unique<ReparentEntityCommand>(studio_.getScene(), entity, parent));
        return true;
    }

    namespace
    {
        bool isCollider(const std::string& typeId)
        {
            return typeId == BuiltinComponentIds::kBoxCollider || typeId == BuiltinComponentIds::kSphereCollider || typeId == BuiltinComponentIds::kCapsuleCollider;
        }
        bool hasCollider(const SceneDocument& scene, const Uuid& entity)
        {
            const StudioEntity* found = scene.findEntity(entity);
            if (found == nullptr) { return false; }
            for (const char* type : {BuiltinComponentIds::kBoxCollider, BuiltinComponentIds::kSphereCollider, BuiltinComponentIds::kCapsuleCollider, BuiltinComponentIds::kTilemapCollider, BuiltinComponentIds::kModelCollider})
            {
                if (found->findComponent(type) != nullptr) { return true; }
            }
            return std::ranges::any_of(scene.getChildren(entity), [&](const Uuid& child) { return hasCollider(scene, child); });
        }
    }

    std::vector<std::pair<std::string, std::string>> EditorSession::choicesFor(const std::string& typeAndProperty)
    {
        const bool joints = typeAndProperty == std::string{BuiltinComponentIds::kFollowJoint} + "/joint";
        if (!joints && typeAndProperty != std::string{BuiltinComponentIds::kModelAnimation} + "/clip") { return {}; }
        const StudioEntity* entity = scene().findEntity(studio_.getPrimarySelection());
        if (entity != nullptr && joints) { entity = scene().findEntity(entity->getParentId()); }
        const StudioComponent* shown = entity != nullptr ? entity->findComponent(BuiltinComponentIds::kModelRenderer) : nullptr;
        if (shown == nullptr) { return {}; }
        const Uuid id = shown->getPropertyOrDefault("model", studio_.getComponentRegistry().find(shown->getTypeId())).get<PropertyValue::AssetReference>().id;
        const MeshData* model = studio_.getMeshes().get(studio_.getAssets(), id);
        // One that plays the animations of another model has the names of those.
        if (const StudioComponent* animation = joints ? nullptr : entity->findComponent(BuiltinComponentIds::kModelAnimation))
        {
            const Uuid other = animation->getPropertyOrDefault("movesFrom", studio_.getComponentRegistry().find(animation->getTypeId())).get<PropertyValue::AssetReference>().id;
            if (const MeshData* moves = other.isValid() ? studio_.getMeshes().get(studio_.getAssets(), other) : nullptr) { model = moves; }
        }
        std::vector<std::pair<std::string, std::string>> choices;
        if (model == nullptr || (joints ? model->nodes.empty() : model->clips.empty())) { return choices; }
        choices.emplace_back(joints ? "(none)" : "(the first)", "");
        if (joints) { for (const ModelNode& node : model->nodes) { choices.emplace_back(node.name, node.name); } }
        else { for (const ModelClip& clip : model->clips) { choices.emplace_back(clip.name, clip.name); } }
        return choices;
    }

    bool EditorSession::planComponent(CompositeCommand& plan, const Uuid& entity, const std::string& typeId)
    {
        auto command = std::make_unique<AddComponentCommand>(studio_.getScene(), studio_.getComponentRegistry(), entity, typeId);
        if (!command->isValid()) { return false; }
        plan.add(std::move(command));
        const auto set = [&](const char* property, PropertyValue value) {
            plan.add(std::make_unique<SetPropertyCommand>(studio_.getScene(), entity, typeId, property, std::move(value)));
        };
        if (typeId.starts_with("CNA.Ui") && typeId != BuiltinComponentIds::kUiElement && scene().findEntity(entity)->findComponent(BuiltinComponentIds::kUiElement) == nullptr)
        {
            (void)planComponent(plan, entity, BuiltinComponentIds::kUiElement);
        }
        if (typeId == BuiltinComponentIds::kText) { set("font", PropertyValue{PropertyValue::AssetReference{defaultFont()}}); }
        if (typeId == BuiltinComponentIds::kRigidBody && !hasCollider(scene(), entity))
        {
            const StudioComponent* mesh = scene().findEntity(entity)->findComponent(BuiltinComponentIds::kMeshRenderer);
            const bool round = mesh != nullptr && mesh->getPropertyOrDefault("shape", studio_.getComponentRegistry().find(BuiltinComponentIds::kMeshRenderer)).get<PropertyValue::EnumValue>().name == "Sphere";
            (void)planComponent(plan, entity, round ? BuiltinComponentIds::kSphereCollider : BuiltinComponentIds::kBoxCollider);
        }
        if (typeId == BuiltinComponentIds::kCharacter)
        {
            // Units are pixels in a flat scene.
            if (scene().getCoordinates() == SceneCoordinates::YDown) { set("stepHeight", PropertyValue{12.0f}); }
            const StudioEntity* found = scene().findEntity(entity);
            const auto has = [&](const char* type) { return found->findComponent(type) != nullptr; };
            if (!has(BuiltinComponentIds::kBoxCollider) && !has(BuiltinComponentIds::kSphereCollider) && !has(BuiltinComponentIds::kCapsuleCollider) && !has(BuiltinComponentIds::kModelCollider))
            {
                (void)planComponent(plan, entity, BuiltinComponentIds::kCapsuleCollider);
            }
        }
        if (typeId == BuiltinComponentIds::kJoint)
        {
            const StudioEntity* above = scene().findEntity(entity);
            while (above != nullptr && above->findComponent(BuiltinComponentIds::kRigidBody) == nullptr) { above = scene().findEntity(above->getParentId()); }
            if (above == nullptr) { (void)planComponent(plan, entity, BuiltinComponentIds::kRigidBody); }
        }
        if (typeId == BuiltinComponentIds::kVehicle)
        {
            if (scene().getCoordinates() == SceneCoordinates::YDown)
            {
                // Units are pixels here, and a hundred of them fall like a metre.
                set("topSpeed", PropertyValue{1200.0f});
                set("acceleration", PropertyValue{400.0f});
                set("braking", PropertyValue{600.0f});
            }
            if (scene().findEntity(entity)->findComponent(BuiltinComponentIds::kRigidBody) == nullptr)
            {
                (void)planComponent(plan, entity, BuiltinComponentIds::kRigidBody);
                plan.add(std::make_unique<SetPropertyCommand>(studio_.getScene(), entity, BuiltinComponentIds::kRigidBody, "mass", PropertyValue{1000.0f}));
            }
        }
        if (typeId == BuiltinComponentIds::kWheel)
        {
            const bool flat = scene().getCoordinates() == SceneCoordinates::YDown;
            const StudioEntity* found = scene().findEntity(entity);
            const StudioEntity* above = scene().findEntity(found->getParentId());
            if (flat) { set("travel", PropertyValue{8.0f}); }
            else if (above != nullptr && above->findComponent(BuiltinComponentIds::kVehicle) != nullptr)
            {
                // Those in front steer.
                const StudioComponent* stands = found->findComponent(BuiltinComponentIds::kTransform);
                if (stands != nullptr && stands->getPropertyOrDefault("position", studio_.getComponentRegistry().find(BuiltinComponentIds::kTransform)).get<StudioVector3>().z < 0.0f) { set("steer", PropertyValue{30.0f}); }
            }
            if (const auto seen = extentOf ? extentOf(entity) : std::nullopt)
            {
                const float x = seen->second.x - seen->first.x, y = seen->second.y - seen->first.y, z = seen->second.z - seen->first.z;
                // It is as wide as it is along its axle, and as high as it is long across that.
                const float uneven[3]{std::fabs(y - z), std::fabs(x - z), std::fabs(x - y)};
                const float least = flat ? uneven[2] : std::min({uneven[0], uneven[1], uneven[2]});
                const auto [high, wide] = least == uneven[2] ? std::pair{std::max(x, y), z} : least == uneven[0] ? std::pair{std::max(y, z), x} : std::pair{std::max(x, z), y};
                set("radius", PropertyValue{high * 0.5f});
                set("width", PropertyValue{wide > 0.001f ? wide : flat ? 1.0f : 0.1f});
            }
        }
        if (typeId == BuiltinComponentIds::kParticleEmitter && scene().getCoordinates() == SceneCoordinates::YDown)
        {
            // Units are pixels here.
            set("speed", PropertyValue{120.0f});
            set("startSize", PropertyValue{16.0f});
            set("endSize", PropertyValue{4.0f});
        }
        const auto extent = isCollider(typeId) && extentOf ? extentOf(entity) : std::nullopt;
        if (!extent) { return true; }
        auto [low, high] = *extent;
        const bool flat = scene().getCoordinates() == SceneCoordinates::YDown;
        // A sheet lies on its collider; without thickness things would fall through it.
        if (!flat && high.y - low.y < 0.001f) { low.y -= 0.1f; }
        StudioVector3 size{high.x - low.x, high.y - low.y, high.z - low.z};
        if (size.x < 0.001f) { size.x = 0.1f; }
        if (size.z < 0.001f) { size.z = flat ? 1.0f : 0.1f; }
        const StudioVector3 center{(low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f, (low.z + high.z) * 0.5f};
        if (std::fabs(center.x) + std::fabs(center.y) + std::fabs(center.z) > 1.0e-4f) { set("center", PropertyValue{center}); }
        if (typeId == BuiltinComponentIds::kBoxCollider) { set("size", PropertyValue{size}); }
        else if (typeId == BuiltinComponentIds::kSphereCollider) { set("radius", PropertyValue{std::max({size.x, size.y, flat ? 0.0f : size.z}) * 0.5f}); }
        else
        {
            set("radius", PropertyValue{std::max(size.x, flat ? 0.0f : size.z) * 0.5f});
            set("height", PropertyValue{size.y});
        }
        return true;
    }

    bool EditorSession::addComponent(const Uuid& entity, const std::string& typeId)
    {
        auto plan = std::make_unique<CompositeCommand>("Add " + typeId);
        if (!planComponent(*plan, entity, typeId)) { return false; }
        execute(std::move(plan));
        return true;
    }

    bool EditorSession::removeComponent(const Uuid& entity, const std::string& typeId)
    {
        auto command = std::make_unique<RemoveComponentCommand>(studio_.getScene(), studio_.getComponentRegistry(), entity, typeId);
        if (!command->isValid()) { return false; }
        execute(std::move(command));
        return true;
    }

    void EditorSession::setProperty(const Uuid& entity, const std::string& component, const std::string& property,
                                    const PropertyValue& value, bool interaction)
    {
        const StudioEntity* found = scene().findEntity(entity);
        const StudioComponent* holder = found != nullptr ? found->findComponent(component) : nullptr;
        if (holder == nullptr || (holder->hasProperty(property) && holder->getProperty(property) == value)) { return; }
        if (component == BuiltinComponentIds::kTilemap && (property == TilemapKeys::kColumns || property == TilemapKeys::kRows))
        {
            const ComponentDescriptor* type = studio_.getComponentRegistry().find(component);
            const auto other = [&](const char* name) { return static_cast<int>(holder->getPropertyOrDefault(name, type).get<std::int64_t>()); };
            const int wanted = static_cast<int>(value.get<std::int64_t>());
            const bool columns = property == TilemapKeys::kColumns;
            resizeTilemap(entity, columns ? wanted : other(TilemapKeys::kColumns), columns ? other(TilemapKeys::kRows) : wanted, interaction);
            return;
        }
        execute(std::make_unique<SetPropertyCommand>(studio_.getScene(), entity, component, property, value), interaction);
    }

    namespace
    {
        /** @brief @p theirs with the parts of @p now in place that differ between @p before and @p now. */
        PropertyValue withChange(const PropertyValue& before, const PropertyValue& now, const PropertyValue& theirs)
        {
            if (before.getType() != now.getType() || theirs.getType() != now.getType()) { return now; }
            const auto pick = [](auto& into, const auto& a, const auto& b) { if (!(a == b)) { into = b; } };
            switch (now.getType())
            {
                case PropertyType::Vector2:
                {
                    const auto a = before.get<StudioVector2>(), b = now.get<StudioVector2>();
                    auto result = theirs.get<StudioVector2>();
                    pick(result.x, a.x, b.x); pick(result.y, a.y, b.y);
                    return PropertyValue{result};
                }
                case PropertyType::Vector3:
                {
                    const auto a = before.get<StudioVector3>(), b = now.get<StudioVector3>();
                    auto result = theirs.get<StudioVector3>();
                    pick(result.x, a.x, b.x); pick(result.y, a.y, b.y); pick(result.z, a.z, b.z);
                    return PropertyValue{result};
                }
                case PropertyType::Vector4:
                {
                    const auto a = before.get<StudioVector4>(), b = now.get<StudioVector4>();
                    auto result = theirs.get<StudioVector4>();
                    pick(result.x, a.x, b.x); pick(result.y, a.y, b.y); pick(result.z, a.z, b.z); pick(result.w, a.w, b.w);
                    return PropertyValue{result};
                }
                case PropertyType::Rectangle:
                {
                    const auto a = before.get<StudioRectangle>(), b = now.get<StudioRectangle>();
                    auto result = theirs.get<StudioRectangle>();
                    pick(result.x, a.x, b.x); pick(result.y, a.y, b.y); pick(result.width, a.width, b.width); pick(result.height, a.height, b.height);
                    return PropertyValue{result};
                }
                case PropertyType::Quaternion:
                {
                    // Edited as three angles, so the angles are what one of can change.
                    const StudioVector3 a = eulerDegreesOf(before.get<StudioQuaternion>()), b = eulerDegreesOf(now.get<StudioQuaternion>());
                    StudioVector3 result = eulerDegreesOf(theirs.get<StudioQuaternion>());
                    const auto turned = [](float& into, float from, float to) { if (std::fabs(from - to) > 0.001f) { into = to; } };
                    turned(result.x, a.x, b.x); turned(result.y, a.y, b.y); turned(result.z, a.z, b.z);
                    return PropertyValue{quaternionFromEulerDegrees(result)};
                }
                case PropertyType::Structure:
                {
                    const auto a = before.get<PropertyValue::StructureValue>(), b = now.get<PropertyValue::StructureValue>();
                    auto result = theirs.get<PropertyValue::StructureValue>();
                    for (const auto& [name, value] : b.fields)
                    {
                        const PropertyValue* old = a.find(name);
                        if (old == nullptr || !(*old == value)) { result.set(name, value); }
                    }
                    return PropertyValue{std::move(result)};
                }
                default: return now;
            }
        }
    }

    std::vector<Uuid> EditorSession::selectedWith(const std::string& component) const
    {
        std::vector<Uuid> found;
        const auto has = [&](const Uuid& id) {
            const StudioEntity* entity = scene().findEntity(id);
            return entity != nullptr && entity->findComponent(component) != nullptr;
        };
        const Uuid first = studio_.getPrimarySelection();
        if (has(first)) { found.push_back(first); }
        for (const Uuid& id : studio_.getSelection()) { if (id != first && has(id)) { found.push_back(id); } }
        return found;
    }

    void EditorSession::setPropertyOfSelected(const std::string& component, const std::string& property, const PropertyValue& value, bool interaction, bool whole)
    {
        const std::vector<Uuid> all = selectedWith(component);
        if (all.empty()) { return; }
        if (all.size() == 1) { setProperty(all.front(), component, property, value, interaction); return; }
        const ComponentDescriptor* type = studio_.getComponentRegistry().find(component);
        const auto valueOf = [&](const Uuid& id) { return scene().findEntity(id)->findComponent(component)->getPropertyOrDefault(property, type); };
        const PropertyValue before = valueOf(all.front());
        auto command = std::make_unique<CompositeCommand>("Change " + property + " of " + std::to_string(all.size()) + " entities", "several/" + component + "/" + property);
        bool changes = false;
        for (const Uuid& id : all)
        {
            const PropertyValue theirs = valueOf(id);
            PropertyValue wanted = whole ? value : withChange(before, value, theirs);
            changes = changes || !(wanted == theirs);
            // Also what stays the same: the steps of one drag are joined only when they are alike.
            command->add(std::make_unique<SetPropertyCommand>(studio_.getScene(), id, component, property, std::move(wanted)));
        }
        if (changes) { execute(std::move(command), interaction); }
    }

    bool EditorSession::addComponentToSelected(const std::string& typeId)
    {
        auto all = std::make_unique<CompositeCommand>("Add " + typeId);
        for (const Uuid& id : studio_.getSelection()) { (void)planComponent(*all, id, typeId); }
        if (all->isEmpty()) { return false; }
        execute(std::move(all));
        return true;
    }

    bool EditorSession::removeComponentFromSelected(const std::string& typeId)
    {
        auto all = std::make_unique<CompositeCommand>("Remove " + typeId);
        for (const Uuid& id : selectedWith(typeId))
        {
            auto one = std::make_unique<RemoveComponentCommand>(studio_.getScene(), studio_.getComponentRegistry(), id, typeId);
            if (one->isValid()) { all->add(std::move(one)); }
        }
        if (all->isEmpty()) { return false; }
        execute(std::move(all));
        return true;
    }

    void EditorSession::setSelectedEnabled(bool enabled)
    {
        auto all = std::make_unique<CompositeCommand>(enabled ? "Enable" : "Disable");
        for (const Uuid& id : studio_.getSelection())
        {
            auto one = std::make_unique<SetEntityEnabledCommand>(studio_.getScene(), id, enabled);
            if (one->isValid()) { all->add(std::move(one)); }
        }
        if (!all->isEmpty()) { execute(std::move(all)); }
    }

    void EditorSession::setSelectedLocked(bool locked)
    {
        auto all = std::make_unique<CompositeCommand>(locked ? "Lock" : "Unlock");
        for (const Uuid& id : studio_.getSelection())
        {
            auto one = std::make_unique<SetEntityLockedCommand>(studio_.getScene(), id, locked);
            if (one->isValid()) { all->add(std::move(one)); }
        }
        if (!all->isEmpty()) { execute(std::move(all)); }
    }

    std::vector<StudioProjectDiagnostic> EditorSession::checkProject() const
    {
        return studio_.hasProject() ? validateStudioProject(studio_.getProject(), studio_.getLanguages()) : std::vector<StudioProjectDiagnostic>{};
    }

    bool EditorSession::setTargetProfiles(std::vector<StudioTargetProfile> profiles, std::size_t active)
    {
        if (!studio_.hasProject()) { return false; }
        auto command = std::make_unique<SetTargetProfilesCommand>(studio_.getProject(), std::move(profiles), active, "Change what the game is built for");
        if (!command->isValid()) { return false; }
        execute(std::move(command));
        return true;
    }

    bool EditorSession::setStartScene(const std::string& scene)
    {
        if (!studio_.hasProject()) { return false; }
        auto command = std::make_unique<SetStartupSceneCommand>(studio_.getProject(), scene);
        if (!command->isValid()) { return false; }
        return execute(std::move(command));
    }

    std::vector<Uuid> EditorSession::entitiesOnLayer(const std::string& layer) const
    {
        const std::string first = studio_.getProject().getLayers().front();
        std::vector<Uuid> found;
        for (const StudioEntity& entity : scene().getEntities())
        {
            const StudioComponent* holder = entity.findComponent(BuiltinComponentIds::kLayer);
            const PropertyValue value = holder != nullptr ? holder->getProperty("layer") : PropertyValue{};
            const std::string named = value.getType() == PropertyType::Enum ? value.get<PropertyValue::EnumValue>().name : std::string{};
            if ((named.empty() ? first : named) == layer) { found.push_back(entity.getId()); }
        }
        return found;
    }

    bool EditorSession::setLayers(std::vector<std::string> layers, std::optional<Project::LayerPairs> separate)
    {
        auto command = std::make_unique<SetProjectLayersCommand>(studio_.getProject(), studio_.getComponentRegistry(), std::move(layers), std::move(separate));
        if (!command->isValid()) { return false; }
        return execute(std::move(command));
    }

    StudioNewBehaviourResult EditorSession::createBehaviour(const std::string& name, const Uuid& entity)
    {
        StudioNewBehaviourResult result = game_.createBehaviour(name, entity);
        changed();
        return result;
    }

    bool EditorSession::convertToYUp()
    {
        if (scene().getCoordinates() == SceneCoordinates::YUp) { return false; }
        auto command = std::make_unique<ConvertSceneCoordinatesCommand>(studio_.getScene());
        const std::vector<std::string> warnings = command->getWarnings();
        execute(std::move(command));
        for (const std::string& warning : warnings) { studio_.log(LogSeverity::Warning, warning); }
        ++sceneRevision_;
        return true;
    }

    void EditorSession::pollOutside(double seconds)
    {
        sinceOutside_ += seconds;
        if (sinceOutside_ < 1.0 || !studio_.hasProject()) { return; }
        sinceOutside_ = 0.0;
        if (projectLock_.isHeldElsewhere() && projectLock_.take(studio_.getProject().getFilePath())) { studio_.log(LogSeverity::Info, "The other Studio has closed the project."); }

        if (!studio_.isSceneChangedOutside()) { return; }
        std::error_code gone;
        const auto written = std::filesystem::last_write_time(studio_.getScenePath(), gone);
        // Once for each time it is written: it may be half way through, or stay as it is for hours.
        if (gone || written == seenScene_) { return; }
        seenScene_ = written;
        const std::string path = studio_.getScenePath();
        if (isModified())
        {
            studio_.log(LogSeverity::Warning, "Another program has changed '" + path + "', which has unsaved changes here. Saving will ask which of the two to keep.");
            return;
        }
        const std::vector<Uuid> selection = studio_.getSelection();
        if (!openScene(path)) { return; }
        studio_.setSelection(selection);
        studio_.log(LogSeverity::Info, "Another program has changed '" + path + "'. It was loaded anew.");
        changed();
    }

    void EditorSession::poll()
    {
        const GameWorkflow::State before = game_.state();
        game_.poll();
        const auto now = std::chrono::steady_clock::now();
        const double seconds = std::chrono::duration<double>(now - std::exchange(lastPoll_, now)).count();
        pollAssets(seconds);
        recovery_.update(seconds);
        pollOutside(seconds);
        // A finished build may have brought other component types.
        if (before == GameWorkflow::State::Building && game_.state() != before) { changed(); }
    }
}
