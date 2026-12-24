// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file CNA/Studio/StudioContext.hpp
 * @brief The single object every panel, command and plugin is handed.
 *
 * StudioContext owns the open project, the open scene, the component registry, the asset
 * database, the undo stack and the selection. Panels hold a reference to it and nothing else,
 * which keeps the panel layer free of globals and makes a panel testable by handing it a context
 * built over a scratch document.
 *
 * It deliberately does *not* own the UI: the context is what the headless build uses, and pulling
 * a toolkit dependency in here would undo the separation StudioUi exists to create.
 */

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Assets/AssetDocumentCache.hpp"
#include "CNA/Studio/Assets/AssetImporters.hpp"
#include "CNA/Studio/Assets/MaterialDocument.hpp"
#include "CNA/Studio/Plugins/PluginExtensions.hpp"
#include "CNA/Studio/Assets/MeshCache.hpp"
#include "CNA/Studio/Scene/SceneModels.hpp"
#include "CNA/Studio/Core/ComponentDescriptor.hpp"
#include "CNA/Studio/Core/StudioCommand.hpp"
#include "CNA/Studio/Core/Uuid.hpp"
#include "CNA/Studio/Project/LanguageAdapter.hpp"
#include "CNA/Studio/Project/Project.hpp"
#include "CNA/Studio/Scene/SceneDocument.hpp"
#include "CNA/Studio/Ui/StudioUi.hpp"

namespace CNA::Studio
{
    /**
     * @brief The editor's shared, non-UI state.
     *
     * Selection is a list rather than a single id because multi-select is not something to retrofit:
     * every command that acts on "the selection" has to be written against a set from the start, or
     * it will be rewritten later.
     */
    class StudioContext
    {
    public:
        /** @brief A console sink. The application installs one that forwards into the UI. */
        using LogSink = std::function<void(LogSeverity, const std::string&)>;

        StudioContext();

        [[nodiscard]] Project& getProject() { return project_; }
        [[nodiscard]] const Project& getProject() const { return project_; }

        /**
         * @brief The languages this build of Studio can author in.
         *
         * Held here for the same reason the component registry is: it is shared, non-UI state that
         * every panel needs and none should construct for itself. It is not a locator — it is a
         * member of an object that is already a constructor argument everywhere, which is the
         * distinction `docs/ARCHITECTURE.md` §10.1 draws.
         */
        [[nodiscard]] StudioLanguageRegistry& getLanguages() { return languages_; }
        [[nodiscard]] const StudioLanguageRegistry& getLanguages() const { return languages_; }

        /**
         * @brief The adapter for the open project's language, or null when nothing implements it.
         *
         * Null is a real answer and callers must handle it: a `.cnaproject` naming a language this
         * build has no adapter for is a project Studio can show and cannot build, and saying so is
         * better than quietly treating it as something else.
         */
        [[nodiscard]] const StudioLanguageAdapter* getLanguage() const
        {
            return languages_.forProject(project_);
        }

        [[nodiscard]] SceneDocument& getScene() { return scene_; }
        [[nodiscard]] const SceneDocument& getScene() const { return scene_; }

        [[nodiscard]] ComponentRegistry& getComponentRegistry() { return components_; }
        [[nodiscard]] const ComponentRegistry& getComponentRegistry() const { return components_; }

        /**
         * @brief Returns the importer settings schemas.
         *
         * A separate registry from the component one: an importer id and a component type id are
         * different namespaces, and a project that named a component "CNA.TextureImporter" should
         * not silently become editable as an importer.
         */
        /** @brief Panels and menu commands contributed by plugins (ED-412). */
        [[nodiscard]] PluginExtensionRegistry& getPluginExtensions() { return pluginExtensions_; }
        [[nodiscard]] const PluginExtensionRegistry& getPluginExtensions() const
        {
            return pluginExtensions_;
        }

        [[nodiscard]] ComponentRegistry& getImporterRegistry() { return importers_; }
        [[nodiscard]] const ComponentRegistry& getImporterRegistry() const { return importers_; }

        [[nodiscard]] AssetDatabase& getAssets() { return assets_; }
        [[nodiscard]] const AssetDatabase& getAssets() const { return assets_; }

        /**
         * @brief Returns the imported-model cache (plan.md ED-405).
         *
         * Here rather than in the viewport, beside the sprite sizes it resembles, for one reason:
         * a `MeshData` needs no CNA. Keeping it in the context means the *standalone* build draws
         * real models -- `--headless --view=3d` and the CI wireframe tests included -- and that
         * when ED-402 arrives it uploads what this already holds instead of reading every file a
         * second way.
         */
        [[nodiscard]] MeshCache& getMeshes() { return meshes_; }
        [[nodiscard]] const MeshCache& getMeshes() const { return meshes_; }

        /** @brief Returns a mesh provider bound to this context's cache and asset database. */
        [[nodiscard]] MeshProvider makeMeshProvider()
        {
            return meshes_.makeProvider(assets_);
        }

        /**
         * @brief Returns a `MaterialProvider` that reads `.cnamaterial` assets (ED-403).
         *
         * Read on each ask rather than cached, unlike meshes. A material is a few dozen bytes of
         * JSON against a mesh's megabytes, and the cache a mesh needs exists to stop a whole-file
         * parse happening sixty times a second -- the same cache here would buy microseconds and
         * cost a second thing to invalidate when a file changes on disk.
         */
        [[nodiscard]] MaterialProvider makeMaterialProvider();

        /**
         * @brief Documents read out of asset files, kept until something changes them.
         *
         * `plan.md` STUDIO-19006. Owned here rather than by the Inspector, which is where it
         * started, because the *renderer* needs the same documents the Inspector is showing and
         * needs them sixty times a second. Two caches would be two copies of one file and two
         * chances to disagree about a material a user is editing while looking at it.
         *
         * Invalidated on every command, coarsely and deliberately: any command may have written
         * an asset file -- a material edit, a prefab Apply -- and keeping a document Studio has
         * just overwritten would show the user the version before their own edit.
         */
        [[nodiscard]] StudioAssetDocumentCache& getDocuments() { return documents_; }

        [[nodiscard]] CommandHistory& getHistory() { return history_; }
        [[nodiscard]] const CommandHistory& getHistory() const { return history_; }

        /** @brief Returns true when a project is open. */
        [[nodiscard]] bool hasProject() const { return !project_.getFilePath().empty(); }

        /** @brief Returns the path of the currently open scene file, or an empty string. */
        [[nodiscard]] const std::string& getScenePath() const { return scenePath_; }

        /**
         * @brief Opens a `.cnaproject`, scans its assets and loads its startup scene.
         *
         * A failure to load the startup scene is reported but does not fail the open: a project
         * whose scene file is broken is exactly the project a user needs the editor for.
         *
         * @param path The `.cnaproject` to open.
         * @param problem Filled in with the reason when the open fails, so a caller can put it
         *                somewhere the user is already looking rather than only in the log
         *                (`plan.md` STUDIO-31008). Optional.
         * @return False only when the project file itself cannot be read.
         */
        bool openProject(const std::string& path, std::string* problem = nullptr);

        /** @brief Loads a scene file into the context, clearing the undo history. */
        bool openScene(const std::string& path, std::string* problem = nullptr);

        /**
         * @brief Saves the open scene back to getScenePath(), or to @p path when supplied.
         *
         * Refused when another program wrote the scene's file since Studio read or wrote it: saving
         * would undo that without a word.
         * @param overwrite Saves in spite of that.
         */
        bool saveScene(const std::string& path = {}, bool overwrite = false);

        /** @brief Whether the open scene's file is there and no longer holds what Studio last read or wrote. */
        [[nodiscard]] bool isSceneChangedOutside() const;

        /** @brief Says which file the open document belongs to, for one that did not come from it; empty for none. */
        void setScenePath(const std::string& path);

        /**
         * @brief Saves the scene as a new file, which gives the scene its name.
         * @param path Where to. The scene keeps its old name and file when this fails.
         * @return True on success.
         */
        bool saveSceneAs(const std::string& path);

        /** @brief Replaces the open scene with an empty one holding a camera, and in 3D a sun. */
        void newScene(std::string name = "Untitled", SceneCoordinates coordinates = SceneCoordinates::YDown);

        /**
         * @brief Reads the component types the game's last build described and makes them editable.
         *
         * Components of the open scene are read anew against them, so values keep their place in the
         * file and gain their types. Types that are gone are unknown again; their data stays. When
         * there is no description, or it cannot be read, what was known stays known.
         */
        void refreshGameComponents();
        /** @brief Makes a component that is written but not built known by name, without fields. */
        void announceGameComponent(const std::string& typeId, const std::string& displayName);
        /** @brief The types that come from the game, not from Studio or a plugin. */
        [[nodiscard]] const std::vector<std::string>& getGameComponents() const { return gameComponents_; }

        /** @brief Notified of each command as it is executed. */
        using CommandObserver = std::function<void(const StudioCommand&)>;

        /**
         * @brief Installs the command observer. Passing an empty function removes it.
         *
         * Exists so the application can mirror a document change into a running player without the
         * context having to know what a player is. It is called on every execute(), including the
         * ones that merge into the previous entry -- a gizmo drag whose intermediate steps never
         * reached the player would arrive there as one jump at the end.
         */
        void setCommandObserver(CommandObserver observer) { commandObserver_ = std::move(observer); }

        /**
         * @brief Fires the command observer for @p command, as execute() does for anything it pushes.
         *
         * Undo and redo bypass execute() -- they act directly on the history, since there is no new
         * command to run through it -- so a caller mirroring live edits to a running player calls
         * this explicitly with whichever entry undo or redo just made current, or a reversed edit
         * would show up in the document and nowhere else.
         */
        void announceCommand(const StudioCommand& command)
        {
            // The cached documents go here rather than in `execute`, and the reason is the
            // paragraph above: undo and redo bypass `execute` entirely. Invalidating there would
            // have left a material edit visible in the viewport and its *undo* not -- the file
            // back as it was and the renderer still drawing the version the user just took back
            // (`plan.md` STUDIO-19006). This is the one place every document change passes.
            documents_.invalidate();

            if (commandObserver_) { commandObserver_(command); }
        }

        /** @brief Runs @p command through the undo stack. @return False when it failed, which is logged. */
        bool execute(std::unique_ptr<StudioCommand> command, MergePolicy policy = MergePolicy::NewEntry);

        /** @brief Returns the selected entity ids, in selection order. */
        [[nodiscard]] const std::vector<Uuid>& getSelection() const { return selection_; }

        /** @brief Returns the first selected id, or the nil Uuid when nothing is selected. */
        [[nodiscard]] Uuid getPrimarySelection() const;

        /** @brief Returns true when @p id is selected. */
        [[nodiscard]] bool isSelected(const Uuid& id) const;

        /** @brief Replaces the selection with @p id, or clears it when @p id is nil. */
        void select(const Uuid& id);

        /** @brief Returns the asset the inspector is showing, or the nil Uuid. */
        [[nodiscard]] const Uuid& getSelectedAsset() const { return selectedAsset_; }

        /**
         * @brief Selects an asset for inspection, clearing any entity selection.
         *
         * The inspector shows one thing at a time. Two independent selections would leave the
         * user unable to tell which of them the panel is about, and the answer would change
         * depending on which they touched last anyway.
         */
        void selectAsset(const Uuid& id);

        /** @brief Replaces the selection wholesale. */
        void setSelection(std::vector<Uuid> ids);

        /** @brief Adds @p id to the selection when absent, removes it when present. */
        void toggleSelection(const Uuid& id);

        /** @brief Clears the selection. */
        void clearSelection();

        /**
         * @brief Drops selected ids that no longer exist in the scene.
         *
         * Called after any command that may delete entities. Without it, the inspector would keep
         * showing a deleted entity, and the next command would target a missing id.
         */
        void pruneSelection();

        /** @brief Installs the console sink. Passing an empty function silences logging. */
        void setLogSink(LogSink sink) { logSink_ = std::move(sink); }

        /** @brief Emits a console message. Safe to call with no sink installed. */
        void log(LogSeverity severity, const std::string& message) const;

    private:
        Project project_;

        /** @brief Every language adapter this build ships. See @ref getLanguages. */
        StudioLanguageRegistry languages_ = studioBuiltInLanguages();

        SceneDocument scene_;
        ComponentRegistry components_;
        PluginExtensionRegistry pluginExtensions_;
        ComponentRegistry importers_;
        AssetDatabase assets_;

        /** @brief Asset documents, shared by the Inspector and the renderer. @see getDocuments */
        StudioAssetDocumentCache documents_;
        MeshCache meshes_;
        CommandHistory history_;
        std::vector<Uuid> selection_;
        Uuid selectedAsset_;
        std::string scenePath_;
        /** @brief What Studio last read from or wrote to the scene's file: its hash, and when it was written. */
        std::string sceneOnDisk_;
        /** @brief When the file with the hash last compared was written, and the answer. Reading it anew each time is spared. */
        mutable std::int64_t comparedTime_ = 0;
        mutable bool comparedChanged_ = false;
        std::vector<std::string> gameComponents_;
        LogSink logSink_;
        CommandObserver commandObserver_;
    };
}
