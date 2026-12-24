// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file EditorSession.hpp
 * @brief What the editor's window works on: the project, its scene, the game and the log.
 *
 * Every change of the scene goes through here, for two reasons. `revision()` then says whether
 * anything shown has to be read again, and a running game hears of each edit, undone ones included.
 * Knows nothing of windows, so the workflows are tested without one.
 */

#include <filesystem>
#include <chrono>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "CNA/Studio/Assets/AssetDependencies.hpp"
#include "CNA/Studio/Assets/AssetRelink.hpp"
#include "CNA/Studio/Assets/AssetShortcuts.hpp"
#include "CNA/Studio/Assets/AssetWatcher.hpp"
#include "CNA/Studio/Assets/ImportJobs.hpp"
#include "CNA/Studio/Assets/EnvironmentMapDocument.hpp"
#include "CNA/Studio/Assets/MaterialDocument.hpp"
#include "CNA/Studio/Core/StudioJobs.hpp"
#include "CNA/Studio/GameWorkflow.hpp"
#include "CNA/Studio/Project/ProjectValidation.hpp"
#include "CNA/Studio/Project/ProjectLock.hpp"
#include "CNA/Studio/Project/RecentProjects.hpp"
#include "CNA/Studio/Scene/MissingReferences.hpp"
#include "CNA/Studio/Scene/PrefabCommands.hpp"
#include "CNA/Studio/StudioContext.hpp"
#include "CNA/Studio/Scene/SceneValidation.hpp"
#include "CNA/Studio/Scene/Tilemap.hpp"
#include "CNA/Studio/StudioRecovery.hpp"
#include "CNA/Studio/UiCore/StudioPreferences.hpp"
#include "CNA/Studio/Ui/StudioLog.hpp"

namespace CNA::Studio::Editor
{
    class EditorSession
    {
    public:
        EditorSession();
        EditorSession(const EditorSession&) = delete;
        EditorSession& operator=(const EditorSession&) = delete;

        [[nodiscard]] StudioContext& studio() { return studio_; }
        [[nodiscard]] const StudioContext& studio() const { return studio_; }
        [[nodiscard]] const SceneDocument& scene() const { return studio_.getScene(); }
        [[nodiscard]] GameWorkflow& game() { return game_; }
        [[nodiscard]] StudioLog& log() { return log_; }

        /** @brief Grows with every change of the scene, the selection, or the known components. */
        [[nodiscard]] std::uint64_t revision() const { return revision_; }
        /** @brief Grows when another scene is shown. */
        [[nodiscard]] std::uint64_t sceneRevision() const { return sceneRevision_; }

        bool openProject(const std::string& path);
        /** @brief Creates a project from a template and opens it. @return What is wrong, or an empty string. */
        std::string createProject(const std::string& name, const std::string& directory, const std::string& templateId);
        bool openScene(const std::string& path);
        /** @brief An empty scene with a camera, and in 3D with a sun: enough for something added to be seen. */
        void newScene(const std::string& name, SceneCoordinates coordinates);
        /**
         * @brief Saves, to @p path if given.
         * @param overwrite Even when another program changed the file meanwhile.
         * @return False when there is no path yet, the file was changed, or writing failed.
         */
        bool save(const std::string& path = {}, bool overwrite = false);
        /** @brief The user gives up the unsaved changes of the scene; they will not be offered after the next start. */
        void giveUpChanges() { recovery_.discardForCurrentScene(); }
        /** @brief Whether the project is open in another Studio as well, and which process that is. */
        [[nodiscard]] const ProjectLock& projectLock() const { return projectLock_; }
        [[nodiscard]] bool isModified() const { return studio_.getHistory().isDirty(); }
        [[nodiscard]] std::string title() const;

        /**
         * @param interaction Continues the step that the last edit began, as while something is dragged.
         * @return False when it failed. Everything is as before then, and the Console says why.
         */
        bool execute(std::unique_ptr<StudioCommand> command, bool interaction = false);
        /** @brief Changes the size of a tilemap; every tile stays in its row and column. */
        void resizeTilemap(const Uuid& entity, int columns, int rows, bool interaction = false);
        /** @brief Ends a drag: the next edit is a step of its own. */
        void endInteraction() { studio_.getHistory().endInteraction(); }
        bool undo();
        bool redo();
        /** @brief Undoes or redoes until so many of the history's steps are done. */
        void goToStep(std::size_t steps);

        void select(const Uuid& entity, bool toggle = false);
        void setSelection(std::vector<Uuid> entities);
        /** @brief The selected entities that no other selected one contains, without locked ones. */
        [[nodiscard]] std::vector<Uuid> selectedRoots() const;

        Uuid create(const std::string& archetype, const Uuid& parent = {}, const std::optional<StudioVector3>& position = {});
        void deleteSelection();
        void duplicateSelection();
        /**
         * @brief Puts the selected entities under a new empty one in the middle of them, where they are.
         * @return The new entity, which is then selected; invalid when nothing is.
         */
        Uuid groupSelection();
        /** @brief Moves the children of the selected entities one level up and removes the emptied entities. */
        bool ungroupSelection();
        [[nodiscard]] bool canUngroup() const;
        bool rename(const Uuid& entity, const std::string& name);
        /** @brief Moves an entity in the hierarchy, leaving it where it is seen. */
        bool reparent(const Uuid& entity, const Uuid& parent);
        /**
         * @brief Adds a component, ready to use: a text gets a font, a collider the size of what is seen,
         *        and a rigid body without any collider gets one.
         */
        bool addComponent(const Uuid& entity, const std::string& typeId);
        /** @brief How large an entity's picture is, from one corner to the other, before its own transform. Set by the view. */
        std::function<std::optional<std::pair<StudioVector3, StudioVector3>>(const Uuid&)> extentOf;
        /**
         * @brief What a property of the selected entity can be, by names and what each stands for.
         *
         * The animations of its model for "CNA.ModelAnimation/clip", the joints of its parent's for
         * "CNA.FollowJoint/joint". Empty where anything can be typed.
         */
        [[nodiscard]] std::vector<std::pair<std::string, std::string>> choicesFor(const std::string& typeAndProperty);
        bool removeComponent(const Uuid& entity, const std::string& typeId);
        void setProperty(const Uuid& entity, const std::string& component, const std::string& property,
                         const PropertyValue& value, bool interaction = false);

        /** @brief The selected entities that have @p component, the one the Inspector shows first. */
        [[nodiscard]] std::vector<Uuid> selectedWith(const std::string& component) const;
        /**
         * @brief Sets a value on every selected entity that has the component, as one step.
         *
         * Of a value with several numbers only those are changed on the others that differ from what the
         * first one has: three things of different heights moved to one X keep their heights.
         * @param whole Gives all of them the value as it is.
         */
        void setPropertyOfSelected(const std::string& component, const std::string& property, const PropertyValue& value, bool interaction = false, bool whole = false);
        /** @brief Adds the component to the selected entities that lack it. */
        bool addComponentToSelected(const std::string& typeId);
        bool removeComponentFromSelected(const std::string& typeId);
        void setSelectedEnabled(bool enabled);
        /** @brief A locked entity is neither picked in the picture nor moved, copied or deleted. */
        void setSelectedLocked(bool locked);

        /** @brief What is missing in the scene or contradicts itself, with the entity it is about. */
        [[nodiscard]] std::vector<SceneIssue> checkScene() const;
        /** @brief What the scene refers to and the project has not got, or whose file is gone. */
        [[nodiscard]] std::vector<MissingReference> missingReferences() const;
        /** @brief What is wrong with the project's own settings. */
        [[nodiscard]] std::vector<StudioProjectDiagnostic> checkProject() const;
        /** @brief What the project is built for, and which of these Build and Play use. @return Whether anything changed. */
        bool setTargetProfiles(std::vector<StudioTargetProfile> profiles, std::size_t active);
        /** @brief Chooses the scene a finished game begins with, given as the project names it. */
        bool setStartScene(const std::string& scene);
        /** @brief The entities on one of the project's layers; those that name none are on the first. */
        [[nodiscard]] std::vector<Uuid> entitiesOnLayer(const std::string& layer) const;
        /** @brief Changes the project's layers. Entities keep the name they have. @return Whether anything changed. */
        bool setLayers(std::vector<std::string> layers, std::optional<Project::LayerPairs> separate = std::nullopt);

        /** @brief Writes a behaviour's source file and adds it to @p entity. */
        StudioNewBehaviourResult createBehaviour(const std::string& name, const Uuid& entity);
        /** @brief Turns a +Y down scene into a +Y up one, as one step that can be undone. */
        bool convertToYUp();

        // --- Assets. Every one of these is a step of undo and reports a refusal in the log. ---------

        /** @brief Shows the asset in the Inspector; no entity stays selected. */
        void selectAsset(const Uuid& asset);
        bool renameAsset(const Uuid& asset, const std::string& name);
        /** @param folder In the project, such as `Assets/Textures`. */
        bool moveAsset(const Uuid& asset, const std::string& folder);
        bool moveFolder(const std::string& folder, const std::string& newFolder);
        Uuid duplicateAsset(const Uuid& asset);
        bool deleteAsset(const Uuid& asset);
        /** @brief Copies files of the computer into the project. This is not undone. @return The new assets. */
        std::vector<Uuid> importFiles(const std::vector<std::string>& paths, const std::string& folder = {});
        /** @brief A font for a new text: one of the project, or else the one Studio brings along, which is put there. */
        Uuid defaultFont();
        Uuid createMaterial(const std::string& folder = {});
        /** @brief Surrounds the scene with a panorama: an environment map beside the texture, made unless there is one of it. */
        Uuid createSky(const Uuid& texture);
        void setEnvironmentMap(const Uuid& asset, const EnvironmentMapDocument& map, const std::string& field, bool interaction = false);
        /** @param field What is edited, for merging the steps of one gesture. */
        void setMaterial(const Uuid& asset, const MaterialDocument& material, const std::string& field, bool interaction = false);
        void setImportSetting(const Uuid& asset, const std::string& name, const PropertyValue& value, bool interaction = false);
        /** @brief Puts a texture, model or prefab into the scene. @return The new entity. */
        Uuid placeAsset(const Uuid& asset, const std::optional<StudioVector3>& position = {}, const Uuid& parent = {});

        /** @brief Where an asset is used, the scene as it is now included. Reads the project's files. */
        [[nodiscard]] std::vector<AssetUsage> usesOf(const Uuid& asset);
        /** @brief What an asset uses itself. Reads the project's files. */
        [[nodiscard]] std::vector<Uuid> usedBy(const Uuid& asset);
        /** @brief Files and assets that may stand for one whose file is gone, the likeliest first. */
        [[nodiscard]] std::vector<RelinkCandidate> candidatesFor(const Uuid& missing) const { return studioRelinkCandidates(studio_.getAssets(), missing, 5); }
        /** @brief Takes one of them: the asset gets its file back, which is not undone, or the scene refers to the other asset. */
        bool relink(const Uuid& missing, const RelinkCandidate& candidate);
        /** @brief Lets the scene refer to another asset, or with an invalid @p with to none. */
        bool replaceReferences(const Uuid& asset, const Uuid& with);
        /** @brief Reads the file's size and format again. */
        void reimport(const Uuid& asset);
        /** @brief Shows a file or folder of the project in the desktop's file manager. */
        bool reveal(const std::string& path);

        /** @brief The assets the user marked, and those used last. Kept beside the project, not in it. */
        [[nodiscard]] const StudioAssetShortcuts& shortcuts() const { return shortcuts_; }
        void toggleFavourite(const Uuid& asset);

        /** @brief Gives an entity a material. @return False when no component takes one. */
        bool assignMaterial(const Uuid& entity, const Uuid& material);

        /** @brief Makes a prefab of an entity and what is below it; the entity becomes its first instance. */
        Uuid createPrefab(const Uuid& entity);
        /** @brief The instance that an entity belongs to, or nothing. */
        [[nodiscard]] Uuid prefabInstanceOf(const Uuid& entity) const;
        [[nodiscard]] std::vector<PrefabOverride> prefabOverrides(const Uuid& instance);
        /** @brief Writes what is different in this instance into the prefab. */
        bool applyPrefab(const Uuid& instance);
        bool revertPrefab(const Uuid& instance);

        /** @brief Assets whose files changed since the last call; what was drawn from them is out of date. */
        [[nodiscard]] std::vector<Uuid> takeChangedAssets() { return std::exchange(changedAssets_, {}); }
        /** @brief Sizes and formats of new or changed files are being read. */
        [[nodiscard]] bool isImporting() const { return imports_.isRunning() || imports_.getQueuedCount() > 0; }
        [[nodiscard]] std::uint64_t assetRevision() const { return assetRevision_; }

        // --- Work that was not saved when Studio ended ------------------------------------------------

        [[nodiscard]] StudioRecoverySession& recovery() { return recovery_; }
        // --- The user's own settings ------------------------------------------------------------------

        [[nodiscard]] const StudioPreferences& preferences() const { return preferences_; }
        /** @brief Takes them over at once and keeps them. @return What is wrong, or an empty string. */
        std::string setPreferences(const StudioPreferences& preferences);
        /** @brief Shows a file, given as the project names it, in the editor the user has set. @return What is wrong, or an empty string. */
        std::string openInExternalEditor(const std::string& path, int line = 0);
        /** @brief The projects opened last, the newest first. */
        [[nodiscard]] const StudioRecentProjectsStore& recent() const { return recent_; }
        /** @brief Shows the scene as it was when Studio ended. */
        bool recover();

        /** @brief Listens to the build and the game. Once per frame. */
        void poll();

    private:
        /** @brief Adds to @p plan what adding the component takes. @return False when it is there already. */
        bool planComponent(CompositeCommand& plan, const Uuid& entity, const std::string& typeId);
        void changed() { ++revision_; }
        void mirror(const StudioCommand* command);
        /** @brief Runs a command that says itself whether it can. */
        template <typename Command>
        bool attempt(std::unique_ptr<Command> command);
        void assetChanged(const Uuid& asset);
        void rescanAssets();
        void used(const Uuid& asset);
        void keepShortcuts();
        [[nodiscard]] AssetDependencyIndex indexUses();
        void applyPreferences();
        void pollAssets(double seconds);
        /** @brief Once a second: the scene's file, and another Studio, that may have changed or gone. */
        void pollOutside(double seconds);
        /** @brief After a command was undone or done again that may have changed files. */
        void filesMayHaveChanged(const StudioCommand* command);
        [[nodiscard]] std::string assetFolder(const std::string& folder) const;
        [[nodiscard]] std::string freeAssetPath(const std::string& folder, const std::string& stem, const std::string& extension) const;

        StudioLog log_;
        StudioContext studio_;
        GameWorkflow game_{studio_};
        StudioRecoverySession recovery_{studio_};
        ProjectLock projectLock_;
        /** @brief When the scene's file was written that was last found changed. */
        std::filesystem::file_time_type seenScene_{};
        double sinceOutside_ = 0.0;
        StudioPreferencesStore preferencesStore_{StudioPreferencesStore::defaultPath()};
        StudioPreferences preferences_;
        /** @brief The map as it was before a size that is still being dragged, so that a smaller one on the way costs nothing. */
        struct ResizedTilemap { Uuid entity; TilemapGrid before; std::uint64_t revision = 0; };
        std::optional<ResizedTilemap> resized_;
        StudioRecentProjectsStore recent_{StudioRecentProjectsStore::defaultPath()};
        AssetWatcher watcher_;
        /** @brief Copies a model and what it needs into a new folder. @return The model's path in the project, or empty. */
        std::string importModelWithFiles(const std::filesystem::path& from, const std::vector<std::string>& needed, const std::string& folder, std::set<std::filesystem::path>& brought);

        StudioImportQueue imports_;
        std::uint64_t seenImports_ = 0;
        std::set<std::string> toldFailures_;
        StudioAssetShortcuts shortcuts_;
        StudioJobSystem jobs_{StudioJobMode::Threaded, 1};  ///< After what its jobs report to, so that it ends first.
        std::vector<Uuid> changedAssets_;
        std::uint64_t assetRevision_ = 1;
        std::chrono::steady_clock::time_point lastPoll_ = std::chrono::steady_clock::now();
        double sinceScan_ = 0.0;
        std::string folderTimes_;
        std::uint64_t revision_ = 1;
        std::uint64_t sceneRevision_ = 1;
    };
}
