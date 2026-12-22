// SPDX-License-Identifier: MS-PL
#include "EditorWindow.hpp"

#include <algorithm>
#include <filesystem>

#include <CNAUI/scene/control/ComboBox.hpp>
#include <CNAUI/scene/control/ContextMenu.hpp>
#include <CNAUI/scene/control/MenuBar.hpp>
#include <CNAUI/scene/control/MenuButton.hpp>
#include <CNAUI/scene/control/SplitPane.hpp>
#include <CNAUI/scene/control/TextField.hpp>
#include <CNAUI/scene/control/TextInputDialog.hpp>
#include <CNAUI/scene/control/ToggleGroup.hpp>
#include <CNAUI/scene/control/Tooltip.hpp>
#include <CNAUI/scene/control/cell/TextFieldTreeCell.hpp>
#include <CNAUI/scene/layout/GridPane.hpp>
#include <CNAUI/scene/layout/HBox.hpp>
#include <CNAUI/stage/DirectoryChooser.hpp>

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Project/ProjectTemplate.hpp"
#include "CNA/Studio/Scene/EntityArchetypes.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "Style.hpp"

namespace CNA::Studio::Editor
{
    using namespace cnaui;
    using namespace cnaui::scene::control;
    using scene::NodePtr;
    using scene::input::KeyCode;
    using scene::input::KeyCombination;
    using scene::input::KeyEvent;
    using scene::input::MouseButton;
    using scene::input::MouseEvent;
    using scene::layout::BorderPane;
    using scene::layout::HBox;
    using scene::layout::Priority;
    using scene::layout::VBox;

    namespace
    {
        MenuItemPtr menuItem(const std::string& text, const std::string& id, const std::string& keys, std::function<void()> action)
        {
            auto item = std::make_shared<MenuItem>(text);
            item->setId(id);
            if (!keys.empty()) { item->setAccelerator(KeyCombination::keyCombination(keys)); }
            item->setOnAction([action = std::move(action)](event::ActionEvent&) { action(); });
            return item;
        }

        template <typename ButtonType_ = Button>
        std::shared_ptr<ButtonType_> toolButton(const std::string& text, const std::string& id, const std::string& tip, std::function<void()> action)
        {
            auto button = std::make_shared<ButtonType_>(text);
            button->setId(id);
            button->setTooltip(std::make_shared<Tooltip>(tip));
            button->setFocusTraversable(false);  // The picture keeps the keyboard.
            button->setOnAction([action = std::move(action)](event::ActionEvent&) { action(); });
            return button;
        }

        Modifiers modifiersOf(const scene::input::InputEvent& event) { return {event.isShiftDown(), event.isControlDown(), event.isAltDown()}; }

        std::optional<PointerButton> buttonOf(MouseButton button)
        {
            switch (button)
            {
                case MouseButton::PRIMARY: return PointerButton::Left;
                case MouseButton::MIDDLE: return PointerButton::Middle;
                case MouseButton::SECONDARY: return PointerButton::Right;
                default: return std::nullopt;
            }
        }

        /** @brief A row that can be renamed in place and dragged onto another. */
        class EntityCell final : public cell::TextFieldTreeCell<EntityRow>
        {
        public:
            explicit EntityCell(std::function<bool(const Uuid&, const Uuid&)> move)
                : TextFieldTreeCell(util::StringConverter<EntityRow>::of([](const EntityRow& row) { return row.name; },
                                                                         [](const std::string& text) { return EntityRow{{}, text, true}; }))
            {
                using namespace scene::input;
                setOnDragDetected([this](MouseEvent& event) {
                    if (isEmpty() || isEditing()) { return; }
                    startDragAndDrop(TransferMode::MOVE).setContent(ClipboardContent().putString("entity:" + getItem().id.toString()));
                    event.consume();
                });
                setOnDragOver([this](DragEvent& event) {
                    if (entityOf(event).isValid()) { event.acceptTransferModes(TransferMode::MOVE); pseudoClassStateChanged(css::PseudoClass::getPseudoClass("drop"), true); }
                    event.consume();
                });
                setOnDragExited([this](DragEvent&) { pseudoClassStateChanged(css::PseudoClass::getPseudoClass("drop"), false); });
                setOnDragDropped([this, move = std::move(move)](DragEvent& event) {
                    // Onto the empty space below the rows makes it a root.
                    event.setDropCompleted(move(entityOf(event), isEmpty() ? Uuid{} : getItem().id));
                    event.consume();
                });
            }

        protected:
            void updateItem(const EntityRow& row, bool empty) override
            {
                TextFieldTreeCell::updateItem(row, empty);
                pseudoClassStateChanged(css::PseudoClass::getPseudoClass("off"), !empty && !row.enabled);
            }

        private:
            static Uuid entityOf(const scene::input::DragEvent& event)
            {
                if (!event.getDragboard().hasString()) { return {}; }
                const std::string text = event.getDragboard().getString();
                return text.starts_with("entity:") ? Uuid::parse(text.substr(7)) : Uuid{};
            }
        };

        std::shared_ptr<ListView<std::string>> makeList(const std::string& id, const std::string& empty)
        {
            auto list = std::make_shared<ListView<std::string>>();
            list->setId(id);
            list->setFixedCellSize(22);
            list->setPlaceholder(std::make_shared<Label>(empty));
            return list;
        }

        void replace(ListView<std::string>& list, std::vector<std::string> lines)
        {
            if (list.getItems().asVector() != lines) { list.getItems().setAll(std::move(lines)); }
        }
    }

    EditorWindow::EditorWindow(EditorSession& session, SceneViewport& view, stage::Stage& stage)
        : session_(session), view_(view), stage_(stage), inspector_(session), code_(session), codePane_(code_)
    {
        inspector_.onNewBehaviour = [this] { newBehaviour(); };
        inspector_.onOpenSource = [this](const std::string& path) { openCode(path); };
        codePane_.onSave = [this] { save(); };
        codePane_.onProblem = [this](const std::string& title, const std::string& text) { tell(title, text); };
        codePane_.onCloseModified = [this](CodeFile& file) {
            askToSave("Save the changes to " + file.name + "?",
                      [this, file = &file] { if (const std::string problem = code_.save(*file); problem.empty()) { code_.close(file); } else { tell("The file was not saved.", problem); } },
                      [this, file = &file] { code_.close(file); });
        };
        status_ = std::make_shared<Label>();
        status_->setId("status");
        viewStatus_ = std::make_shared<Label>();
        viewStatus_->setId("view-status");
        viewStatus_->getStyleClass().add("hint");

        auto upper = std::make_shared<SplitPane>(buildTree(), buildView(), inspector_.node());
        upper->setDividerPositions(0.17, 0.75);
        SplitPane::setResizableWithParent(*upper->getItems().get(0), false);
        SplitPane::setResizableWithParent(*upper->getItems().get(2), false);
        sceneSide_ = upper;
        upper_ = std::make_shared<scene::layout::StackPane>(upper);
        auto all = std::make_shared<SplitPane>(upper_, buildPanels());
        all->setOrientation(geometry::Orientation::VERTICAL);
        all->setDividerPositions(0.74);
        SplitPane::setResizableWithParent(*all->getItems().get(1), false);
        workspace_ = all;
        start_ = buildStart();

        auto gap = std::make_shared<scene::layout::Pane>();
        HBox::setHgrow(gap, Priority::ALWAYS);
        auto foot = std::make_shared<HBox>(12, status_, gap, viewStatus_);
        foot->getStyleClass().add("status-bar");

        root_ = std::make_shared<BorderPane>();
        root_->setTop(std::make_shared<VBox>(0, buildMenus(), buildToolbar()));
        root_->setCenter(start_);
        root_->setBottom(foot);
        scene_ = std::make_shared<scene::Scene>(root_);
        scene_->getStylesheets().add(styleSheet());
    }

    EditorWindow::~EditorWindow() = default;

    // --- building ---------------------------------------------------------------------------------

    std::vector<MenuItemPtr> EditorWindow::createItems()
    {
        std::vector<MenuItemPtr> items;
        for (const StudioEntityArchetype& archetype : studioEntityArchetypes())
        {
            items.push_back(menuItem(archetype.name, "create/" + archetype.id, "", [this, id = archetype.id] {
                view_.refresh();
                (void)session_.create(id, {}, view_.placeForNew());
            }));
        }
        return items;
    }

    NodePtr EditorWindow::buildMenus()
    {
        const auto line = [] { return std::make_shared<SeparatorMenuItem>(); };
        auto file = std::make_shared<Menu>("_File");
        file->getItems().addAll(menuItem("_New Project\u2026", "new-project", "Shortcut+Shift+N", [this] { newProject(); }),
                                menuItem("_Open Project\u2026", "open-project", "Shortcut+Shift+O", [this] { openProject(); }), line(),
                                menuItem("New 3D Scene", "new-scene-3d", "Shortcut+N", [this] { whenSaved([this] { session_.newScene("Untitled", SceneCoordinates::YUp); }); }),
                                menuItem("New 2D Scene", "new-scene-2d", "", [this] { whenSaved([this] { session_.newScene("Untitled", SceneCoordinates::YDown); }); }),
                                menuItem("Open _Scene\u2026", "open-scene", "Shortcut+O", [this] { openScene(); }),
                                menuItem("_Save", "save", "Shortcut+S", [this] { save(); }),
                                menuItem("Save Scene _As\u2026", "save-as", "Shortcut+Shift+S", [this] { saveAs(); }), line(),
                                menuItem("_Quit", "quit", "Shortcut+Q", [this] { whenSaved([this] { if (onQuit) { onQuit(); } }); }));
        undoItem_ = menuItem("_Undo", "undo-item", "Shortcut+Z", [this] { undo(); });
        redoItem_ = menuItem("_Redo", "redo-item", "Shortcut+Shift+Z", [this] { redo(); });
        convertItem_ = menuItem("Convert Scene to +Y Up", "convert", "", [this] { (void)session_.convertToYUp(); });
        auto edit = std::make_shared<Menu>("_Edit");
        edit->getItems().addAll(undoItem_, redoItem_, line(), menuItem("_Duplicate", "duplicate", "Shortcut+D", [this] { session_.duplicateSelection(); }),
                                menuItem("De_lete", "delete", "", [this] { session_.deleteSelection(); }), line(),
                                menuItem("_Find in Files\u2026", "find-in-files", "Shortcut+Shift+F", [this] { showCode(true); codePane_.findInFiles(); }), line(), convertItem_);
        auto entity = std::make_shared<Menu>("E_ntity");
        entity->getItems().addAll(createItems());
        auto game = std::make_shared<Menu>("_Game");
        game->getItems().addAll(menuItem("_Play", "play-item", "F5", [this] { playOrResume(); }), menuItem("_Stop", "stop-item", "Shift+F5", [this] { session_.game().stop(); }),
                                menuItem("_Build", "build", "Shortcut+B", [this] { build(); }), line(),
                                menuItem("New C++ _Behaviour\u2026", "new-behaviour-item", "", [this] { newBehaviour(); }));
        auto bar = std::make_shared<MenuBar>(file, edit, entity, game);
        bar->setId("menu");
        return bar;
    }

    NodePtr EditorWindow::buildToolbar()
    {
        auto bar = std::make_shared<HBox>(4);
        bar->getStyleClass().add("toolbar");
        bar->setAlignment(geometry::Pos::CENTER_LEFT);
        const auto gap = [&bar](bool wide) {
            auto space = std::make_shared<scene::layout::Pane>();
            if (wide) { HBox::setHgrow(space, Priority::ALWAYS); } else { space->setMinWidth(14); }
            bar->getChildren().add(space);
        };
        undo_ = toolButton("\u21b6", "undo", "Undo (Ctrl+Z)", [this] { undo(); });
        redo_ = toolButton("\u21b7", "redo", "Redo (Ctrl+Shift+Z)", [this] { redo(); });
        bar->getChildren().addAll(toolButton("Save", "save-button", "Save the scene and the code (Ctrl+S)", [this] { save(); }), undo_, redo_);
        gap(false);
        for (const auto& [mode, text, id] : {std::tuple{ViewMode::TwoD, "2D", "mode-2d"}, std::tuple{ViewMode::ThreeD, "3D", "mode-3d"}, std::tuple{ViewMode::Game, "Game", "mode-game"}})
        {
            modes_.emplace_back(mode, toolButton<ToggleButton>(text, id, mode == ViewMode::Game ? "What the game's camera shows" : "The scene, with a camera of the editor's own", [this, mode] { showCode(false); view_.setMode(mode); }));
            bar->getChildren().add(modes_.back().second);
        }
        codeMode_ = toolButton<ToggleButton>("Code", "mode-code", "The game's C++ source files", [this] { showCode(true); });
        bar->getChildren().add(codeMode_);
        gap(false);
        for (const auto& [tool, text, id, tip] : {std::tuple{Tool::Select, "Select", "tool-select", "Select (Q)"}, std::tuple{Tool::Move, "Move", "tool-move", "Move (W)"},
                                                  std::tuple{Tool::Rotate, "Rotate", "tool-rotate", "Rotate (E)"}, std::tuple{Tool::Scale, "Scale", "tool-scale", "Scale (R)"}})
        {
            tools_.emplace_back(tool, toolButton<ToggleButton>(text, id, tip, [this, tool] { view_.setTool(tool); }));
            bar->getChildren().add(tools_.back().second);
        }
        snap_ = toolButton<ToggleButton>("Snap", "snap", "Move and turn in steps; Ctrl does the opposite while dragging", [this] { view_.snapping = !view_.snapping; });
        bar->getChildren().add(snap_);
        gap(true);
        play_ = toolButton("\u25b6 Play", "play", "Build and run the game (F5)", [this] { playOrResume(); });
        pause_ = toolButton("Pause", "pause", "Pause the running game", [this] { (void)session_.game().setPaused(session_.game().state() == GameWorkflow::State::Playing); });
        step_ = toolButton("Step", "step", "Run one frame of the paused game", [this] { (void)session_.game().stepFrame(); });
        stop_ = toolButton("\u25a0 Stop", "stop", "End the game, or the build", [this] { session_.game().stop(); });
        bar->getChildren().addAll(play_, pause_, step_, stop_);
        return bar;
    }

    NodePtr EditorWindow::buildTree()
    {
        tree_ = std::make_shared<TreeView<EntityRow>>(std::make_shared<TreeItem<EntityRow>>(EntityRow{}));
        tree_->setId("scene-tree");
        tree_->setShowRoot(false);
        tree_->getRoot()->setExpanded(true);
        tree_->setFixedCellSize(24);
        tree_->getSelectionModel()->setSelectionMode(SelectionMode::MULTIPLE);
        tree_->setCellFactory([this](TreeView<EntityRow>&) {
            return std::make_shared<EntityCell>([this](const Uuid& entity, const Uuid& parent) { return session_.reparent(entity, parent); });
        });
        tree_->setOnEditCommit([this](TreeView<EntityRow>::EditEvent& event) { (void)session_.rename(event.getTreeItem()->getValue().id, event.getNewValue().name); });
        subscriptions_.emplace_back(tree_->getSelectionModel()->getSelectedIndices().subscribe([this] {
            if (syncing_) { return; }
            std::vector<Uuid> chosen;
            for (const int row : tree_->getSelectionModel()->getSelectedIndices().asVector())
            {
                if (const TreeItemPtr item = tree_->getTreeItem(row)) { chosen.push_back(item->getValue().id); }
            }
            session_.setSelection(std::move(chosen));
        }));
        tree_->setOnKeyPressed([this](KeyEvent& event) {
            if (event.getCode() == KeyCode::DELETE) { session_.deleteSelection(); event.consume(); }
            else if (event.getCode() == KeyCode::F2) { renameInTree(); event.consume(); }
        });
        auto menu = std::make_shared<ContextMenu>(menuItem("Create Child", "create-child", "", [this] {
                                                      const Uuid parent = session_.studio().getPrimarySelection();
                                                      (void)session_.create("empty", parent, StudioVector3{});
                                                  }),
                                                  menuItem("Rename", "rename", "", [this] { renameInTree(); }),
                                                  menuItem("Duplicate", "duplicate-entity", "", [this] { session_.duplicateSelection(); }),
                                                  menuItem("Make Root", "make-root", "", [this] { (void)session_.reparent(session_.studio().getPrimarySelection(), {}); }),
                                                  std::make_shared<SeparatorMenuItem>(), menuItem("Delete", "delete-entity", "", [this] { session_.deleteSelection(); }));
        tree_->setContextMenu(menu);

        auto title = std::make_shared<Label>("Scene");
        title->getStyleClass().add("panel-title");
        title->setMaxWidth(1e6);
        HBox::setHgrow(title, Priority::ALWAYS);
        auto add = std::make_shared<MenuButton>("+");
        add->setId("create");
        add->setTooltip(std::make_shared<Tooltip>("Create an entity"));
        add->getItems().addAll(createItems());
        auto head = std::make_shared<HBox>(4, title, add);
        head->setAlignment(geometry::Pos::CENTER_LEFT);
        head->getStyleClass().add("panel-head");
        auto panel = std::make_shared<BorderPane>();
        panel->getStyleClass().add("panel");
        panel->setTop(head);
        panel->setCenter(tree_);
        return panel;
    }

    NodePtr EditorWindow::buildView()
    {
        area_ = std::make_shared<scene::layout::Pane>();
        area_->setId("view");
        area_->setMinSize(80, 60);
        area_->setFocusTraversable(true);
        const auto at = [](const scene::input::PointerEvent& event) { return StudioVector2{static_cast<float>(event.getX()), static_cast<float>(event.getY())}; };
        area_->setOnMousePressed([this, at](MouseEvent& event) {
            area_->requestFocus();
            if (const auto button = buttonOf(event.getButton())) { view_.press(*button, at(event), modifiersOf(event)); }
            event.consume();
        });
        area_->setOnMouseDragged([this, at](MouseEvent& event) { view_.drag(at(event), modifiersOf(event)); event.consume(); });
        area_->setOnMouseReleased([this, at](MouseEvent& event) {
            if (const auto button = buttonOf(event.getButton())) { view_.release(*button, at(event), modifiersOf(event)); }
            flying_.clear();
            event.consume();
        });
        area_->setOnMouseMoved([this, at](MouseEvent& event) { view_.hover(at(event)); });
        area_->setOnScroll([this, at](scene::input::ScrollEvent& event) {
            view_.wheel(at(event), static_cast<float>(event.getDeltaY() / event.getMultiplierY()));
            event.consume();
        });
        area_->setOnKeyPressed([this](KeyEvent& event) {
            if (event.isControlDown() || event.isAltDown() || event.isMetaDown()) { return; }
            const std::string name = event.getText();
            const char key = name.size() == 1 ? name.front() : '\0';
            if (view_.isDragging() && std::string_view{"WASDQE"}.find(key) != std::string_view::npos && key != '\0') { flying_.insert(key); event.consume(); return; }
            const bool known = [&] {
                switch (key)
                {
                    case 'Q': view_.setTool(Tool::Select); return true;
                    case 'W': view_.setTool(Tool::Move); return true;
                    case 'E': view_.setTool(Tool::Rotate); return true;
                    case 'R': view_.setTool(Tool::Scale); return true;
                    case 'F': view_.focus(); return true;
                    default: break;
                }
                if (event.getCode() == KeyCode::DELETE) { session_.deleteSelection(); return true; }
                if (event.getCode() == KeyCode::ESCAPE) { if (!view_.cancelDrag()) { session_.select({}); } return true; }
                return false;
            }();
            if (known) { event.consume(); }
        });
        area_->setOnKeyReleased([this](KeyEvent& event) {
            const std::string name = event.getText();
            if (name.size() == 1) { flying_.erase(name.front()); }
        });
        // A picture larger than its part of the window would be drawn over the rest; this one is not.
        return area_;
    }

    NodePtr EditorWindow::buildPanels()
    {
        assets_ = makeList("assets", "The project has no assets.");
        console_ = makeList("console", "Nothing has been said.");
        problems_ = makeList("problems", "No problems.");
        buildLog_ = makeList("build-log", "The game has not been built.");
        const auto tab = [](const char* name, const NodePtr& content) {
            auto made = std::make_shared<Tab>(name, content);
            made->setClosable(false);
            return made;
        };
        problemsTab_ = tab("Problems", problems_);
        panels_ = std::make_shared<TabPane>(tab("Assets", assets_), tab("Console", console_), tab("Build", buildLog_), problemsTab_);
        panels_->setId("panels");
        panels_->setTabClosingPolicy(TabPane::TabClosingPolicy::UNAVAILABLE);
        problems_->setOnMouseClicked([this](MouseEvent&) { openProblem(problems_->getSelectionModel()->getSelectedIndex()); });
        assets_->setOnMouseClicked([this](MouseEvent& event) {
            if (event.getClickCount() != 2) { return; }
            const std::string path = assets_->getSelectionModel()->getSelectedItem();
            if (path.ends_with(".cnascene"))
            {
                whenSaved([this, path] { (void)session_.openScene(session_.studio().getAssets().resolvePath(path)); });
            }
        });
        return panels_;
    }

    NodePtr EditorWindow::buildStart()
    {
        auto title = std::make_shared<Label>("CNA Studio");
        title->getStyleClass().add("start-title");
        auto text = std::make_shared<Label>("Create a game, or open one you have.");
        auto fresh = std::make_shared<Button>("New Project\u2026");
        fresh->setId("start-new");
        fresh->setDefaultButton(true);
        fresh->setOnAction([this](event::ActionEvent&) { newProject(); });
        auto open = std::make_shared<Button>("Open Project\u2026");
        open->setId("start-open");
        open->setOnAction([this](event::ActionEvent&) { openProject(); });
        auto buttons = std::make_shared<HBox>(10, fresh, open);
        buttons->setAlignment(geometry::Pos::CENTER);
        auto box = std::make_shared<VBox>(16, title, text, buttons);
        box->setAlignment(geometry::Pos::CENTER);
        box->getStyleClass().add("panel");
        return box;
    }

    geometry::Bounds EditorWindow::viewArea() const
    {
        if (root_->getCenter() != workspace_ || coding_) { return {}; }
        return area_->localToScene(area_->getLayoutBounds());
    }

    void EditorWindow::setViewStatus(const std::string& text)
    {
        if (viewStatus_->getText() != text) { viewStatus_->setText(text); }
    }

    // --- showing ----------------------------------------------------------------------------------

    void EditorWindow::renameInTree()
    {
        const auto found = items_.find(session_.studio().getPrimarySelection());
        if (found == items_.end()) { return; }
        tree_->setEditable(true);
        tree_->edit(found->second);
    }

    void EditorWindow::update(float seconds)
    {
        // Only while a name is being typed: a press on a row would begin an edit, not a drag.
        if (tree_->isEditable() && tree_->getEditingItem() == nullptr) { tree_->setEditable(false); }
        for (const std::function<void()>& action : std::exchange(later_, {})) { action(); }
        view_.fly(seconds, flying_, false);
        code_.poll();
        if (coding_) { codePane_.update(); }
        const NodePtr wanted = session_.studio().hasProject() || !session_.studio().getScenePath().empty() ? workspace_ : start_;
        if (root_->getCenter() != wanted) { root_->setCenter(wanted); }

        if (seen_ != session_.revision())
        {
            seen_ = session_.revision();
            refreshTree();
            refreshSelection();
            refreshAssets();
            inspector_.refresh();
        }
        refreshToolbar();
        refreshConsole();
        if (seenGame_ != session_.game().state() || session_.game().state() == GameWorkflow::State::Building)
        {
            seenGame_ = session_.game().state();
            refreshProblems();
        }
        if (const std::string title = session_.title(); title != seenTitle_) { seenTitle_ = title; stage_.setTitle(title); }
    }

    void EditorWindow::refreshTree()
    {
        const SceneDocument& scene = session_.scene();
        syncing_ = true;
        if (seenScene_ != session_.sceneRevision())
        {
            seenScene_ = session_.sceneRevision();
            items_.clear();
            tree_->getRoot()->getChildren().clear();
        }
        std::erase_if(items_, [&](const auto& entry) { return scene.findEntity(entry.first) == nullptr; });
        const auto fill = [&](const TreeItemPtr& parent, const std::vector<Uuid>& ids, const auto& self) -> void {
            std::vector<TreeItemPtr> children;
            for (const Uuid& id : ids)
            {
                const StudioEntity* entity = scene.findEntity(id);
                const EntityRow row{id, entity->getName(), entity->isEnabled()};
                TreeItemPtr& item = items_[id];
                if (item == nullptr) { item = std::make_shared<TreeItem<EntityRow>>(row); item->setExpanded(true); }
                else if (!(item->getValue() == row)) { item->setValue(row); }
                children.push_back(item);
            }
            if (parent->getChildren().asVector() != children)
            {
                // An item is in one place only, so it leaves its old parent before it joins another.
                for (const TreeItemPtr& child : children)
                {
                    if (const TreeItemPtr old = child->getParent(); old != nullptr && old != parent) { old->getChildren().remove(child); }
                }
                parent->getChildren().setAll(children);
            }
            for (const TreeItemPtr& child : children) { self(child, scene.getChildren(child->getValue().id), self); }
        };
        fill(tree_->getRoot(), scene.getRootEntities(), fill);
        syncing_ = false;
    }

    void EditorWindow::refreshSelection()
    {
        const std::vector<Uuid>& wanted = session_.studio().getSelection();
        auto& model = *tree_->getSelectionModel();
        std::vector<Uuid> shown;
        for (const int row : model.getSelectedIndices().asVector())
        {
            if (const TreeItemPtr item = tree_->getTreeItem(row)) { shown.push_back(item->getValue().id); }
        }
        std::vector<Uuid> a = wanted, b = shown;
        std::sort(a.begin(), a.end());
        std::sort(b.begin(), b.end());
        if (a == b) { return; }
        syncing_ = true;
        model.clearSelection();
        for (const Uuid& id : wanted)
        {
            const auto found = items_.find(id);
            if (found == items_.end()) { continue; }
            for (TreeItemPtr above = found->second->getParent(); above != nullptr; above = above->getParent()) { above->setExpanded(true); }
            const int row = tree_->getRow(found->second);
            if (row < 0) { continue; }
            model.select(row);
            if (id == wanted.back()) { tree_->scrollTo(row); }
        }
        syncing_ = false;
    }

    void EditorWindow::refreshToolbar()
    {
        const CommandHistory& history = session_.studio().getHistory();
        using State = GameWorkflow::State;
        const State state = session_.game().state();
        const CodeFile* file = code_.active();
        const bool canUndo = coding_ ? file != nullptr && file->text.canUndo() : history.canUndo();
        const bool canRedo = coding_ ? file != nullptr && file->text.canRedo() : history.canRedo();
        undo_->setDisable(!canUndo);
        redo_->setDisable(!canRedo);
        undoItem_->setDisable(!canUndo);
        redoItem_->setDisable(!canRedo);
        undoItem_->setText(canUndo && !coding_ ? "_Undo " + history.getUndoDescription() : "_Undo");
        redoItem_->setText(canRedo && !coding_ ? "_Redo " + history.getRedoDescription() : "_Redo");
        convertItem_->setDisable(session_.scene().getCoordinates() == SceneCoordinates::YUp);
        for (const auto& [mode, button] : modes_) { button->setSelected(!coding_ && view_.mode() == mode); }
        codeMode_->setSelected(coding_);
        for (const auto& [tool, button] : tools_) { button->setSelected(view_.tool() == tool); button->setDisable(coding_); }
        snap_->setDisable(coding_);
        snap_->setSelected(view_.snapping);
        play_->setDisable(!session_.game().isAvailable() || state == State::Building || state == State::Playing);
        pause_->setDisable(state != State::Playing && state != State::Paused);
        pause_->setText(state == State::Paused ? "Resume" : "Pause");
        step_->setDisable(state != State::Paused);
        stop_->setDisable(state == State::Idle);
    }

    void EditorWindow::refreshAssets()
    {
        std::vector<std::string> paths;
        for (const auto& [path, id] : session_.studio().getAssets().getPathIndex())
        {
            if (!std::filesystem::path{path}.filename().string().starts_with(".")) { paths.push_back(path); }
        }
        replace(*assets_, std::move(paths));
    }

    void EditorWindow::refreshConsole()
    {
        const StudioLog& log = session_.log();
        if (seenLog_ == log.revision()) { return; }
        seenLog_ = log.revision();
        std::vector<std::string> lines;
        for (const StudioLogEntry& entry : log.entries()) { lines.push_back(StudioLog::toTextLine(entry)); }
        const bool any = !lines.empty();
        if (any)
        {
            const StudioLogEntry& last = log.entries().back();
            status_->setText(last.message);
            status_->pseudoClassStateChanged(css::PseudoClass::getPseudoClass("problem"), last.severity == LogSeverity::Error);
        }
        replace(*console_, std::move(lines));
        if (any) { console_->scrollTo(static_cast<int>(log.entries().size()) - 1); }
    }

    void EditorWindow::refreshProblems()
    {
        const BuildDiagnostics& found = session_.game().diagnostics();
        std::vector<std::string> lines;
        for (const BuildDiagnostic& entry : found.entries) { lines.push_back(entry.toRowText()); }
        const std::string title = lines.empty() ? "Problems" : "Problems (" + std::to_string(lines.size()) + ")";
        if (problemsTab_->getText() != title) { problemsTab_->setText(title); }
        replace(*problems_, std::move(lines));
        const std::vector<std::string> log = session_.game().buildProcess().readLogTail(400);
        const std::size_t before = static_cast<std::size_t>(buildLog_->getItems().size());
        replace(*buildLog_, log);
        if (!log.empty() && log.size() != before) { buildLog_->scrollTo(static_cast<int>(log.size()) - 1); }
        // A failed build shows itself; nothing else takes the panel the user is looking at.
        if (session_.game().state() == GameWorkflow::State::Idle && session_.game().lastBuildSucceeded() == false && found.errorCount() > 0)
        {
            panels_->getSelectionModel()->select(3);
        }
    }

    // --- doing ------------------------------------------------------------------------------------

    void EditorWindow::tell(const std::string& title, const std::string& text)
    {
        auto alert = std::make_shared<Alert>(Alert::AlertType::ERROR, text);
        alert->setHeaderText(title);
        alert->initOwner(&stage_);
        dialog_ = alert;
        alert->show();
    }

    void EditorWindow::whenSaved(std::function<void()> go)
    {
        if (!session_.isModified() && !code_.isModified()) { go(); return; }
        std::string what = session_.isModified() ? session_.scene().getName() : std::string{};
        for (const auto& file : code_.files()) { if (file->text.isModified()) { what += (what.empty() ? "" : ", ") + file->name; } }
        askToSave("Save the changes to " + what + "?", [this, go] { save(go); }, [this, go] {
            // What was discarded must not come back with the next question.
            while (true)
            {
                const auto& files = code_.files();
                const auto changed = std::find_if(files.begin(), files.end(), [](const auto& file) { return file->text.isModified(); });
                if (changed == files.end()) { break; }
                code_.close(changed->get());
            }
            go();
        });
    }

    void EditorWindow::askToSave(const std::string& question, std::function<void()> save, std::function<void()> discard)
    {
        static const ButtonType kSave{"Save", ButtonBar::ButtonData::YES};
        static const ButtonType kDiscard{"Discard", ButtonBar::ButtonData::NO};
        auto alert = std::make_shared<Alert>(Alert::AlertType::CONFIRMATION, "Changes that are not saved are lost.", std::vector{kSave, kDiscard, ButtonType::CANCEL});
        alert->setHeaderText(question);
        alert->initOwner(&stage_);
        alert->setOnHidden([this, save = std::move(save), discard = std::move(discard), raw = alert.get()](DialogEvent&) {
            const std::optional<ButtonType> answer = raw->getResult();
            if (answer == kSave) { later(save); }
            else if (answer == kDiscard) { later(discard); }
        });
        dialog_ = alert;
        alert->show();
    }

    // --- code -------------------------------------------------------------------------------------

    void EditorWindow::showCode(bool code)
    {
        if (coding_ == code) { return; }
        coding_ = code;
        upper_->getChildren().setAll(code ? codePane_.node() : sceneSide_);
        setViewStatus({});
        if (code && code_.active() == nullptr)
        {
            // The first source file, so that the mode does not begin empty.
            const std::vector<std::string> files = code_.projectFiles();
            if (!files.empty() && files.front().starts_with("Source/")) { (void)codePane_.open(files.front()); }
        }
        if (code) { codePane_.view().requestFocus(); }
    }

    void EditorWindow::openCode(const std::string& path, const std::optional<TextPosition>& at)
    {
        if (codePane_.open(path, at)) { showCode(true); codePane_.view().requestFocus(); }
    }

    bool EditorWindow::saveCode()
    {
        const std::string problem = code_.saveAll();
        if (!problem.empty()) { tell("The code was not saved.", problem); }
        return problem.empty();
    }

    void EditorWindow::undo()
    {
        if (!coding_) { (void)session_.undo(); }
        else if (CodeFile* file = code_.active(); file != nullptr && file->cursor.undo()) { codePane_.view().reveal(); }
    }

    void EditorWindow::redo()
    {
        if (!coding_) { (void)session_.redo(); }
        else if (CodeFile* file = code_.active(); file != nullptr && file->cursor.redo()) { codePane_.view().reveal(); }
    }

    void EditorWindow::build() { if (saveCode()) { (void)session_.game().build(); } }

    void EditorWindow::openProblem(int row)
    {
        const std::vector<BuildDiagnostic>& entries = session_.game().diagnostics().entries;
        if (row < 0 || static_cast<std::size_t>(row) >= entries.size()) { return; }
        const BuildDiagnostic& entry = entries[static_cast<std::size_t>(row)];
        if (entry.file.empty()) { return; }
        openCode(entry.file, TextPosition{static_cast<std::size_t>(std::max(entry.line, 1) - 1), static_cast<std::size_t>(std::max(entry.column, 1) - 1)});
    }

    // --- files ------------------------------------------------------------------------------------

    void EditorWindow::save(std::function<void()> then)
    {
        if (!saveCode()) { return; }
        // While code is written, a scene that has not changed is left alone, one without a file above all.
        if (coding_ && !session_.isModified()) { if (then) { then(); } return; }
        if (session_.studio().getScenePath().empty()) { saveAs(std::move(then)); return; }
        if (session_.save()) { if (then) { then(); } }
        else { tell("The scene was not saved.", session_.log().entries().empty() ? std::string{} : session_.log().entries().back().message); }
    }

    void EditorWindow::saveAs(std::function<void()> then)
    {
        chooser_.setTitle("Save scene");
        chooser_.getExtensionFilters().setAll(stage::FileChooser::ExtensionFilter("Scenes", "*.cnascene"));
        const Project& project = session_.studio().getProject();
        if (session_.studio().hasProject()) { chooser_.setInitialDirectory(std::filesystem::path{project.getRootPath()} / "Scenes"); }
        chooser_.setInitialFileName(session_.scene().getName() + ".cnascene");
        chooser_.showSaveDialog(&stage_, [this, then = std::move(then)](std::optional<std::filesystem::path> path) {
            if (!path) { return; }
            if (path->extension() != ".cnascene") { *path += ".cnascene"; }
            session_.studio().getScene().setName(path->stem().string());
            if (session_.save(path->string())) { if (then) { later(then); } }
            else { tell("The scene was not saved.", session_.log().entries().empty() ? std::string{} : session_.log().entries().back().message); }
        });
    }

    void EditorWindow::openScene()
    {
        whenSaved([this] {
            chooser_.setTitle("Open scene");
            chooser_.getExtensionFilters().setAll(stage::FileChooser::ExtensionFilter("Scenes", "*.cnascene"));
            if (session_.studio().hasProject()) { chooser_.setInitialDirectory(std::filesystem::path{session_.studio().getProject().getRootPath()}); }
            chooser_.showOpenDialog(&stage_, [this](std::optional<std::filesystem::path> path) {
                if (path && !session_.openScene(path->string())) { tell("The scene was not opened.", session_.log().entries().back().message); }
            });
        });
    }

    void EditorWindow::openProject()
    {
        whenSaved([this] {
            chooser_.setTitle("Open project");
            chooser_.getExtensionFilters().setAll(stage::FileChooser::ExtensionFilter("CNA projects", "*.cnaproject"));
            chooser_.showOpenDialog(&stage_, [this](std::optional<std::filesystem::path> path) {
                if (path && !session_.openProject(path->string())) { tell("The project was not opened.", session_.log().entries().back().message); }
            });
        });
    }

    void EditorWindow::newProject()
    {
        whenSaved([this] {
            StudioTemplateCatalogue catalogue;
            for (const std::string& path : studioTemplateSearchPaths({})) { (void)catalogue.addSearchPath(path); }
            auto templates = std::make_shared<std::vector<StudioProjectTemplate>>(catalogue.all());
            std::stable_sort(templates->begin(), templates->end(), [](const auto& a, const auto& b) { return a.order < b.order; });

            auto name = std::make_shared<TextField>("MyGame");
            name->setId("project-name");
            auto place = std::make_shared<TextField>((std::filesystem::path{std::getenv("HOME") != nullptr ? std::getenv("HOME") : "."} / "CnaProjects").string());
            place->setId("project-place");
            place->setPrefColumnCount(28);
            auto kind = std::make_shared<ComboBox<std::string>>();
            kind->setId("project-template");
            for (const StudioProjectTemplate& entry : *templates) { kind->getItems().add(entry.name); }
            auto about = std::make_shared<Label>();
            about->setWrapText(true);
            about->setPrefWidth(420);
            about->setMinHeight(54);
            about->getStyleClass().add("hint");
            const auto chosen = [templates, raw = kind.get()]() -> const StudioProjectTemplate* {
                for (const StudioProjectTemplate& entry : *templates) { if (entry.name == raw->getValue()) { return &entry; } }
                return nullptr;
            };
            kind->setOnAction([chosen, about](event::ActionEvent&) { if (const auto* entry = chosen()) { about->setText(entry->description); } });
            for (const StudioProjectTemplate& entry : *templates) { if (entry.id == "game-3d") { kind->setValue(entry.name); } }

            auto grid = std::make_shared<scene::layout::GridPane>();
            grid->setHgap(8);
            grid->setVgap(8);
            grid->addRow(0, std::make_shared<Label>("Name"), name);
            grid->addRow(1, std::make_shared<Label>("Folder"), place);
            grid->addRow(2, std::make_shared<Label>("Template"), kind);
            grid->add(about, 0, 3, 2, 1);

            const ButtonType create{"Create", ButtonBar::ButtonData::OK_DONE};
            auto dialog = std::make_shared<Dialog<ButtonType>>();
            dialog->setTitle("New project");
            dialog->getDialogPane()->setContent(grid);
            dialog->getDialogPane()->getButtonTypes().setAll(create, ButtonType::CANCEL);
            dialog->initOwner(&stage_);
            dialog->setOnHidden([this, create, chosen, name, place, raw = dialog.get()](DialogEvent&) {
                const StudioProjectTemplate* entry = chosen();
                if (raw->getResult() != create || entry == nullptr) { return; }
                const std::string directory = (std::filesystem::path{place->getText()} / name->getText()).string();
                later([this, name = name->getText(), directory, id = entry->id] {
                    if (const std::string problem = session_.createProject(name, directory, id); !problem.empty()) { tell("The project was not created.", problem); }
                });
            });
            dialog_ = dialog;
            dialog->show();
        });
    }

    void EditorWindow::newBehaviour()
    {
        if (!session_.game().isAvailable()) { tell("This project cannot have behaviours.", "Only projects made for the CNA gameplay runtime have them."); return; }
        const Uuid entity = session_.studio().getPrimarySelection();
        auto dialog = std::make_shared<TextInputDialog>("NewBehaviour");
        dialog->setTitle("New C++ behaviour");
        dialog->setHeaderText(entity.isValid() ? "A class for " + session_.scene().findEntity(entity)->getName() : "A class for the game");
        dialog->setContentText("Class name:");
        dialog->getEditor()->setId("behaviour-name");
        dialog->initOwner(&stage_);
        dialog->setOnHidden([this, entity, raw = dialog.get()](DialogEvent&) {
            const std::optional<std::string> name = raw->getResult();
            if (!name) { return; }
            later([this, name = *name, entity] {
                const StudioNewBehaviourResult made = session_.createBehaviour(name, entity);
                if (!made.succeeded()) { tell("The behaviour was not created.", made.problem); return; }
                // The header first, so that the source file is the one shown.
                for (const std::string& file : made.writtenFiles) { openCode(file); }
            });
        });
        dialog_ = dialog;
        dialog->show();
    }

    void EditorWindow::playOrResume()
    {
        if (session_.game().state() == GameWorkflow::State::Paused) { (void)session_.game().setPaused(false); return; }
        if (!saveCode()) { return; }
        if (session_.game().play()) { panels_->getSelectionModel()->select(2); }
        else { panels_->getSelectionModel()->select(1); }
    }
}
