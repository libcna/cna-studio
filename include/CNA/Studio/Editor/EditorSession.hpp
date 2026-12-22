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

#include "CNA/Studio/GameWorkflow.hpp"
#include "CNA/Studio/StudioContext.hpp"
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
        /** @brief Saves, to @p path if given. @return False when there is no path yet, or writing failed. */
        bool save(const std::string& path = {});
        [[nodiscard]] bool isModified() const { return studio_.getHistory().isDirty(); }
        [[nodiscard]] std::string title() const;

        /** @param interaction Continues the step that the last edit began, as while something is dragged. */
        void execute(std::unique_ptr<StudioCommand> command, bool interaction = false);
        /** @brief Ends a drag: the next edit is a step of its own. */
        void endInteraction() { studio_.getHistory().endInteraction(); }
        bool undo();
        bool redo();

        void select(const Uuid& entity, bool toggle = false);
        void setSelection(std::vector<Uuid> entities);
        /** @brief The selected entities that no other selected one contains, without locked ones. */
        [[nodiscard]] std::vector<Uuid> selectedRoots() const;

        Uuid create(const std::string& archetype, const Uuid& parent = {}, const std::optional<StudioVector3>& position = {});
        void deleteSelection();
        void duplicateSelection();
        bool rename(const Uuid& entity, const std::string& name);
        /** @brief Moves an entity in the hierarchy, leaving it where it is seen. */
        bool reparent(const Uuid& entity, const Uuid& parent);
        bool addComponent(const Uuid& entity, const std::string& typeId);
        bool removeComponent(const Uuid& entity, const std::string& typeId);
        void setProperty(const Uuid& entity, const std::string& component, const std::string& property,
                         const PropertyValue& value, bool interaction = false);
        /** @brief Writes a behaviour's source file and adds it to @p entity. */
        StudioNewBehaviourResult createBehaviour(const std::string& name, const Uuid& entity);
        /** @brief Turns a +Y down scene into a +Y up one, as one step that can be undone. */
        bool convertToYUp();

        /** @brief Listens to the build and the game. Once per frame. */
        void poll();

    private:
        void changed() { ++revision_; }
        void mirror(const StudioCommand* command);

        StudioLog log_;
        StudioContext studio_;
        GameWorkflow game_{studio_};
        std::uint64_t revision_ = 1;
        std::uint64_t sceneRevision_ = 1;
    };
}
