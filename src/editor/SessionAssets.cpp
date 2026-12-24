// SPDX-License-Identifier: MS-PL
//
// The part of EditorSession that works on the project's assets.
#include "CNA/Studio/Editor/EditorSession.hpp"

#include <algorithm>
#include <filesystem>
#include <utility>

#include "CNA/Studio/Assets/AssetCommands.hpp"
#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Assets/AssetReimport.hpp"
#include "CNA/Studio/Core/StudioFileWrite.hpp"
#include "CNA/Studio/PrefabWorkflow.hpp"
#include "CNA/Studio/Project/StudioReveal.hpp"
#include "CNA/Studio/Scene/AssetDrop.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/EntityArchetypes.hpp"
#include "CNA/Studio/Scene/PrefabDocument.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/Scene/SceneSky.hpp"
#include "CNA/Studio/StudioAssetReload.hpp"

namespace fs = std::filesystem;

namespace CNA::Studio::Generated
{
    extern const unsigned char kDefaultFont[];
    extern const unsigned long kDefaultFontSize;
    extern const unsigned char kDefaultFontLicence[];
    extern const unsigned long kDefaultFontLicenceSize;
}

namespace CNA::Studio::Editor
{
    template <typename Command>
    bool EditorSession::attempt(std::unique_ptr<Command> command)
    {
        if (!command->isValid())
        {
            studio_.log(LogSeverity::Error, command->getError());
            return false;
        }
        return execute(std::move(command));
    }

    std::string EditorSession::assetFolder(const std::string& folder) const { return folder.empty() ? studio_.getProject().getAssetDirectory() : folder; }

    std::string EditorSession::freeAssetPath(const std::string& folder, const std::string& stem, const std::string& extension) const
    {
        // The disk is asked as well: a file that nobody has scanned yet would be overwritten.
        for (int attempt = 1;; ++attempt)
        {
            const std::string path = folder + "/" + stem + (attempt == 1 ? std::string{} : " " + std::to_string(attempt)) + extension;
            std::error_code code;
            if (studio_.getAssets().findByPath(path) == nullptr && !fs::exists(studio_.getAssets().resolvePath(path), code)) { return path; }
        }
    }

    void EditorSession::assetChanged(const Uuid& asset)
    {
        studio_.getDocuments().invalidate();
        if (asset.isValid()) { studio_.getMeshes().invalidate(asset); }
        changedAssets_.push_back(asset);
        ++assetRevision_;
        changed();
    }

    namespace
    {
        constexpr const char* kPlace[] = {"position", "rotation"};
        bool isPlace(const std::string& component, const std::string& property)
        {
            return component == BuiltinComponentIds::kTransform && std::find(std::begin(kPlace), std::end(kPlace), property) != std::end(kPlace);
        }

        /** @brief Differs when a file was added to or taken from a folder. Far cheaper than a scan. */
        std::string folderTimes(const fs::path& top)
        {
            std::error_code code;
            std::string times = std::to_string(fs::last_write_time(top, code).time_since_epoch().count());
            for (fs::recursive_directory_iterator it{top, fs::directory_options::skip_permission_denied, code}, end; !code && it != end; it.increment(code))
            {
                std::error_code other;
                if (it->is_directory(other)) { times += it->path().filename().string() + std::to_string(it->last_write_time(other).time_since_epoch().count()); }
            }
            return times;
        }
    }

    void EditorSession::rescanAssets()
    {
        const std::string folder = studio_.getProject().getAssetDirectory();
        // Before the scan: what appears during it is then found by the next one, which a scan that
        // wrote sidecars brings about anyway.
        folderTimes_ = folderTimes(studio_.getAssets().resolvePath(folder));
        for (const std::string& warning : studio_.getAssets().scan(folder).warnings) { studio_.log(LogSeverity::Warning, warning); }
        (void)imports_.request(studioAssetsNeedingReimport(studio_.getAssets()));
        assetChanged({});
    }

    void EditorSession::filesMayHaveChanged(const StudioCommand* command)
    {
        // Commands of the scene are by far the most, and leave files alone.
        const bool files = dynamic_cast<const SetMaterialCommand*>(command) != nullptr || dynamic_cast<const SetEnvironmentMapCommand*>(command) != nullptr || dynamic_cast<const MoveAssetCommand*>(command) != nullptr
                           || dynamic_cast<const DuplicateAssetCommand*>(command) != nullptr || dynamic_cast<const DeleteAssetCommand*>(command) != nullptr
                           || dynamic_cast<const SetImporterSettingCommand*>(command) != nullptr || dynamic_cast<const CreatePrefabCommand*>(command) != nullptr
                           || dynamic_cast<const ApplyPrefabInstanceCommand*>(command) != nullptr || dynamic_cast<const CompositeCommand*>(command) != nullptr;
        if (files && studio_.hasProject()) { rescanAssets(); }
    }

    void EditorSession::pollAssets(double seconds)
    {
        if (!studio_.hasProject()) { return; }
        const StudioAssetReloadSinks sinks{[this](const Uuid& asset) { assetChanged(asset); },
                                           [this](const Uuid& asset) { (void)game_.send(StudioMessage::makeReloadAsset(asset)); }};
        const StudioAssetReloadResult result = studioPollAssetChanges(watcher_, studio_, sinks, seconds);
        if (result.removed > 0) { assetChanged({}); }
        if (!result.needsReimport.empty()) { (void)imports_.request(result.needsReimport); }
        (void)jobs_.drain();
        (void)imports_.pump(jobs_, studio_.getAssets());
        if (std::exchange(seenImports_, imports_.getReadCount()) != imports_.getReadCount()) { ++assetRevision_; changed(); }
        for (const StudioImportFailure& failure : imports_.takeFailures())
        {
            const std::string text = "'" + failure.sourcePath + "' could not be read: " + failure.reason;
            if (toldFailures_.insert(text).second) { studio_.log(LogSeverity::Warning, text); }
        }
        sinceScan_ += seconds;
        if (sinceScan_ < 2.0) { return; }
        sinceScan_ = 0.0;
        const std::string now = folderTimes(studio_.getAssets().resolvePath(studio_.getProject().getAssetDirectory()));
        if (now != folderTimes_) { rescanAssets(); }
    }

    void EditorSession::selectAsset(const Uuid& asset)
    {
        if (studio_.getSelectedAsset() == asset) { return; }
        studio_.selectAsset(asset);
        changed();
    }

    bool EditorSession::renameAsset(const Uuid& asset, const std::string& name)
    {
        const AssetRecord* record = studio_.getAssets().find(asset);
        if (record == nullptr) { return false; }
        if (const std::string problem = describeStudioAssetNameProblem(name); !problem.empty()) { studio_.log(LogSeverity::Error, problem); return false; }
        if (!attempt(std::make_unique<MoveAssetCommand>(studio_.getAssets(), asset, studioAssetPathRenamedTo(record->sourcePath, name)))) { return false; }
        assetChanged({});
        return true;
    }

    bool EditorSession::moveAsset(const Uuid& asset, const std::string& folder)
    {
        const AssetRecord* record = studio_.getAssets().find(asset);
        if (record == nullptr) { return false; }
        const std::string path = assetFolder(folder) + "/" + fs::path{record->sourcePath}.filename().string();
        if (path == record->sourcePath) { return false; }
        if (!attempt(std::make_unique<MoveAssetCommand>(studio_.getAssets(), asset, path))) { return false; }
        assetChanged({});
        return true;
    }

    bool EditorSession::moveFolder(const std::string& folder, const std::string& newFolder)
    {
        std::string problem;
        std::unique_ptr<StudioCommand> command = studioMoveFolderCommand(studio_.getAssets(), folder, newFolder, &problem);
        if (command == nullptr) { studio_.log(LogSeverity::Error, problem); return false; }
        execute(std::move(command));
        assetChanged({});
        return true;
    }

    Uuid EditorSession::duplicateAsset(const Uuid& asset)
    {
        auto command = std::make_unique<DuplicateAssetCommand>(studio_.getAssets(), asset);
        const Uuid copy = command->getCopyId();
        if (!attempt(std::move(command))) { return {}; }
        assetChanged({});
        selectAsset(copy);
        return copy;
    }

    bool EditorSession::deleteAsset(const Uuid& asset)
    {
        if (!attempt(std::make_unique<DeleteAssetCommand>(studio_.getAssets(), asset))) { return false; }
        if (studio_.getSelectedAsset() == asset) { studio_.selectAsset({}); }
        assetChanged({});
        return true;
    }

    std::string EditorSession::importModelWithFiles(const fs::path& from, const std::vector<std::string>& needed, const std::string& folder, std::set<fs::path>& brought)
    {
        // A folder of its own: the names inside the model stay, and "texture.png" of another model stays too.
        const std::string own = freeAssetPath(assetFolder(folder), from.stem().string(), {});
        std::error_code code;
        brought.insert(fs::weakly_canonical(from, code));
        for (const std::string& name : needed)
        {
            const fs::path relative = fs::path{name}.lexically_normal();
            if (relative.is_absolute() || relative.empty() || *relative.begin() == ".." || name.contains("://"))
            {
                studio_.log(LogSeverity::Warning, "'" + from.filename().string() + "' needs '" + name + "', which does not lie beside it and was not imported.");
                continue;
            }
            const fs::path source = from.parent_path() / relative;
            if (const StudioFileWriteResult copied = studioCopyFileAtomically(source, studio_.getAssets().resolvePath((own / relative).generic_string())); !copied.succeeded)
            {
                studio_.log(LogSeverity::Warning, "'" + from.filename().string() + "' needs '" + name + "', which could not be imported: " + copied.error);
                continue;
            }
            brought.insert(fs::weakly_canonical(source, code));
        }
        // The model last: whoever watches the folder finds all it needs.
        const std::string to = own + "/" + from.filename().string();
        if (const StudioFileWriteResult copied = studioCopyFileAtomically(from, studio_.getAssets().resolvePath(to)); !copied.succeeded)
        {
            studio_.log(LogSeverity::Error, "'" + from.string() + "' could not be imported: " + copied.error);
            return {};
        }
        return to;
    }

    std::vector<Uuid> EditorSession::importFiles(const std::vector<std::string>& paths, const std::string& folder)
    {
        std::vector<Uuid> made;
        if (!studio_.hasProject()) { return made; }
        std::vector<std::string> written;
        std::set<fs::path> brought;  // With a model that needs them.
        for (const std::string& source : paths)
        {
            const fs::path from{source};
            std::error_code code;
            const std::vector<std::string> needed = modelFiles(source);
            if (!needed.empty())
            {
                if (const std::string to = importModelWithFiles(from, needed, folder, brought); !to.empty()) { written.push_back(to); }
            }
        }
        for (const std::string& source : paths)
        {
            const fs::path from{source};
            std::error_code code;
            if (brought.contains(fs::weakly_canonical(from, code))) { continue; }
            if (!fs::is_regular_file(from, code)) { studio_.log(LogSeverity::Warning, "'" + source + "' is not a file."); continue; }
            const std::string to = freeAssetPath(assetFolder(folder), from.stem().string(), from.extension().string());
            const fs::path absolute = studio_.getAssets().resolvePath(to);
            if (const StudioFileWriteResult copied = studioCopyFileAtomically(from, absolute); !copied.succeeded)
            {
                studio_.log(LogSeverity::Error, "'" + source + "' could not be imported: " + copied.error);
                continue;
            }
            written.push_back(to);
        }
        if (written.empty()) { return made; }
        rescanAssets();
        for (const std::string& path : written)
        {
            if (const AssetRecord* record = studio_.getAssets().findByPath(path)) { made.push_back(record->id); }
        }
        studio_.log(LogSeverity::Info, "Imported " + std::to_string(made.size()) + (made.size() == 1 ? " file." : " files."));
        if (made.size() == 1) { selectAsset(made.front()); }
        return made;
    }

    Uuid EditorSession::defaultFont()
    {
        if (!studio_.hasProject()) { return {}; }
        const auto known = [this]() -> Uuid {
            const AssetRecord* first = nullptr;
            for (const AssetRecord* record : studio_.getAssets().getAll())
            {
                if (record->type == AssetType::Font && record->sourcePresent && (first == nullptr || record->sourcePath < first->sourcePath)) { first = record; }
            }
            return first != nullptr ? first->id : Uuid{};
        };
        if (const Uuid found = known(); found.isValid()) { return found; }
        const auto put = [this](const std::string& path, const unsigned char* data, std::size_t size) {
            const std::string absolute = studio_.getAssets().resolvePath(path);
            std::error_code code;
            if (fs::exists(absolute, code)) { return; }
            if (const StudioFileWriteResult result = studioWriteFileAtomically(absolute, std::string_view{reinterpret_cast<const char*>(data), size}); !result.succeeded)
            {
                studio_.log(LogSeverity::Error, "'" + path + "' could not be written: " + result.error);
            }
        };
        // Its licence goes with it, as the licence asks.
        put("Assets/Fonts/IBMPlexSans-Regular.ttf", Generated::kDefaultFont, Generated::kDefaultFontSize);
        put("Assets/Fonts/OFL-IBMPlex.txt", Generated::kDefaultFontLicence, Generated::kDefaultFontLicenceSize);
        rescanAssets();
        return known();
    }

    Uuid EditorSession::createMaterial(const std::string& folder)
    {
        if (!studio_.hasProject()) { return {}; }
        const std::string path = freeAssetPath(assetFolder(folder), "New Material", ".cnamaterial");
        const std::string absolute = studio_.getAssets().resolvePath(path);
        std::error_code code;
        fs::create_directories(fs::path{absolute}.parent_path(), code);
        MaterialDocument material;
        material.name = fs::path{path}.stem().string();
        if (!execute(std::make_unique<SetMaterialCommand>(absolute, material, "create"))) { return {}; }
        rescanAssets();
        const AssetRecord* record = studio_.getAssets().findByPath(path);
        if (record == nullptr) { studio_.log(LogSeverity::Error, "'" + path + "' could not be written."); return {}; }
        const Uuid id = record->id;
        selectAsset(id);
        return id;
    }

    Uuid EditorSession::createSky(const Uuid& texture)
    {
        const AssetRecord* picture = studio_.getAssets().find(texture);
        if (!studio_.hasProject() || picture == nullptr || picture->type != AssetType::Texture2D) { return {}; }
        Uuid id;
        for (const AssetRecord* asset : studio_.getAssets().getAll())
        {
            EnvironmentMapDocument map;
            if (asset->type == AssetType::EnvironmentMap && loadEnvironmentMapDocument(studio_.getAssets(), asset->id, map) == EnvironmentMapLoadProblem::None && map.panorama == texture) { id = asset->id; }
        }
        if (!id.isValid())
        {
            const fs::path source{picture->sourcePath};
            const std::string path = freeAssetPath(source.parent_path().generic_string(), source.stem().string() + " Sky", ".cnaenv");
            EnvironmentMapDocument map;
            map.name = fs::path{path}.stem().string();
            map.panorama = texture;
            execute(std::make_unique<SetEnvironmentMapCommand>(studio_.getAssets().resolvePath(path), map, "create"));
            rescanAssets();
            const AssetRecord* record = studio_.getAssets().findByPath(path);
            if (record == nullptr) { studio_.log(LogSeverity::Error, "'" + path + "' could not be written."); return {}; }
            id = record->id;
        }
        SceneEnvironment next = scene().getEnvironment();
        next.environmentMap = id;
        execute(std::make_unique<SetSceneEnvironmentCommand>(studio_.getScene(), next, "Sky"));
        selectAsset(id);
        return id;
    }

    void EditorSession::setEnvironmentMap(const Uuid& asset, const EnvironmentMapDocument& map, const std::string& field, bool interaction)
    {
        const AssetRecord* record = studio_.getAssets().find(asset);
        if (record == nullptr) { return; }
        execute(std::make_unique<SetEnvironmentMapCommand>(studio_.getAssets().resolvePath(record->sourcePath), map, field), interaction);
        AssetWatcher::accept(studio_.getAssets(), asset);
        assetChanged(asset);
        (void)game_.send(StudioMessage::makeReloadAsset(asset));
    }

    std::vector<SceneIssue> EditorSession::checkScene() const
    {
        std::vector<SceneIssue> issues = validateScene(scene(), studio_.getComponentRegistry());
        const SceneSkyPlan sky = planSceneSky(scene().getEnvironment(), studioSceneSkySources(studio_.getAssets()));
        if (const std::string why = describeSceneSkyProblem(sky.problem); !why.empty())
        {
            SceneIssue issue;
            issue.severity = SceneIssue::Severity::Warning;
            issue.ruleId = "sky-" + std::string{toString(sky.problem)};
            issue.message = why;
            issues.push_back(std::move(issue));
        }
        return issues;
    }

    void EditorSession::setMaterial(const Uuid& asset, const MaterialDocument& material, const std::string& field, bool interaction)
    {
        const AssetRecord* record = studio_.getAssets().find(asset);
        if (record == nullptr) { return; }
        execute(std::make_unique<SetMaterialCommand>(studio_.getAssets().resolvePath(record->sourcePath), material, field), interaction);  // When it fails, the picture and the Inspector go back too.
        AssetWatcher::accept(studio_.getAssets(), asset);
        assetChanged(asset);
        (void)game_.send(StudioMessage::makeReloadAsset(asset));
    }

    void EditorSession::setImportSetting(const Uuid& asset, const std::string& name, const PropertyValue& value, bool interaction)
    {
        auto command = std::make_unique<SetImporterSettingCommand>(studio_.getAssets(), asset, name, value);
        if (!command->isValid()) { return; }
        execute(std::move(command), interaction);
        assetChanged(asset);
    }

    Uuid EditorSession::placeAsset(const Uuid& asset, const std::optional<StudioVector3>& position, const Uuid& parent)
    {
        const AssetRecord* record = studio_.getAssets().find(asset);
        if (record == nullptr) { return {}; }
        Uuid made;
        if (studioAssetDropKind(record->type) == StudioAssetDropKind::Prefab)
        {
            const PrefabDocument* prefab = studio_.getDocuments().prefab(studio_.getAssets(), asset, studio_.getComponentRegistry());
            if (prefab == nullptr) { studio_.log(LogSeverity::Error, "'" + record->sourcePath + "' cannot be read."); return {}; }
            auto command = std::make_unique<InstantiatePrefabCommand>(studio_.getScene(), *prefab, asset, parent);
            if (!command->isValid()) { studio_.log(LogSeverity::Error, "'" + record->sourcePath + "' is empty."); return {}; }
            made = command->getRootId();
            auto all = std::make_unique<CompositeCommand>("Place " + fs::path{record->sourcePath}.stem().string());
            all->add(std::move(command));
            execute(std::move(all));
            if (position)
            {
                execute(std::make_unique<SetPropertyCommand>(studio_.getScene(), made, BuiltinComponentIds::kTransform, "position", PropertyValue{*position}));
            }
        }
        else
        {
            StudioEntity entity;
            if (!studioEntityForAsset(studio_.getAssets(), asset, studio_.getComponentRegistry(), position.value_or(StudioVector3{}), entity))
            {
                studio_.log(LogSeverity::Warning, describeStudioAssetDropRefusal(*record));
                return {};
            }
            entity.setParentId(parent);
            if (record->type == AssetType::Model)
            {
                // What comes with animations is to move.
                const MeshData* model = studio_.getMeshes().get(studio_.getAssets(), asset);
                if (model != nullptr && !model->clips.empty()) { (void)entity.addComponent(StudioComponent{BuiltinComponentIds::kModelAnimation}); }
            }
            if (scene().getCoordinates() == SceneCoordinates::YUp) { studioPrepareFor3D(entity); }
            made = entity.getId();
            execute(std::make_unique<CreateEntityCommand>(studio_.getScene(), std::move(entity)));
        }
        select(made);
        used(asset);
        return made;
    }

    AssetDependencyIndex EditorSession::indexUses()
    {
        AssetDependencyIndex index;
        (void)index.build(studio_.getAssets(), studio_.getComponentRegistry());
        // What is edited now stands for its file.
        const fs::path root = studio_.getProject().getRootPath();
        const std::string path = studio_.getScenePath().empty() ? std::string{} : fs::path{studio_.getScenePath()}.lexically_relative(root).generic_string();
        const AssetRecord* own = studio_.getAssets().findByPath(path);
        index.observeScene(scene(), own != nullptr ? own->id : scene().getSceneId(), path.empty() ? scene().getName() : path);
        return index;
    }

    std::vector<AssetUsage> EditorSession::usesOf(const Uuid& asset) { return indexUses().referencedBy(asset); }
    std::vector<Uuid> EditorSession::usedBy(const Uuid& asset) { return indexUses().referencesTo(asset); }

    std::vector<MissingReference> EditorSession::missingReferences() const { return findMissingReferences(scene(), studio_.getAssets()); }

    bool EditorSession::relink(const Uuid& missing, const RelinkCandidate& candidate)
    {
        // A file moved by another program is a new asset by the time anybody looks. As long as nothing
        // uses that one, the file goes back to the asset it was: that mends every scene, not only the open one.
        Uuid other;
        if (const AssetRecord* now = studio_.getAssets().findByPath(candidate.path); now != nullptr && now->id != missing)
        {
            other = now->id;
            const AssetRecord* lost = studio_.getAssets().find(missing);
            if (lost == nullptr || lost->sourcePresent || lost->type != now->type || !usesOf(other).empty()) { return replaceReferences(missing, other); }
            if (shortcuts_.isFavourite(other)) { toggleFavourite(other); }
            if (studio_.getSelectedAsset() == other) { selectAsset(missing); }
        }
        // No step of undo, as an import is none: the next look at the folder would find the file again.
        RelinkAssetFileCommand command{studio_.getAssets(), missing, candidate.path, other};
        command.execute();
        if (!command.isValid()) { studio_.log(LogSeverity::Error, command.getError()); return false; }
        studio_.log(LogSeverity::Info, "Found '" + candidate.path + "' again.");
        assetChanged(missing);
        return true;
    }

    bool EditorSession::replaceReferences(const Uuid& asset, const Uuid& with)
    {
        auto command = std::make_unique<RelinkAssetCommand>(studio_.getScene(), asset, with);
        if (!command->isValid()) { studio_.log(LogSeverity::Warning, "The scene does not refer to it."); return false; }
        execute(std::move(command));
        return true;
    }

    void EditorSession::reimport(const Uuid& asset)
    {
        if (studio_.getAssets().find(asset) == nullptr) { return; }
        (void)imports_.request({asset});
        assetChanged(asset);
    }

    bool EditorSession::reveal(const std::string& path)
    {
        std::string problem;
        if (studioRevealInFileManager(studio_.getAssets().resolvePath(path), &problem)) { return true; }
        studio_.log(LogSeverity::Error, "'" + path + "' cannot be shown: " + problem);
        return false;
    }

    void EditorSession::keepShortcuts()
    {
        std::string problem;
        if (!StudioAssetShortcutStore{StudioAssetShortcutStore::defaultPathFor(studio_.getProject().getFilePath())}.save(shortcuts_, &problem))
        {
            studio_.log(LogSeverity::Warning, "The favourite assets were not kept: " + problem);
        }
    }

    void EditorSession::used(const Uuid& asset)
    {
        if (studio_.hasProject() && shortcuts_.remember(asset, StudioAssetShortcutStore::kMaximumRecent)) { keepShortcuts(); ++assetRevision_; }
    }

    void EditorSession::toggleFavourite(const Uuid& asset)
    {
        if (studio_.getAssets().find(asset) == nullptr) { return; }
        (void)shortcuts_.toggleFavourite(asset);
        keepShortcuts();
        ++assetRevision_;
    }

    bool EditorSession::assignMaterial(const Uuid& entity, const Uuid& material)
    {
        const StudioEntity* target = scene().findEntity(entity);
        const AssetRecord* record = studio_.getAssets().find(material);
        if (target == nullptr || record == nullptr || record->type != AssetType::Material) { return false; }
        for (const StudioComponent& component : target->getComponents())
        {
            const ComponentDescriptor* type = studio_.getComponentRegistry().find(component.getTypeId());
            if (type == nullptr) { continue; }
            for (const PropertyDescriptor& property : type->properties)
            {
                if (property.type != PropertyType::AssetReference || property.assetType != toString(AssetType::Material)) { continue; }
                setProperty(entity, component.getTypeId(), property.name, PropertyValue{PropertyValue::AssetReference{material}});
                used(material);
                select(entity);
                return true;
            }
        }
        return false;
    }

    Uuid EditorSession::createPrefab(const Uuid& entity)
    {
        if (!studio_.hasProject() || scene().findEntity(entity) == nullptr) { return {}; }
        const std::string folder = studio_.getProject().getAssetDirectory() + "/Prefabs";
        std::error_code code;
        fs::create_directories(studio_.getAssets().resolvePath(folder), code);
        auto command = std::make_unique<CreatePrefabCommand>(studio_.getScene(), studio_.getAssets(), entity, folder);
        const Uuid made = command->getAssetId();
        const std::string path = command->getRelativePath();
        if (!attempt(std::move(command))) { return {}; }
        studio_.log(LogSeverity::Info, "Created '" + path + "'.");
        assetChanged({});
        return made;
    }

    Uuid EditorSession::prefabInstanceOf(const Uuid& entity) const { return findInstanceRoot(scene(), entity); }

    std::vector<PrefabOverride> EditorSession::prefabOverrides(const Uuid& instance)
    {
        const PrefabDocument* prefab = studio_.getDocuments().prefab(studio_.getAssets(), getPrefabAssetOf(scene(), instance), studio_.getComponentRegistry());
        if (prefab == nullptr) { return {}; }
        std::vector<PrefabOverride> different = findPrefabOverrides(scene(), instance, *prefab, studio_.getComponentRegistry());
        // Where an instance stands is its own affair.
        std::erase_if(different, [&](const PrefabOverride& one) { return one.entityId == instance && isPlace(one.componentTypeId, one.propertyName); });
        return different;
    }

    bool EditorSession::applyPrefab(const Uuid& instance)
    {
        const Uuid asset = getPrefabAssetOf(scene(), instance);
        if (!attempt(std::make_unique<ApplyPrefabInstanceCommand>(studio_.getScene(), studio_.getAssets(), studio_.getComponentRegistry(), instance))) { return false; }
        AssetWatcher::accept(studio_.getAssets(), asset);
        assetChanged(asset);
        return true;
    }

    bool EditorSession::revertPrefab(const Uuid& instance)
    {
        const PrefabDocument* prefab = studio_.getDocuments().prefab(studio_.getAssets(), getPrefabAssetOf(scene(), instance), studio_.getComponentRegistry());
        if (prefab == nullptr) { return false; }
        auto command = std::make_unique<RevertPrefabInstanceCommand>(studio_.getScene(), instance, *prefab);
        if (!command->isValid()) { return false; }
        auto all = std::make_unique<CompositeCommand>(command->getDescription());
        all->add(std::move(command));
        const StudioComponent* transform = scene().findEntity(instance)->findComponent(BuiltinComponentIds::kTransform);
        for (const char* property : kPlace)
        {
            if (transform == nullptr || !transform->hasProperty(property)) { continue; }
            all->add(std::make_unique<SetPropertyCommand>(studio_.getScene(), instance, BuiltinComponentIds::kTransform, property, transform->getProperty(property)));
        }
        execute(std::move(all));
        return true;
    }
}
