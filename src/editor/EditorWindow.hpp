// SPDX-License-Identifier: MS-PL
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>

#include <CNAUI/scene/Scene.hpp>
#include <CNAUI/scene/control/Alert.hpp>
#include <CNAUI/scene/control/Button.hpp>
#include <CNAUI/scene/control/ContextMenu.hpp>
#include <CNAUI/scene/control/Label.hpp>
#include <CNAUI/scene/control/TextField.hpp>
#include <CNAUI/scene/control/ListView.hpp>
#include <CNAUI/scene/control/Menu.hpp>
#include <CNAUI/scene/control/TabPane.hpp>
#include <CNAUI/scene/control/ToggleButton.hpp>
#include <CNAUI/scene/control/TreeView.hpp>
#include <CNAUI/scene/control/Menu.hpp>
#include <CNAUI/scene/input/KeyCode.hpp>
#include <CNAUI/scene/layout/BorderPane.hpp>
#include <CNAUI/scene/layout/Pane.hpp>
#include <CNAUI/scene/layout/StackPane.hpp>
#include <CNAUI/scene/layout/VBox.hpp>
#include <CNAUI/stage/FileChooser.hpp>
#include <CNAUI/stage/Stage.hpp>

#include "AssetPane.hpp"
#include "CodePane.hpp"
#include "DebugPane.hpp"
#include "ProfilerPane.hpp"
#include "DockArea.hpp"
#include "Inspector.hpp"
#include "PluginPane.hpp"
#include "CNA/Studio/RendererComparison.hpp"
#include "CNA/Studio/Editor/SceneViewport.hpp"
#include "CNA/Gameplay/AudioPlayer.hpp"
#include "CNA/Gameplay/SceneRenderer.hpp"

namespace CNA::Studio::Editor
{
    /** @brief A row of the scene tree. */
    struct EntityRow
    {
        Uuid id;
        std::string name;
        bool enabled = true;
        bool locked = false;
        [[nodiscard]] std::string toString() const { return name; }
        friend bool operator==(const EntityRow&, const EntityRow&) = default;
    };

    /**
     * @brief The editor's window, made of CNAUI's nodes.
     *
     * It only shows the session and calls it; whatever it does can be done, and is tested, without
     * it. The scene's picture is not a node: a region without a background is left open in the
     * middle, viewArea() says where, and the game that hosts the window draws there. Input for the
     * picture does come through that region, so that it obeys the same focus and capture as the rest.
     */
    class EditorWindow
    {
    public:
        EditorWindow(EditorSession& session, SceneViewport& view, cnaui::stage::Stage& stage);
        ~EditorWindow();

        [[nodiscard]] const std::shared_ptr<cnaui::scene::Scene>& scene() const { return scene_; }
        /** @brief Shows what changed since the last frame. */
        void update(float seconds);
        /** @brief Where the scene's picture belongs, in the interface's units; empty when it is not shown. */
        [[nodiscard]] cnaui::geometry::Bounds viewArea() const;
        /** @brief Puts a line under the picture, such as what was drawn. */
        void setViewStatus(const std::string& text);
        /** @brief The Code mode takes the place of the scene and the Inspector. */
        void showCode(bool code);
        [[nodiscard]] bool isCodeShown() const { return coding_; }
        [[nodiscard]] const RendererComparison& comparison() const { return comparison_; }
        /** @brief Shows a source file, given absolutely or as the project names it. */
        void openCode(const std::string& path, const std::optional<TextPosition>& at = {});
        [[nodiscard]] CodeWorkspace& code() { return code_; }
        [[nodiscard]] CodePane& codePane() { return codePane_; }
        [[nodiscard]] const ProfilerPane& profilerPane() const { return profilerPane_; }
        [[nodiscard]] AssetPane& assetPane() { return assetPane_; }
        [[nodiscard]] DockArea& dock() { return dock_; }

        /** @brief Asks about unsaved changes, then calls @p go unless the user cancels. */
        void whenSaved(std::function<void()> go);
        /** @brief Ends the editor, after that question. While it, or another, waits for its answer nothing happens. */
        void close();
        /** @brief What the scene's meshes are shown as in the 2D and the 3D view. */
        [[nodiscard]] Gameplay::MeshView meshView() const;
        std::function<void()> onQuit;
        /** @brief A halted game has the keyboard and does nothing with it, so the window is to come to the front. */
        std::function<void()> onRaise;
        /** @brief Whether a sound of the project is being played, by Listen in the Inspector. */
        [[nodiscard]] bool isListening() const { return listening_; }
        /** @brief The renderer that draws here, and those a game built with this Studio has. */
        std::string renderer;
        std::vector<std::string> renderers;
        /** @brief Writes the scene as the view shows it. @return What is wrong, or an empty string. */
        std::function<std::string(const std::string&)> onSavePicture;

    private:
        using TreeItemPtr = std::shared_ptr<cnaui::scene::control::TreeItem<EntityRow>>;

        [[nodiscard]] std::shared_ptr<cnaui::scene::Node> buildMenus();
        [[nodiscard]] std::shared_ptr<cnaui::scene::Node> buildToolbar();
        [[nodiscard]] std::shared_ptr<cnaui::scene::Node> buildTree();
        [[nodiscard]] std::shared_ptr<cnaui::scene::Node> buildView();
        void buildPanels();
        void fillViewMenu();
        [[nodiscard]] std::shared_ptr<cnaui::scene::Node> buildStart();
        [[nodiscard]] std::vector<std::shared_ptr<cnaui::scene::control::MenuItem>> createItems();

        void renameInTree();
        void toggleShown();
        void toggleLocked();
        /** @brief What the game is built for: system, renderer, configuration. */
        void editTargets();
        void fillProblemMenu();
        void listen(const Uuid& clip, float volume, float pitch, float pan);
        void refreshTree();
        void refreshSelection();
        void refreshToolbar();
        /** @brief The projects opened last, on the start page and in the File menu. */
        void refreshRecent();
        void offerRecovery();
        void warnOpenElsewhere();
        void refreshConsole();
        void refreshHistory();
        void refreshProblems();

        void openProject();
        void newProject();
        void openScene();
        void editPreferences();
        /** @brief The project's layers: their names and their order. */
        void editLayers();
        /** @brief The keys of every command in the menu. */
        void editShortcuts();
        /** @brief Gives the commands their keys: the user's, or those they came with. */
        void applyShortcuts();
        void fillLayerMenu();
        Gameplay::MeshView surfaces_ = Gameplay::MeshView::Picture;
        void openExternally();
        void makePackage(StudioBuildKind kind = StudioBuildKind::Package);
        /** @brief Writes what the view shows to the project's `Captures`. */
        void savePicture();
        /** @brief Builds the game, then has every renderer draw the same moment of it. */
        void compareRenderers();
        void showComparison();
        /** @brief What a report of a fault should say about this editor and the machine. */
        void showDiagnostics();
        /** @brief The colours the user chose. */
        void applyTheme();
        void openRecent(const std::string& path);
        void askName(const std::string& title, const std::string& question, const std::string& name, std::function<void(const std::string&)> done);
        void importAssets(const std::string& folder);
        /** @brief What is dropped on the picture or on a row of the tree. */
        [[nodiscard]] bool dropAsset(const cnaui::scene::input::DragEvent& event, const std::optional<StudioVector2>& at, const Uuid& onto);
        void saveAs(std::function<void()> then = {});
        /** @brief Another program wrote the scene since it was opened: this one, or that. */
        void askWhichToKeep(std::function<void()> then);
        void save(std::function<void()> then = {});
        void askToSave(const std::string& question, std::function<void()> save, std::function<void()> discard);
        void newBehaviour();
        /** @brief Offers to make a 1.0 project a game that has behaviours. */
        void adoptGameplay();
        void playOrResume();
        /** @brief Builds the game for the debugger and runs it there. */
        void debug();
        /** @brief Ends the running game and starts it anew, built from what is there now. */
        void restart();
        void build();
        void undo();
        void redo();
        /** @brief Before the game is built. */
        [[nodiscard]] bool saveCode();
        void openProblem(int row);
        void tell(const std::string& title, const std::string& text);

        EditorSession& session_;
        SceneViewport& view_;
        cnaui::stage::Stage& stage_;
        Inspector inspector_;
        CodeWorkspace code_;
        CodePane codePane_;
        DebugPane debugPane_;
        ProfilerPane profilerPane_;
        AssetPane assetPane_;
        DockArea dock_;
        bool coding_ = false;

        std::shared_ptr<cnaui::scene::Scene> scene_;
        std::shared_ptr<cnaui::scene::layout::BorderPane> root_, centre_;
        std::shared_ptr<cnaui::scene::Node> workspace_, start_;
        std::shared_ptr<cnaui::scene::layout::Pane> area_;
        std::shared_ptr<cnaui::scene::control::TreeView<EntityRow>> tree_;
        std::unordered_map<Uuid, TreeItemPtr> items_;
        std::shared_ptr<cnaui::scene::control::ListView<std::string>> console_, problems_, buildLog_, history_;
        std::shared_ptr<cnaui::scene::control::Label> sceneName_, status_, viewStatus_;
        std::shared_ptr<cnaui::scene::control::Button> undo_, redo_, play_, debug_, pause_, step_, stop_;
        std::shared_ptr<cnaui::scene::control::MenuItem> undoItem_, redoItem_, convertItem_, adoptItem_, groupItem_, ungroupItem_;
        std::shared_ptr<cnaui::scene::control::MenuItem> debugItem_, continueItem_, haltItem_, overItem_, intoItem_, outItem_;
        std::vector<std::pair<Tool, std::shared_ptr<cnaui::scene::control::ToggleButton>>> tools_;
        std::vector<std::pair<ViewMode, std::shared_ptr<cnaui::scene::control::ToggleButton>>> modes_;
        std::shared_ptr<cnaui::scene::control::ToggleButton> snap_, codeMode_;

        // A dialog lives in the window that shows it and ends in a later frame, so it is kept here.
        std::shared_ptr<cnaui::scene::control::DialogBase> dialog_;
        /** @brief Does it in the next frame, as what follows a dialog must, for it may show another one. */
        void later(std::function<void()> action) { later_.push_back(std::move(action)); }
        std::vector<std::function<void()>> later_;
        cnaui::stage::FileChooser chooser_;
        std::vector<cnaui::util::ScopedSubscription> subscriptions_;

        std::uint64_t seen_ = 0, seenScene_ = 0, seenLog_ = 0;
        std::string seenTitle_;
        bool seenRecent_ = false;
        std::uint64_t recentScene_ = 0;
        std::uint64_t offered_ = 0;  ///< The scene whose unsaved work was offered.
        std::string warnedElsewhere_;  ///< The project whose being open in another Studio was told.
        std::shared_ptr<cnaui::scene::layout::VBox> recent_;
        std::shared_ptr<cnaui::scene::control::Menu> recentMenu_, viewMenu_, layerMenu_;
        std::optional<GameWorkflow::State> seenGame_;
        struct Command { std::string id, name, keys; cnaui::scene::control::MenuItemPtr item; };  ///< With the keys it came with.
        std::vector<Command> commands_;
        std::pair<cnaui::scene::input::KeyCode, std::uint64_t> pressed_{cnaui::scene::input::KeyCode::UNDEFINED, 0};  ///< The last key, and how many had gone down with it.
        std::vector<std::pair<std::string, std::unique_ptr<PluginPane>>> pluginPanes_;  ///< With the ids of their panels.
        std::optional<bool> light_;
        std::vector<SceneIssue> issues_;
        std::vector<MissingReference> missing_;
        std::vector<StudioProjectDiagnostic> projectIssues_;
        std::shared_ptr<cnaui::scene::control::ContextMenu> problemMenu_;
        std::shared_ptr<cnaui::scene::control::TextField> treeSearch_;
        bool listening_ = false;
        std::unique_ptr<Gameplay::AudioPlayer> sounds_;  ///< Made when something is listened to, for it opens the sound card.
        RendererComparison comparison_;
        bool compareAfterBuild_ = false;
        std::uint64_t checked_ = 0;  ///< The revision the scene was checked at.
        std::chrono::steady_clock::time_point checkedAt_{};
        bool syncing_ = false;
        std::set<char> flying_;
    };
}
