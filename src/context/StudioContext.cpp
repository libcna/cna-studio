// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/StudioContext.hpp"

#include <filesystem>
#include <fstream>
#include <utility>
#include <iterator>

#include <algorithm>

#include "CNA/Gameplay/ComponentMetadata.hpp"
#include "CNA/Studio/Core/Sha256.hpp"
#include "CNA/Studio/Scene/EntityJson.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/EntityArchetypes.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"

namespace CNA::Studio
{
    StudioContext::StudioContext()
    {
        registerBuiltinComponents(components_);
        registerBuiltinImporters(importers_);
    }

    bool StudioContext::openProject(const std::string& path, std::string* problem)
    {
        const ProjectLoadResult loaded = project_.loadFromFile(path);
        if (!loaded.succeeded)
        {
            // Handed back as well as logged. The log is where a diagnostic *belongs*; it is not
            // where a user who has just been refused is looking, and a caller that can put the
            // reason on the status bar should not have to re-read the file to find it.
            if (problem != nullptr) { *problem = loaded.errorMessage; }
            log(LogSeverity::Error, "Failed to open project: " + loaded.errorMessage);
            return false;
        }
        for (const std::string& warning : loaded.warnings) { log(LogSeverity::Warning, warning); }

        log(LogSeverity::Info, "Opened project '" + project_.getName() + "' ("
                                   + toString(project_.getKind()) + ") at " + project_.getRootPath());

        // The project's layer list drives CNA.Layer's choices, and it changes with the project.
        // Re-registering replaces the descriptor and touches no loaded document, so an entity on a
        // layer this project does not have keeps its value and is reported by scene validation
        // rather than silently rewritten to something the user did not choose.
        applyProjectLayers(components_, project_.getLayers());

        // Another project's components mean nothing here.
        for (const std::string& typeId : gameComponents_) { components_.unregisterComponent(typeId); }
        gameComponents_.clear();
        refreshGameComponents();

        assets_.clear();
        assets_.setProjectRoot(project_.getRootPath());
        const AssetScanResult scan = assets_.scan(project_.getAssetDirectory());
        if (!scan.succeeded)
        {
            log(LogSeverity::Warning, "Asset scan failed: " + scan.errorMessage);
        }
        else
        {
            // Facts an importer can read out of the file itself -- a texture's dimensions today.
            // Only what changed is written back, so opening a project twice produces no diff.
            applyImporterFacts(assets_);

            for (const std::string& warning : scan.warnings) { log(LogSeverity::Warning, warning); }
            log(LogSeverity::Info, "Assets: " + std::to_string(scan.discoveredCount) + " found, "
                                       + std::to_string(scan.newCount) + " new, "
                                       + std::to_string(scan.movedCount) + " moved, "
                                       + std::to_string(scan.missingCount) + " missing");
        }

        // An XnaCompatible project has no scene model at all, so opening a startup scene for one
        // would be the editor imposing its own concepts on a project that opted out of them.
        if (project_.getKind() != ProjectKind::XnaCompatible && !project_.getStartupScene().empty())
        {
            openScene(project_.resolvePath(project_.getStartupScene()));
        }
        return true;
    }

    bool StudioContext::openScene(const std::string& path, std::string* problem)
    {
        const SceneLoadResult loaded = scene_.loadFromFile(path, components_);
        if (!loaded.succeeded)
        {
            // Handed back as well as logged, for the reason `openProject` gives.
            if (problem != nullptr) { *problem = loaded.errorMessage; }
            log(LogSeverity::Error, "Failed to open scene: " + loaded.errorMessage);
            return false;
        }
        for (const std::string& warning : loaded.warnings) { log(LogSeverity::Warning, warning); }

        setScenePath(path);
        history_.clear();
        clearSelection();
        log(LogSeverity::Info, "Opened scene '" + scene_.getName() + "' with "
                                   + std::to_string(scene_.getEntityCount()) + " entities");
        return true;
    }

    void StudioContext::refreshGameComponents()
    {
        const StudioLanguageAdapter* language = getLanguage();
        const std::string path = language != nullptr ? language->newestBuiltGame(project_).componentMetadata : std::string{};
        if (path.empty()) { return; }
        CNA::Gameplay::ComponentMetadata metadata = CNA::Gameplay::loadComponentMetadata(path);
        if (!metadata.error.empty())
        {
            log(LogSeverity::Error, "The game's components: " + metadata.error);
            return;
        }

        std::vector<std::string> affected = std::exchange(gameComponents_, {});
        for (const std::string& typeId : affected) { components_.unregisterComponent(typeId); }
        for (ComponentDescriptor& descriptor : metadata.components)
        {
            const std::string typeId = descriptor.typeId;
            if (components_.contains(typeId) || !components_.registerComponent(std::move(descriptor)))
            {
                log(LogSeverity::Error, "The game has a component '" + typeId + "', and so does Studio. Give the game's another id.");
                continue;
            }
            gameComponents_.push_back(typeId);
            affected.push_back(typeId);
        }

        for (std::size_t index = 0; index < scene_.getEntities().size(); ++index)
        {
            const StudioEntity& entity = scene_.getEntities()[index];
            const bool uses = std::any_of(affected.begin(), affected.end(), [&](const std::string& typeId) {
                return entity.findComponent(typeId) != nullptr;
            });
            if (!uses) { continue; }
            // Through the file's form, because that is where a value's type is decided. One way to
            // read a scene, whether it is opened or its types change under it.
            std::vector<std::string> warnings;
            StudioEntity typed = entityFromJson(entityToJson(entity), components_, warnings);
            for (const std::string& warning : warnings) { log(LogSeverity::Warning, warning); }
            if (StudioEntity* edited = scene_.findEntityForEdit(entity.getId())) { edited->getComponents() = std::move(typed.getComponents()); }
        }
    }

    void StudioContext::announceGameComponent(const std::string& typeId, const std::string& displayName)
    {
        ComponentDescriptor descriptor;
        descriptor.typeId = typeId;
        descriptor.displayName = displayName;
        descriptor.category = "Game";
        if (!components_.contains(typeId) && components_.registerComponent(std::move(descriptor))) { gameComponents_.push_back(typeId); }
    }

    void StudioContext::setScenePath(const std::string& path)
    {
        scenePath_ = path;
        sceneOnDisk_ = path.empty() ? std::string{} : studioSha256HexOfFile(path);
        comparedTime_ = 0;
    }

    bool StudioContext::isSceneChangedOutside() const
    {
        if (scenePath_.empty()) { return false; }
        std::error_code gone;
        const auto written = std::filesystem::last_write_time(scenePath_, gone).time_since_epoch().count();
        // A file that is gone is no work of anybody's that saving could destroy.
        if (gone) { return false; }
        if (comparedTime_ != written)
        {
            comparedTime_ = written;
            const std::string now = studioSha256HexOfFile(scenePath_);
            comparedChanged_ = !now.empty() && now != sceneOnDisk_;
        }
        return comparedChanged_;
    }

    bool StudioContext::saveScene(const std::string& path, bool overwrite)
    {
        const std::string target = path.empty() ? scenePath_ : path;
        if (target.empty())
        {
            log(LogSeverity::Error, "Cannot save: the scene has no file path");
            return false;
        }

        // Written within the resolution of the file's time, a change would go unseen: looked at anew.
        comparedTime_ = 0;
        if (!overwrite && target == scenePath_ && isSceneChangedOutside())
        {
            log(LogSeverity::Error, "Not saved: another program has changed '" + target + "' since it was opened.");
            return false;
        }

        std::string errorMessage;
        if (!scene_.saveToFile(target, &errorMessage))
        {
            log(LogSeverity::Error, "Failed to save scene: " + errorMessage);
            return false;
        }

        setScenePath(target);
        history_.markSaved();
        log(LogSeverity::Info, "Saved scene to " + target);
        return true;
    }

    bool StudioContext::saveSceneAs(const std::string& path)
    {
        const std::string before = scene_.getName();
        scene_.setName(std::filesystem::path{path}.stem().string());
        if (saveScene(path)) { return true; }
        scene_.setName(before);
        return false;
    }

    void StudioContext::newScene(std::string name, SceneCoordinates coordinates)
    {
        scene_.clear();
        scene_.setName(std::move(name));
        scene_.setCoordinates(coordinates);
        setScenePath({});
        history_.clear();
        clearSelection();

        // A scene with no camera renders nothing, which reads as "Studio is broken" rather
        // than "you have not added a camera yet". Starting with one avoids that entirely.
        StudioEntity camera{Uuid::generate(), "Main Camera"};
        StudioComponent transform{BuiltinComponentIds::kTransform};
        if (const ComponentDescriptor* descriptor = components_.find(BuiltinComponentIds::kTransform))
        {
            transform.applyDefaults(*descriptor);
        }
        camera.addComponent(std::move(transform));

        StudioComponent cameraComponent{BuiltinComponentIds::kCamera};
        if (const ComponentDescriptor* descriptor = components_.find(BuiltinComponentIds::kCamera))
        {
            cameraComponent.applyDefaults(*descriptor);
        }
        camera.addComponent(std::move(cameraComponent));

        const bool solid = coordinates == SceneCoordinates::YUp;
        if (solid)
        {
            studioPrepareFor3D(camera);
            camera.findComponent(BuiltinComponentIds::kTransform)->setProperty("position", StudioVector3{0.0f, 5.0f, 10.0f});
        }
        scene_.addEntity(std::move(camera));
        if (solid)
        {
            StudioEntity sun = studioMakeArchetypeEntity(*studioFindEntityArchetype("light.directional"), components_);
            sun.setName("Sun");
            studioPrepareFor3D(sun);
            sun.findComponent(BuiltinComponentIds::kTransform)->setProperty("position", StudioVector3{4.0f, 8.0f, 4.0f});
            scene_.addEntity(std::move(sun));
        }
        log(LogSeverity::Info, "Created scene '" + scene_.getName() + "'");
    }

    bool StudioContext::execute(std::unique_ptr<StudioCommand> command, MergePolicy policy)
    {
        if (!command) { return false; }
        const std::string description = command->getDescription();

        if (!history_.execute(std::move(command), policy))
        {
            log(LogSeverity::Error, description + ": " + history_.takeFailure());
            return false;
        }

        // The cached documents are dropped by `announceCommand` below, which undo and redo call
        // too -- see its comment.

        // The observer is handed the *entry*, not the command that was just pushed -- a merged
        // command is folded into the previous entry and destroyed, and the entry is what now holds
        // the change. They target the same property either way, because a merge only happens when
        // the merge keys match.
        if (history_.getCursor() > 0)
        {
            if (const StudioCommand* entry = history_.getCommandAt(history_.getCursor() - 1))
            {
                announceCommand(*entry);
            }
        }
        pruneSelection();
        log(LogSeverity::Trace, description);
        return true;
    }

    Uuid StudioContext::getPrimarySelection() const
    {
        return selection_.empty() ? Uuid{} : selection_.front();
    }

    bool StudioContext::isSelected(const Uuid& id) const
    {
        return std::find(selection_.begin(), selection_.end(), id) != selection_.end();
    }

    void StudioContext::select(const Uuid& id)
    {
        // Selecting an entity is also a decision about what the inspector is showing.
        selectedAsset_ = Uuid{};

        selection_.clear();
        if (id.isValid()) { selection_.push_back(id); }
    }

    void StudioContext::selectAsset(const Uuid& id)
    {
        selectedAsset_ = id;
        if (selectedAsset_.isValid()) { selection_.clear(); }
    }

    void StudioContext::setSelection(std::vector<Uuid> ids)
    {
        selection_ = std::move(ids);
        pruneSelection();
    }

    void StudioContext::toggleSelection(const Uuid& id)
    {
        if (!id.isValid()) { return; }
        const auto found = std::find(selection_.begin(), selection_.end(), id);
        if (found == selection_.end()) { selection_.push_back(id); }
        else { selection_.erase(found); }
    }

    void StudioContext::clearSelection()
    {
        selection_.clear();
    }

    void StudioContext::pruneSelection()
    {
        selection_.erase(std::remove_if(selection_.begin(), selection_.end(),
                                        [this](const Uuid& id) { return scene_.findEntity(id) == nullptr; }),
                         selection_.end());
    }

    void StudioContext::log(LogSeverity severity, const std::string& message) const
    {
        if (logSink_) { logSink_(severity, message); }
    }
}

namespace CNA::Studio
{
    MaterialProvider StudioContext::makeMaterialProvider()
    {
        return [this](const Uuid& assetId) -> std::optional<MeshMaterial>
        {
            // One reader, shared with the editor that writes this file (STUDIO-07046). Two copies
            // of "open it, parse it, load it" would be two chances to disagree about a material
            // that is half-written -- and the editor's copy is the one a user is looking at while
            // this one decides what to draw.
            // Through the cache rather than straight off disk (`plan.md` STUDIO-19006). This
            // provider is called once per model entity per *frame*: reading the file each time
            // meant a scene of two hundred models opened and parsed two hundred files sixty times
            // a second, which is a live preview paid for with the frame it is previewing.
            // Resolved, so a material instance draws as what it inherits plus what it changes
            // (`plan.md` STUDIO-19005). Through the cache at every level of the chain, so the
            // whole walk still costs the file reads `STUDIO-19006` reduced it to and no more.
            const std::optional<MaterialDocument> resolvedDocument =
                documents_.resolvedMaterial(assets_, assetId);
            if (!resolvedDocument.has_value()) { return std::nullopt; }

            const MaterialDocument& material = *resolvedDocument;
            MeshMaterial resolved = material.toMeshMaterial();

            // The one thing the document cannot do for itself: it speaks in asset ids and the
            // renderer wants paths, because that is the currency `MeshMaterial` uses for a texture
            // the glTF importer found beside a model. Resolving ids to paths here is what lets the
            // model pass stay one code path over both kinds of material.
            const auto pathOf = [this](const Uuid& textureId)
            {
                const AssetRecord* texture = textureId.isValid() ? assets_.find(textureId) : nullptr;
                return texture != nullptr ? texture->sourcePath : std::string{};
            };

            resolved.diffuseTexturePath = pathOf(material.diffuseTexture);
            resolved.normalTexturePath = pathOf(material.normalTexture);
            resolved.metallicRoughnessTexturePath = pathOf(material.metallicRoughnessTexture);
            resolved.emissiveTexturePath = pathOf(material.emissiveTexture);
            resolved.occlusionTexturePath = pathOf(material.occlusionTexture);

            return resolved;
        };
    }
}
