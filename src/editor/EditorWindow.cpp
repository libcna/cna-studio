// SPDX-License-Identifier: MS-PL
#include "EditorWindow.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <thread>
#include <unordered_set>

#include <CNAUI/scene/control/CheckBox.hpp>
#include <CNAUI/scene/control/CheckMenuItem.hpp>
#include <CNAUI/scene/control/ComboBox.hpp>
#include <CNAUI/scene/control/ContextMenu.hpp>
#include <CNAUI/scene/control/MenuBar.hpp>
#include <CNAUI/scene/control/MenuButton.hpp>
#include <CNAUI/scene/control/TextArea.hpp>
#include <CNAUI/scene/control/TextField.hpp>
#include <CNAUI/scene/control/TextInputDialog.hpp>
#include <CNAUI/scene/control/ToggleGroup.hpp>
#include <CNAUI/scene/control/Tooltip.hpp>
#include <CNAUI/scene/control/cell/TextFieldTreeCell.hpp>
#include <CNAUI/scene/image/ImageView.hpp>
#include <CNAUI/scene/input/Clipboard.hpp>
#include <CNAUI/scene/layout/GridPane.hpp>
#include <CNAUI/scene/layout/HBox.hpp>
#include <CNAUI/stage/DirectoryChooser.hpp>

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Core/UserPaths.hpp"
#include "CNA/Studio/Project/LanguageAdapter.hpp"
#include "CNA/Studio/Project/ProjectTemplate.hpp"
#include "CNA/Studio/Project/RendererCatalog.hpp"
#include "CNA/Studio/Scene/EntityArchetypes.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/Scene/SceneLock.hpp"
#include "Style.hpp"
#include "Widgets.hpp"
#include "WindowEvents.hpp"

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
            EntityCell(std::function<bool(const Uuid&, const Uuid&)> move, std::function<bool(const scene::input::DragEvent&, const Uuid&)> dropAsset)
                : TextFieldTreeCell(util::StringConverter<EntityRow>::of([](const EntityRow& row) { return row.name; },
                                                                         [](const std::string& text) { return EntityRow{{}, text}; }))
            {
                using namespace scene::input;
                setOnDragDetected([this](MouseEvent& event) {
                    if (isEmpty() || isEditing()) { return; }
                    startDragAndDrop(TransferMode::MOVE).setContent(ClipboardContent().putString("entity:" + getItem().id.toString()));
                    event.consume();
                });
                setOnDragOver([this](DragEvent& event) {
                    if (draggedThing(event, "entity").isValid() || draggedThing(event, "asset").isValid())
                    {
                        event.acceptTransferModes(TransferMode::MOVE, TransferMode::COPY); pseudoClassStateChanged(css::PseudoClass::getPseudoClass("drop"), true);
                    }
                    event.consume();
                });
                setOnDragExited([this](DragEvent&) { pseudoClassStateChanged(css::PseudoClass::getPseudoClass("drop"), false); });
                setOnDragDropped([this, move = std::move(move), dropAsset = std::move(dropAsset)](DragEvent& event) {
                    // Onto the empty space below the rows makes it a root.
                    const Uuid onto = isEmpty() ? Uuid{} : getItem().id;
                    const Uuid entity = draggedThing(event, "entity");
                    event.setDropCompleted(entity.isValid() ? move(entity, onto) : dropAsset(event, onto));
                    event.consume();
                });
            }

        protected:
            void updateItem(const EntityRow& row, bool empty) override
            {
                TextFieldTreeCell::updateItem(row, empty);
                pseudoClassStateChanged(css::PseudoClass::getPseudoClass("off"), !empty && !row.enabled);
                if (isEditing()) { return; }
                setContentDisplay(ContentDisplay::RIGHT);
                setGraphic(!empty && row.locked ? lock_ : nullptr);
            }

        private:
            std::shared_ptr<Label> lock_ = styled(std::make_shared<Label>("locked"), "hint");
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
        : session_(session), view_(view), stage_(stage), inspector_(session), code_(session), codePane_(code_), debugPane_(session, code_), profilerPane_(session), assetPane_(session), dock_((std::filesystem::path{getStudioConfigDirectory()} / "editor-layout.json").string())
    {
        inspector_.onNewBehaviour = [this] { newBehaviour(); };
        inspector_.brush = [this] { return view_.tile; };
        inspector_.onTile = [this](std::int64_t tile) {
            view_.tile = tile;
            if (view_.mode() != ViewMode::TwoD) { showCode(false); view_.setMode(ViewMode::TwoD); }
            if (view_.canPaint()) { view_.setTool(Tool::Tiles); }
        };
        inspector_.onOpenSource = [this](const std::string& path) { openCode(path); };
        code_.breakpointFile = (std::filesystem::path{getStudioConfigDirectory()} / "breakpoints.json").string();
        debugPane_.onShow = [this](const std::string& path, const TextPosition& at) { openCode(path, at); };
        profilerPane_.onOpen = [this](const std::string& type) { if (const std::string source = inspector_.sourceOf(type); !source.empty()) { openCode(source); } };
        debugPane_.onHalted = [this] {
            if (onRaise) { onRaise(); }
            showCode(true);
            if (!dock_.isShown("debugger")) { dock_.setShown("debugger", true); }
            dock_.select("debugger");
        };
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

        buildPanels();
        workspace_ = dock_.node();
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
        // A shortcut that is held does its work once, or a held Ctrl+D would fill the scene. Undo and steps go on.
        (void)scene_->addEventFilter(KeyEvent::KEY_PRESSED, [this](KeyEvent& event) {
            const std::pair now{event.getCode(), WindowEvents::keyPresses()};
            if (std::exchange(pressed_, now) != now) { return; }
            static const std::set<std::string> kRepeat{"undo-item", "redo-item", "debug-over-item", "debug-into-item"};
            if (std::ranges::any_of(commands_, [&](const Command& command) { return !kRepeat.contains(command.id) && command.item->getAccelerator().match(event); })) { event.consume(); }
        });
        applyTheme();
    }

    EditorWindow::~EditorWindow() = default;

    // --- building ---------------------------------------------------------------------------------

    std::vector<MenuItemPtr> EditorWindow::createItems()
    {
        std::vector<MenuItemPtr> items;
        auto interface_ = std::make_shared<Menu>("Interface");
        interface_->setId("create-interface");
        for (const StudioEntityArchetype& archetype : studioEntityArchetypes())
        {
            const auto add = [&](MenuItemPtr item) { if (archetype.id.starts_with("ui.")) { interface_->getItems().add(std::move(item)); } else { items.push_back(std::move(item)); } };
            add(menuItem(archetype.name, "create/" + archetype.id, "", [this, id = archetype.id] {
                view_.refresh();
                (void)session_.create(id, {}, view_.placeForNew());
            }));
        }
        items.push_back(interface_);
        return items;
    }

    NodePtr EditorWindow::buildMenus()
    {
        const auto line = [] { return std::make_shared<SeparatorMenuItem>(); };
        recentMenu_ = std::make_shared<Menu>("Open _Recent");
        recentMenu_->setId("open-recent");
        auto file = std::make_shared<Menu>("_File");
        file->getItems().addAll(menuItem("_New Project\u2026", "new-project", "Shortcut+Shift+N", [this] { newProject(); }),
                                menuItem("_Open Project\u2026", "open-project", "Shortcut+Shift+O", [this] { openProject(); }), recentMenu_, line(),
                                menuItem("New 3D Scene", "new-scene-3d", "Shortcut+N", [this] { whenSaved([this] { session_.newScene("Untitled", SceneCoordinates::YUp); }); }),
                                menuItem("New 2D Scene", "new-scene-2d", "", [this] { whenSaved([this] { session_.newScene("Untitled", SceneCoordinates::YDown); }); }),
                                menuItem("Open _Scene\u2026", "open-scene", "Shortcut+O", [this] { openScene(); }),
                                menuItem("_Save", "save", "Shortcut+S", [this] { save(); }),
                                menuItem("Save Scene _As\u2026", "save-as", "Shortcut+Shift+S", [this] { saveAs(); }),
                                menuItem("Save _Picture", "save-picture", "F12", [this] { savePicture(); }), line(),
                                menuItem("_Quit", "quit", "Shortcut+Q", [this] { close(); }));
        undoItem_ = menuItem("_Undo", "undo-item", "Shortcut+Z", [this] { undo(); });
        redoItem_ = menuItem("_Redo", "redo-item", "Shortcut+Shift+Z", [this] { redo(); });
        convertItem_ = menuItem("Convert Scene to +Y Up", "convert", "", [this] { (void)session_.convertToYUp(); });
        auto edit = std::make_shared<Menu>("_Edit");
        edit->getItems().addAll(undoItem_, redoItem_, line(), menuItem("_Duplicate", "duplicate", "Shortcut+D", [this] { session_.duplicateSelection(); }),
                                menuItem("De_lete", "delete", "", [this] { session_.deleteSelection(); }),
                                menuItem("S_how or Hide", "shown", "Shortcut+H", [this] { if (!coding_) { toggleShown(); } }),
                                menuItem("Loc_k or Unlock", "locked", "Shortcut+L", [this] { if (!coding_) { toggleLocked(); } }), line(),
                                menuItem("_Find in Files\u2026", "find-in-files", "Shortcut+Shift+F", [this] { showCode(true); codePane_.findInFiles(); }), menuItem("Open in _External Editor", "external-editor", "Shortcut+Shift+E", [this] { openExternally(); }), line(), convertItem_, line(),
                                menuItem("_Shortcuts\u2026", "shortcuts", "", [this] { editShortcuts(); }), menuItem("_Preferences\u2026", "preferences", "", [this] { editPreferences(); }));
        auto entity = std::make_shared<Menu>("E_ntity");
        entity->getItems().addAll(createItems());
        groupItem_ = menuItem("_Group", "group", "Shortcut+G", [this] { if (!coding_) { (void)session_.groupSelection(); } });
        ungroupItem_ = menuItem("_Ungroup", "ungroup", "Shortcut+Shift+G", [this] { if (!coding_) { (void)session_.ungroupSelection(); } });
        layerMenu_ = std::make_shared<Menu>("Select _Layer");
        layerMenu_->setId("layer-menu");
        layerMenu_->setOnShowing([this](event::Event&) { fillLayerMenu(); });
        layerMenu_->getItems().add(line());
        entity->getItems().addAll(line(), groupItem_, ungroupItem_, line(), layerMenu_, menuItem("La_yers\u2026", "layers", "", [this] { editLayers(); }));
        adoptItem_ = menuItem("Make It a C++ _Game\u2026", "adopt", "", [this] { adoptGameplay(); });
        auto game = std::make_shared<Menu>("_Game");
        game->getItems().addAll(menuItem("_Play", "play-item", "F5", [this] { playOrResume(); }), menuItem("_Stop", "stop-item", "Shift+F5", [this] { session_.game().stop(); }),
                                menuItem("_Restart", "restart", "Shortcut+Shift+F5", [this] { restart(); }),
                                menuItem("Load the Scene Anew in the Game", "reload-scene", "", [this] { (void)session_.game().reloadScene(); }),
                                menuItem("_Build", "build", "Shortcut+B", [this] { build(); }),
                                menuItem("_Clean Build", "clean-build", "", [this] { if (saveCode()) { dock_.select("build"); (void)session_.game().build(StudioBuildKind::Clean); } }),
                                menuItem("Built _For\u2026", "targets", "", [this] { editTargets(); }),
                                menuItem("Make Finished _Game", "package", "", [this] { makePackage(); }),
                                menuItem("Make _Web Page", "package-web", "", [this] { makePackage(StudioBuildKind::Web); }),
                                menuItem("Make Game for Wi_ndows", "package-windows", "", [this] { makePackage(StudioBuildKind::Windows); }),
                                menuItem("C_ompare Renderers", "compare-renderers", "", [this] { compareRenderers(); }), line(),
                                menuItem("New C++ _Behaviour\u2026", "new-behaviour-item", "", [this] { newBehaviour(); }), adoptItem_);
        DebugAdapter& debugger = session_.game().debugger();
        debugItem_ = menuItem("_Debug the Game", "debug-item", "Shortcut+F5", [this] { this->debug(); });
        continueItem_ = menuItem("_Continue", "debug-continue-item", "", [&debugger] { debugger.resume(); });
        haltItem_ = menuItem("_Halt", "debug-halt-item", "Shortcut+Shift+B", [&debugger] { debugger.pause(); });
        overItem_ = menuItem("Step _Over", "debug-over-item", "F10", [&debugger] { debugger.stepOver(); });
        intoItem_ = menuItem("Step _Into", "debug-into-item", "F11", [&debugger] { debugger.stepInto(); });
        outItem_ = menuItem("Step O_ut", "debug-out-item", "Shift+F11", [&debugger] { debugger.stepOut(); });
        auto debug = std::make_shared<Menu>("_Debug");
        debug->getItems().addAll(debugItem_, continueItem_, haltItem_, line(), overItem_, intoItem_, outItem_, line(),
                                 menuItem("_Breakpoint in This Line", "breakpoint", "F9", [this] { if (coding_) { code_.toggleBreakpoint(); } }),
                                 menuItem("_Remove All Breakpoints", "no-breakpoints", "", [this] { session_.game().breakpoints().clear(); }));
        viewMenu_ = std::make_shared<Menu>("_View");
        viewMenu_->setId("view-menu");
        // Not when a menu inside it opens, which is told here too: its items are in use then.
        viewMenu_->setOnShowing([this](event::Event& event) { if (event.getTarget() == viewMenu_.get()) { fillViewMenu(); } });
        viewMenu_->getItems().add(line());  // An empty menu does not open; what it shows is made then.
        auto help = std::make_shared<Menu>("_Help");
        help->getItems().add(menuItem("_About and Diagnostics\u2026", "diagnostics", "", [this] { showDiagnostics(); }));
        auto bar = std::make_shared<MenuBar>(file, edit, viewMenu_, entity, game, debug);
        // A plugin's command goes into the menu it names, which is made when there is none.
        std::vector<std::shared_ptr<Menu>> menus{file, edit, entity, game, debug, help};
        for (const PluginMenuCommand& command : session_.studio().getPluginExtensions().getMenuCommands())
        {
            const auto isIt = [&command](const std::shared_ptr<Menu>& menu) { std::string title = menu->getText(); std::erase(title, '_'); return title == command.menu; };
            auto found = std::ranges::find_if(menus, isIt);
            if (found == menus.end())
            {
                auto made = std::make_shared<Menu>(command.menu);
                bar->getMenus().add(made);
                found = menus.insert(menus.end(), made);
            }
            else if (std::ranges::none_of((*found)->getItems().asVector(), [](const MenuItemPtr& item) { return item->getId().starts_with("plugin/"); })) { (*found)->getItems().add(line()); }
            (*found)->getItems().add(menuItem(command.label, "plugin/" + command.ownerId + "/" + command.label, "", [this, command] {
                try { command.invoke(session_.studio()); }
                catch (const std::exception& error) { tell("The plugin's command failed.", error.what()); }
            }));
        }
        bar->getMenus().add(help);
        bar->setId("menu");
        const auto note = [this](const Menu& menu) {
            for (const MenuItemPtr& item : menu.getItems().asVector())
            {
                // What is in a menu inside another one depends on the project.
                if (std::dynamic_pointer_cast<Menu>(item) != nullptr) { continue; }
                if (item->getId().empty()) { continue; }
                std::string name = item->getText();
                std::erase(name, '_');
                commands_.push_back({item->getId(), name, item->getAccelerator().getDisplayText(), item});
            }
        };
        for (const auto& menu : menus) { note(*menu); }
        applyShortcuts();
        return bar;
    }

    Gameplay::MeshView EditorWindow::meshView() const
    {
        if (view_.mode() == ViewMode::Game) { return Gameplay::MeshView::Picture; }
        return view_.edges == SceneViewport::Edges::Only ? Gameplay::MeshView::Nothing : surfaces_;
    }

    void EditorWindow::fillLayerMenu()
    {
        std::vector<MenuItemPtr> items;
        for (const std::string& layer : session_.studio().getProject().getLayers())
        {
            const std::size_t count = session_.entitiesOnLayer(layer).size();
            auto item = menuItem(layer + " (" + std::to_string(count) + ")", "layer/" + layer, "", [this, layer] { session_.setSelection(session_.entitiesOnLayer(layer)); });
            item->setDisable(count == 0);
            items.push_back(item);
        }
        layerMenu_->getItems().setAll(items);
    }

    void EditorWindow::editLayers()
    {
        auto list = makeList("layer-list", "");
        list->getItems().setAll(session_.studio().getProject().getLayers());
        list->setPrefHeight(180);
        // What passes through what, of the layers as they are called in this dialog by now.
        auto separate = std::make_shared<Project::LayerPairs>(session_.studio().getProject().getSeparateLayers());
        auto collides = std::make_shared<scene::layout::VBox>(4);
        const auto showCollides = [raw = list.get(), box = collides.get(), separate] {
            box->getChildren().clear();
            const std::vector<std::string> names = raw->getItems().asVector();
            const int row = raw->getSelectionModel()->getSelectedIndex();
            const bool some = row >= 0 && row < static_cast<int>(names.size());
            box->getChildren().add(std::make_shared<Label>(some ? names[static_cast<std::size_t>(row)] + " collides with" : "Choose a layer to say what it collides with."));
            if (!some) { return; }
            const std::string own = names[static_cast<std::size_t>(row)];
            for (const std::string& other : names)
            {
                const auto isPair = [own, other](const auto& pair) { return pair == std::pair{own, other} || pair == std::pair{other, own}; };
                auto check = std::make_shared<CheckBox>(other);
                check->setId("layer-collides/" + other);
                check->setSelected(std::ranges::none_of(*separate, isPair));
                check->setOnAction([raw = check.get(), separate, own, other, isPair](event::ActionEvent&) {
                    std::erase_if(*separate, isPair);
                    if (!raw->isSelected()) { separate->emplace_back(own, other); }
                });
                box->getChildren().add(check);
            }
        };
        (void)list->getSelectionModel()->selectedIndexProperty().addListener([showCollides](auto&, const auto&, const auto&) { showCollides(); });
        showCollides();
        auto name = std::make_shared<TextField>();
        name->setId("layer-name");
        name->setPromptText("Name of a layer");
        const auto button = [](const char* text, const char* id, std::function<void()> action) {
            auto made = std::make_shared<Button>(text);
            made->setId(id);
            made->setMaxWidth(1e6);
            made->setOnAction([action = std::move(action)](event::ActionEvent&) { action(); });
            return made;
        };
        const auto chosen = [raw = list.get()] { return raw->getSelectionModel()->getSelectedIndex(); };
        const auto free = [raw = list.get(), field = name.get()] {
            const std::vector<std::string>& there = raw->getItems().asVector();
            return !field->getText().empty() && std::find(there.begin(), there.end(), field->getText()) == there.end();
        };
        const auto put = [raw = list.get()](std::vector<std::string> names, int row) { raw->getItems().setAll(std::move(names)); raw->getSelectionModel()->clearAndSelect(row); };
        const auto move = [raw = list.get(), chosen, put](int by) {
            std::vector<std::string> names = raw->getItems().asVector();
            const int from = chosen(), to = from + by;
            if (from < 0 || to < 0 || to >= static_cast<int>(names.size())) { return; }
            std::swap(names[static_cast<std::size_t>(from)], names[static_cast<std::size_t>(to)]);
            put(std::move(names), to);
        };
        auto buttons = std::make_shared<scene::layout::VBox>(4,
            button("Add", "layer-add", [raw = list.get(), field = name.get(), free, put] {
                if (!free()) { return; }
                std::vector<std::string> names = raw->getItems().asVector();
                names.push_back(field->getText());
                const int last = static_cast<int>(names.size()) - 1;
                put(std::move(names), last);
                field->clear();
            }),
            button("Rename", "layer-rename", [raw = list.get(), field = name.get(), chosen, free, put, separate] {
                const int row = chosen();
                if (row < 0 || !free()) { return; }
                std::vector<std::string> names = raw->getItems().asVector();
                for (auto& [one, other] : *separate)
                {
                    for (std::string* named : {&one, &other}) { if (*named == names[static_cast<std::size_t>(row)]) { *named = field->getText(); } }
                }
                names[static_cast<std::size_t>(row)] = field->getText();
                put(std::move(names), row);
                field->clear();
            }),
            button("Up", "layer-up", [move] { move(-1); }), button("Down", "layer-down", [move] { move(1); }),
            button("Remove", "layer-remove", [raw = list.get(), chosen, put] {
                std::vector<std::string> names = raw->getItems().asVector();
                const int row = chosen();
                if (row < 0 || names.size() < 2) { return; }  // Every entity is on one, so there is always one.
                names.erase(names.begin() + row);
                put(std::move(names), std::min(row, static_cast<int>(raw->getItems().size()) - 2));
            }));
        HBox::setHgrow(list, Priority::ALWAYS);
        auto hint = std::make_shared<Label>("An entity is put on one by its Layer component. Entities keep the name they have when a layer is renamed or removed.");
        hint->getStyleClass().add("hint");
        hint->setWrapText(true);
        hint->setMaxWidth(380);
        auto dialog = std::make_shared<Dialog<ButtonType>>();
        dialog->setTitle("Layers");
        dialog->getDialogPane()->setContent(std::make_shared<scene::layout::VBox>(8, name, std::make_shared<HBox>(8, list, buttons, collides), hint));
        dialog->getDialogPane()->getButtonTypes().setAll(ButtonType::OK, ButtonType::CANCEL);
        dialog->initOwner(&stage_);
        dialog->setOnHidden([this, list, separate, raw = dialog.get()](DialogEvent&) {
            if (raw->getResult() == ButtonType::OK)
            { 
                Project::LayerPairs pairs = *separate;
                std::erase_if(pairs, [&](const auto& pair) {
                    const std::vector<std::string>& there = list->getItems().asVector();
                    return std::ranges::find(there, pair.first) == there.end() || std::ranges::find(there, pair.second) == there.end();
                });
                later([this, names = list->getItems().asVector(), pairs] { (void)session_.setLayers(names, pairs); });
            }
        });
        dialog_ = dialog;
        dialog->show();
    }

    void EditorWindow::editTargets()
    {
        if (!session_.studio().hasProject()) { return; }
        const Project& project = session_.studio().getProject();
        struct State { std::vector<StudioTargetProfile> profiles; std::size_t at = 0; bool showing = false; };
        auto state = std::make_shared<State>(State{project.getTargetProfiles(), project.getActiveTargetProfileIndex(), false});
        const auto choice = [](const char* id, std::vector<std::string> names) {
            auto box = std::make_shared<ComboBox<std::string>>();
            box->setId(id);
            box->getItems().setAll(std::move(names));
            box->setMaxWidth(1e6);
            return box;
        };
        std::vector<std::string> systems, processors, kinds, drawing, platforms;
        for (int i = 0; i < static_cast<int>(StudioTargetOs::Count); ++i) { systems.emplace_back(studioTargetOsDisplayName(static_cast<StudioTargetOs>(i))); }
        for (int i = 0; i < static_cast<int>(StudioArchitecture::Count); ++i) { processors.emplace_back(studioArchitectureName(static_cast<StudioArchitecture>(i))); }
        for (int i = 0; i < static_cast<int>(StudioBuildConfiguration::Count); ++i) { kinds.emplace_back(studioBuildConfigurationName(static_cast<StudioBuildConfiguration>(i))); }
        for (const RendererInfo& one : getKnownRenderers()) { drawing.emplace_back(one.commandLineName); }
        for (const PlatformInfo& one : getKnownPlatforms()) { platforms.emplace_back(one.commandLineName); }
        auto which = choice("target-which", {});
        auto name = std::make_shared<TextField>();
        name->setId("target-name");
        auto os = choice("target-os", systems), processor = choice("target-processor", processors), kind = choice("target-configuration", kinds);
        auto draws = choice("target-renderer", drawing), platform = choice("target-platform", platforms);
        auto parts = std::make_shared<scene::layout::GridPane>();
        parts->setHgap(12);
        parts->setVgap(4);
        std::vector<std::shared_ptr<CheckBox>> features;
        for (const StudioFeatureOption& feature : getKnownStudioFeatures())
        {
            auto box = std::make_shared<CheckBox>(std::string{feature.displayName});
            box->setId("target-feature/" + std::string{feature.name});
            if (!feature.note.empty()) { box->setTooltip(std::make_shared<Tooltip>(std::string{feature.note})); }
            parts->add(box, static_cast<int>(features.size()) % 2, static_cast<int>(features.size()) / 2);
            features.push_back(box);
        }
        auto problems = std::make_shared<Label>();
        problems->setId("target-problems");
        problems->getStyleClass().add("problem");
        problems->setWrapText(true);
        problems->setMaxWidth(420);
        problems->setMinHeight(34);

        const auto check = [state, problems = problems.get()] {
            StudioTargetProfile copy = state->profiles[state->at];
            std::string text;
            for (const StudioProfileProblem& problem : validateStudioTargetProfile(copy).problems) { text += (text.empty() ? "" : "\n") + problem.message; }
            problems->setText(text);
        };
        // The nodes live as long as the dialog, which the window keeps.
        const auto show = [state, check, which = which.get(), name = name.get(), os = os.get(), processor = processor.get(), kind = kind.get(), draws = draws.get(), platform = platform.get(), features] {
            state->showing = true;
            const StudioTargetProfile& now = state->profiles[state->at];
            std::vector<std::string> names;
            for (std::size_t i = 0; i < state->profiles.size(); ++i) { names.push_back(std::to_string(i + 1) + ". " + state->profiles[i].name); }
            if (which->getItems().asVector() != names) { which->getItems().setAll(names); }
            which->setValue(names[state->at]);
            if (name->getText() != now.name) { name->setText(now.name); }
            os->setValue(std::string{studioTargetOsDisplayName(now.os)});
            processor->setValue(std::string{studioArchitectureName(now.architecture)});
            kind->setValue(std::string{studioBuildConfigurationName(now.configuration)});
            draws->setValue(now.renderer);
            platform->setValue(now.platform);
            for (std::size_t i = 0; i < features.size(); ++i) { features[i]->setSelected(now.featureState(getKnownStudioFeatures()[i].name) != StudioFeatureState::Off); }
            state->showing = false;
            check();
        };
        const auto edit = [state, check](auto change) {
            return [state, check, change] { if (!state->showing) { change(state->profiles[state->at]); check(); } };
        };
        const auto indexIn = [](const std::vector<std::string>& all, const std::string& one) { return static_cast<int>(std::find(all.begin(), all.end(), one) - all.begin()); };
        auto held = std::make_shared<std::vector<util::ScopedSubscription>>();
        held->emplace_back(name->textProperty().subscribe(edit([raw = name.get()](StudioTargetProfile& now) { now.name = raw->getText(); })));
        held->emplace_back(os->valueProperty().subscribe(edit([raw = os.get(), systems, indexIn](StudioTargetProfile& now) { now.os = static_cast<StudioTargetOs>(indexIn(systems, raw->getValue())); })));
        held->emplace_back(processor->valueProperty().subscribe(edit([raw = processor.get(), processors, indexIn](StudioTargetProfile& now) { now.architecture = static_cast<StudioArchitecture>(indexIn(processors, raw->getValue())); })));
        held->emplace_back(kind->valueProperty().subscribe(edit([raw = kind.get(), kinds, indexIn](StudioTargetProfile& now) { now.configuration = static_cast<StudioBuildConfiguration>(indexIn(kinds, raw->getValue())); })));
        held->emplace_back(draws->valueProperty().subscribe(edit([raw = draws.get()](StudioTargetProfile& now) { now.renderer = raw->getValue(); })));
        held->emplace_back(platform->valueProperty().subscribe(edit([raw = platform.get()](StudioTargetProfile& now) { now.platform = raw->getValue(); })));
        for (std::size_t i = 0; i < features.size(); ++i)
        {
            features[i]->setOnAction([state, raw = features[i].get(), i](event::ActionEvent&) { state->profiles[state->at].setFeature(getKnownStudioFeatures()[i].name, raw->isSelected()); });
        }
        which->setOnAction([this, state, show, raw = which.get()](event::ActionEvent&) {
            const int row = raw->getSelectionModel()->getSelectedIndex();
            if (state->showing || row < 0 || row >= static_cast<int>(state->profiles.size()) || static_cast<std::size_t>(row) == state->at) { return; }
            state->at = static_cast<std::size_t>(row);
            later(show);
        });
        const auto button = [](const char* text, const char* id, std::function<void()> action) {
            auto made = std::make_shared<Button>(text);
            made->setId(id);
            made->setOnAction([action = std::move(action)](event::ActionEvent&) { action(); });
            return made;
        };
        auto copy = button("Copy It", "target-add", [state, show] {
            StudioTargetProfile another = state->profiles[state->at];
            another.name += " 2";
            state->profiles.insert(state->profiles.begin() + static_cast<std::ptrdiff_t>(++state->at), another);
            show();
        });
        auto remove = button("Remove", "target-remove", [state, show] {
            if (state->profiles.size() < 2) { return; }
            state->profiles.erase(state->profiles.begin() + static_cast<std::ptrdiff_t>(state->at));
            state->at = std::min(state->at, state->profiles.size() - 1);
            show();
        });
        auto commands = button("Copy the Build's Commands", "target-commands", [this] {
            scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString(session_.game().buildCommands()));
        });
        commands->setTooltip(std::make_shared<Tooltip>("As the project is now, for a terminal"));

        for (const auto& one : {copy, remove}) { one->setMinWidth(70); }
        which->setMinWidth(180);
        const auto caption = [](const char* text) {
            auto label = std::make_shared<Label>(text);
            label->setMinWidth(130);
            return label;
        };
        auto grid = std::make_shared<scene::layout::GridPane>();
        grid->setHgap(8);
        grid->setVgap(8);
        grid->addRow(0, caption("Build and Play use"), std::make_shared<HBox>(4, which, copy, remove));
        grid->addRow(1, caption("Name"), name);
        grid->addRow(2, caption("System"), os);
        grid->addRow(3, caption("Processor"), processor);
        grid->addRow(4, caption("Configuration"), kind);
        grid->addRow(5, caption("Renderer"), draws);
        grid->addRow(6, caption("Windows and input"), platform);
        // A game with behaviours uses the SDK's CNA as it was built; only the others build CNA themselves.
        if (!session_.game().isAvailable()) { grid->addRow(7, caption("Parts of CNA"), parts); }
        auto dialog = std::make_shared<Dialog<ButtonType>>();
        dialog->setTitle("Built For");
        dialog->getDialogPane()->setContent(std::make_shared<scene::layout::VBox>(8, grid, problems, commands));
        dialog->getDialogPane()->getButtonTypes().setAll(ButtonType::OK, ButtonType::CANCEL);
        dialog->initOwner(&stage_);
        dialog->setOnHidden([this, state, held, raw = dialog.get()](DialogEvent&) {
            held->clear();
            if (raw->getResult() == ButtonType::OK) { later([this, state] { (void)session_.setTargetProfiles(state->profiles, state->at); }); }
        });
        show();
        dialog_ = dialog;
        dialog->show();
    }

    void EditorWindow::applyTheme()
    {
        const bool light = session_.preferences().theme == "light";
        if (light_ == light) { return; }
        light_ = light;
        scene_->getStylesheets().setAll(std::vector<std::string>{styleSheet(light)});
        codePane_.view().setLight(light);
        profilerPane_.setLight(light);
    }

    void EditorWindow::applyShortcuts()
    {
        const std::map<std::string, std::string>& chosen = session_.preferences().editorShortcuts;
        for (const Command& command : commands_)
        {
            const auto own = chosen.find(command.id);
            const std::string& keys = own != chosen.end() ? own->second : command.keys;
            scene::input::KeyCombination wanted;
            try { if (!keys.empty()) { wanted = scene::input::KeyCombination::valueOf(keys); } }
            catch (const std::invalid_argument&) { session_.studio().log(LogSeverity::Warning, "The shortcut '" + keys + "' of '" + command.name + "' is not understood."); }
            command.item->setAccelerator(wanted);
        }
    }

    void EditorWindow::editShortcuts()
    {
        struct Editing { std::vector<std::string> keys; };
        auto now = std::make_shared<Editing>();
        for (const Command& command : commands_) { now->keys.push_back(command.item->getAccelerator().getDisplayText()); }
        auto list = makeList("shortcut-list", "");
        list->setPrefWidth(420);
        list->setPrefHeight(320);
        const auto show = [this, now, raw = list.get()] {
            std::vector<std::string> lines;
            for (std::size_t i = 0; i < commands_.size(); ++i) { lines.push_back(now->keys[i].empty() ? commands_[i].name : commands_[i].name + "   \u2013   " + now->keys[i]); }
            const int row = raw->getSelectionModel()->getSelectedIndex();
            raw->getItems().setAll(std::move(lines));
            if (row >= 0) { raw->getSelectionModel()->clearAndSelect(row); }
        };
        show();
        auto said = std::make_shared<Label>("Choose a command, then press its new keys in the field.");
        said->setId("shortcut-said");
        said->getStyleClass().add("hint");
        said->setWrapText(true);
        said->setMaxWidth(420);
        const auto give = [this, now, show, said = said.get(), raw = list.get()](const std::string& keys) {
            const int row = raw->getSelectionModel()->getSelectedIndex();
            if (row < 0) { return; }
            said->setText("");
            for (std::size_t i = 0; !keys.empty() && i < now->keys.size(); ++i)
            {
                if (static_cast<int>(i) == row || now->keys[i] != keys) { continue; }
                now->keys[i].clear();
                said->setText("They were those of \u201c" + commands_[i].name + "\u201d, which has none now.");
            }
            now->keys[static_cast<std::size_t>(row)] = keys;
            show();
        };
        auto field = std::make_shared<TextField>();
        field->setId("shortcut-keys");
        field->setPromptText("Press the keys here");
        field->setEditable(false);
        (void)field->addEventFilter(KeyEvent::KEY_PRESSED, [give, said = said.get()](KeyEvent& event) {
            const KeyCode code = event.getCode();
            if (code == KeyCode::TAB || code == KeyCode::ESCAPE) { return; }
            event.consume();
            if (code.isModifierKey() || code == KeyCode::UNDEFINED) { return; }
            const bool function = code.isFunctionKey();
            if (!function && !event.isControlDown() && !event.isAltDown() && !event.isMetaDown()) { said->setText("Letters alone are for writing and for the tools of the view; hold Ctrl or Alt."); return; }
            std::string keys;
            if (event.isControlDown()) { keys += "Ctrl+"; }
            if (event.isAltDown()) { keys += "Alt+"; }
            if (event.isShiftDown()) { keys += "Shift+"; }
            if (event.isMetaDown()) { keys += "Meta+"; }
            keys += code.getName();
            // As the menu will show it, so that the same keys are the same text.
            try { give(scene::input::KeyCombination::valueOf(keys).getDisplayText()); }
            catch (const std::invalid_argument&) { said->setText("This key cannot be used."); }
        });
        const auto button = [](const char* text, const char* id, std::function<void()> action) {
            auto made = std::make_shared<Button>(text);
            made->setId(id);
            made->setOnAction([action = std::move(action)](event::ActionEvent&) { action(); });
            return made;
        };
        HBox::setHgrow(field, Priority::ALWAYS);
        auto row = std::make_shared<HBox>(6, field, button("None", "shortcut-none", [give] { give({}); }),
                                          button("Default", "shortcut-default", [this, give, raw = list.get()] { if (const int at = raw->getSelectionModel()->getSelectedIndex(); at >= 0) { give(commands_[static_cast<std::size_t>(at)].keys); } }));
        auto dialog = std::make_shared<Dialog<ButtonType>>();
        dialog->setTitle("Shortcuts");
        dialog->getDialogPane()->setContent(std::make_shared<scene::layout::VBox>(8, list, row, said));
        dialog->getDialogPane()->getButtonTypes().setAll(ButtonType::OK, ButtonType::CANCEL);
        dialog->initOwner(&stage_);
        dialog->setOnHidden([this, now, raw = dialog.get()](DialogEvent&) {
            if (raw->getResult() != ButtonType::OK) { return; }
            StudioPreferences next = session_.preferences();
            for (std::size_t i = 0; i < commands_.size(); ++i)
            {
                if (now->keys[i] == commands_[i].keys) { next.editorShortcuts.erase(commands_[i].id); }
                else { next.editorShortcuts[commands_[i].id] = now->keys[i]; }
            }
            later([this, next] {
                if (const std::string problem = session_.setPreferences(next); !problem.empty()) { tell("The shortcuts were not kept.", problem); }
                applyShortcuts();
            });
        });
        dialog_ = dialog;
        dialog->show();
    }

    void EditorWindow::fillViewMenu()
    {
        std::vector<MenuItemPtr> items;
        for (const auto& [id, title] : dock_.panels())
        {
            auto item = std::make_shared<CheckMenuItem>(title);
            item->setId("show/" + id);
            item->setSelected(dock_.isShown(id));
            item->setOnAction([this, id = id](event::ActionEvent&) { later([this, id] { dock_.setShown(id, !dock_.isShown(id)); }); });
            items.push_back(item);
        }
        items.push_back(std::make_shared<SeparatorMenuItem>());
        for (const auto& [side, title, id] : {std::tuple{StandardView::Front, "Front", "view-front"}, std::tuple{StandardView::Back, "Back", "view-back"}, std::tuple{StandardView::Left, "Left", "view-left"},
                                              std::tuple{StandardView::Right, "Right", "view-right"}, std::tuple{StandardView::Top, "Top", "view-top"}, std::tuple{StandardView::Bottom, "Bottom", "view-bottom"}})
        {
            items.push_back(menuItem(std::string{"Look from: "} + title, id, "", [this, side = side] { showCode(false); view_.setMode(ViewMode::ThreeD); view_.lookFrom(side); }));
        }
        const auto check = [](const char* title, const std::string& id, bool now, std::function<void()> action) {
            auto item = std::make_shared<CheckMenuItem>(title);
            item->setId(id);
            item->setSelected(now);
            item->setOnAction([action = std::move(action)](event::ActionEvent&) { action(); });
            return item;
        };
        using Edges = SceneViewport::Edges;
        using Gameplay::MeshView;
        auto surfaces = std::make_shared<Menu>("Surfaces");
        surfaces->setId("surfaces");
        for (const auto& [view, title, id] : {std::tuple{MeshView::Picture, "As in the Game", "surfaces-picture"}, std::tuple{MeshView::Color, "Colour without Light", "surfaces-color"},
                                              std::tuple{MeshView::Light, "Light without Colour", "surfaces-light"}, std::tuple{MeshView::Metallic, "Metallic", "surfaces-metallic"}, std::tuple{MeshView::Roughness, "Roughness", "surfaces-roughness"}})
        {
            surfaces->getItems().add(check(title, id, surfaces_ == view, [this, view = view] { surfaces_ = view; }));
        }
        auto wires = std::make_shared<Menu>("Edges");
        wires->setId("edges");
        for (const auto& [edges, title, id] : {std::tuple{Edges::None, "None", "edges-none"}, std::tuple{Edges::Over, "Over the Picture", "edges-over"}, std::tuple{Edges::Only, "Only Edges", "edges-only"}})
        {
            wires->getItems().add(check(title, id, view_.edges == edges, [this, edges = edges] { view_.edges = edges; }));
        }
        items.push_back(surfaces);
        items.push_back(wires);
        items.push_back(check("Normals", "view-normals", view_.showNormals, [this] { view_.showNormals = !view_.showNormals; }));
        items.push_back(check("Boxes round All Meshes", "view-boxes", view_.showBoxes, [this] { view_.showBoxes = !view_.showBoxes; }));
        items.push_back(check("All Colliders", "view-colliders", view_.showColliders, [this] { view_.showColliders = !view_.showColliders; }));
        items.push_back(check("Play Animations", "view-animations", view_.isAnimated(), [this] { view_.setAnimated(!view_.isAnimated()); }));
        items.push_back(check("Grid", "view-grid", view_.showGrid, [this] { view_.showGrid = !view_.showGrid; }));
        items.push_back(check("Gizmo along the Entity's Own Axes", "view-own-axes", view_.ownAxes, [this] { view_.ownAxes = !view_.ownAxes; }));
        items.push_back(check("Gizmo in the Middle of the Selection", "view-middle", view_.gizmoInMiddle, [this] { view_.gizmoInMiddle = !view_.gizmoInMiddle; }));
        auto parallel = std::make_shared<CheckMenuItem>("Parallel Projection");
        parallel->setId("view-parallel");
        parallel->setSelected(view_.isParallel());
        parallel->setOnAction([this](event::ActionEvent&) { view_.setParallel(!view_.isParallel()); });
        items.push_back(parallel);
        items.push_back(std::make_shared<SeparatorMenuItem>());
        auto layouts = std::make_shared<Menu>("Layouts");
        layouts->setId("layouts");
        auto forget = std::make_shared<Menu>("Forget");
        forget->setId("layout-forget");
        for (const std::string& name : dock_.kept())
        {
            layouts->getItems().add(menuItem(name, "layout/" + name, "", [this, name] { later([this, name] { dock_.recall(name); }); }));
            forget->getItems().add(menuItem(name, "forget/" + name, "", [this, name] { dock_.forget(name); }));
        }
        if (!layouts->getItems().isEmpty()) { layouts->getItems().add(std::make_shared<SeparatorMenuItem>()); }
        layouts->getItems().add(menuItem("Keep This One\u2026", "layout-keep", "", [this] {
            askName("Layout", "Name:", {}, [this](const std::string& name) { if (const std::string problem = dock_.keep(name); !problem.empty()) { tell("The layout was not kept.", problem); } });
        }));
        if (!forget->getItems().isEmpty()) { layouts->getItems().add(forget); }
        items.push_back(layouts);
        items.push_back(menuItem("Reset Layout", "reset-layout", "", [this] { later([this] { dock_.reset(); }); }));
        viewMenu_->getItems().setAll(items);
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
                                                  std::tuple{Tool::Rotate, "Rotate", "tool-rotate", "Rotate (E)"}, std::tuple{Tool::Scale, "Scale", "tool-scale", "Scale (R)"},
                                                  std::tuple{Tool::Tiles, "Tiles", "tool-tiles", "Paint on the selected tilemap (T)"}})
        {
            tools_.emplace_back(tool, toolButton<ToggleButton>(text, id, tip, [this, tool] { view_.setTool(tool); }));
            bar->getChildren().add(tools_.back().second);
        }
        snap_ = toolButton<ToggleButton>("Snap", "snap", "Move and turn in steps; Ctrl does the opposite while dragging", [this] { view_.snapping = !view_.snapping; });
        bar->getChildren().add(snap_);
        gap(true);
        play_ = toolButton("\u25b6 Play", "play", "Build and run the game (F5)", [this] { playOrResume(); });
        debug_ = toolButton("Debug", "debug", "Build and run the game so that it stops at breakpoints (Ctrl+F5)", [this] { debug(); });
        pause_ = toolButton("Pause", "pause", "Pause the running game", [this] { (void)session_.game().setPaused(session_.game().state() == GameWorkflow::State::Playing); });
        step_ = toolButton("Step", "step", "Run one frame of the paused game", [this] { (void)session_.game().stepFrame(); });
        stop_ = toolButton("\u25a0 Stop", "stop", "End the game, or the build", [this] { session_.game().stop(); });
        bar->getChildren().addAll(play_, debug_, pause_, step_, stop_);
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
            return std::make_shared<EntityCell>([this](const Uuid& entity, const Uuid& parent) { return session_.reparent(entity, parent); },
                                                [this](const scene::input::DragEvent& event, const Uuid& parent) { return dropAsset(event, {}, parent); });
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
            else if (event.getCode() == KeyCode::ESCAPE && !treeSearch_->getText().empty()) { treeSearch_->setText(""); event.consume(); }
        });
        auto menu = std::make_shared<ContextMenu>(menuItem("Create Child", "create-child", "", [this] {
                                                      const Uuid parent = session_.studio().getPrimarySelection();
                                                      (void)session_.create("empty", parent, StudioVector3{});
                                                  }),
                                                  menuItem("Rename", "rename", "", [this] { renameInTree(); }),
                                                  menuItem("Duplicate", "duplicate-entity", "", [this] { session_.duplicateSelection(); }),
                                                  menuItem("Make Root", "make-root", "", [this] { (void)session_.reparent(session_.studio().getPrimarySelection(), {}); }),
                                                  menuItem("Create Prefab", "create-prefab", "", [this] { (void)session_.createPrefab(session_.studio().getPrimarySelection()); }),
                                                  std::make_shared<SeparatorMenuItem>(), menuItem("Delete", "delete-entity", "", [this] { session_.deleteSelection(); }));
        menu->getItems().add(menu->getItems().size() - 2, menuItem("Show or Hide", "toggle-shown", "", [this] { toggleShown(); }));
        menu->getItems().add(menu->getItems().size() - 2, menuItem("Lock or Unlock", "toggle-locked", "", [this] { toggleLocked(); }));
        tree_->setContextMenu(menu);
        treeSearch_ = std::make_shared<TextField>();
        treeSearch_->setId("tree-search");
        treeSearch_->setPromptText("Search entities");
        subscriptions_.emplace_back(treeSearch_->textProperty().subscribe([this] { seen_ = 0; }));

        auto title = std::make_shared<Label>();
        grow(title);
        sceneName_ = title;
        auto add = std::make_shared<MenuButton>("+");
        add->setId("create");
        add->setTooltip(std::make_shared<Tooltip>("Create an entity"));
        add->getItems().addAll(createItems());
        auto head = std::make_shared<HBox>(4, title, add);
        head->setAlignment(geometry::Pos::CENTER_LEFT);
        head->getStyleClass().add("panel-head");
        auto panel = std::make_shared<BorderPane>();
        panel->getStyleClass().add("panel");
        auto search = styled(std::make_shared<HBox>(0, treeSearch_), "panel-head");
        grow(treeSearch_);
        panel->setTop(std::make_shared<VBox>(0, head, search));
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
        area_->setOnDragOver([this](scene::input::DragEvent& event) {
            if (view_.mode() != ViewMode::Game && (event.getDragboard().hasFiles() || draggedThing(event, "asset").isValid()))
            {
                event.acceptTransferModes(scene::input::TransferMode::COPY);
            }
            event.consume();
        });
        area_->setOnDragDropped([this, at](scene::input::DragEvent& event) { event.setDropCompleted(dropAsset(event, at(event), {})); event.consume(); });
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
                    case 'T': if (view_.canPaint()) { view_.setTool(Tool::Tiles); } return true;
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

    void EditorWindow::buildPanels()
    {
        console_ = makeList("console", "Nothing has been said.");
        problems_ = makeList("problems", "No problems.");
        buildLog_ = makeList("build-log", "The game has not been built.");
        history_ = makeList("history", "");
        dock_.addPanel("view", "View", buildView());
        dock_.addPanel("code", "Code", codePane_.node());
        dock_.addPanel("scene", "Scene", buildTree());
        dock_.addPanel("inspector", "Inspector", inspector_.node());
        dock_.addPanel("assets", "Assets", assetPane_.node());
        dock_.addPanel("console", "Console", console_);
        dock_.addPanel("build", "Build", buildLog_);
        dock_.addPanel("problems", "Problems", problems_);
        dock_.addPanel("history", "History", history_);
        dock_.addPanel("debugger", "Debugger", debugPane_.node());
        dock_.addPanel("profiler", "Profiler", profilerPane_.node());
        for (const PluginPanel& panel : session_.studio().getPluginExtensions().getPanels())
        {
            const std::string id = "plugin/" + panel.title;
            pluginPanes_.emplace_back(id, std::make_unique<PluginPane>(panel, session_.studio()));
            dock_.addPanel(id, panel.title, pluginPanes_.back().second->node());
        }
        const auto arrange = [this](const std::string& main, bool sides) {
            StudioDockTree tree;
            (void)tree.addPanel(tree.root(), main);
            const StudioDockNodeId below = tree.split(tree.root(), StudioDockSide::Bottom, 0.26f);
            for (const char* panel : {"assets", "console", "build", "problems", "debugger", "profiler", "history"}) { (void)tree.addPanel(below, panel); }
            (void)tree.activatePanel("assets");
            if (sides)
            {
                (void)tree.addPanel(tree.split(tree.findPanel(main), StudioDockSide::Right, 0.25f), "inspector");
                (void)tree.addPanel(tree.split(tree.findPanel(main), StudioDockSide::Left, 0.225f), "scene");
            }
            for (const PluginPanel& panel : session_.studio().getPluginExtensions().getPanels())
            {
                const char* beside = !sides ? "assets" : panel.preferredSide == DockSide::Left ? "scene" : panel.preferredSide == DockSide::Right ? "inspector" : "assets";
                (void)tree.addPanel(tree.findPanel(beside), "plugin/" + panel.title);
                (void)tree.activatePanel(beside);
            }
            return tree;
        };
        dock_.addLayout("scene", "view", arrange("view", true));
        dock_.addLayout("code", "code", arrange("code", false));
        dock_.showLayout("scene");
        history_->setOnMouseClicked([this](MouseEvent&) {
            // Later: the list is filled anew by it.
            if (const int row = history_->getSelectionModel()->getSelectedIndex(); row >= 0) { later([this, row] { session_.goToStep(static_cast<std::size_t>(row)); }); }
        });
        problems_->setOnMouseClicked([this](MouseEvent& event) { if (event.getButton() == MouseButton::PRIMARY) { openProblem(problems_->getSelectionModel()->getSelectedIndex()); } });
        problemMenu_ = std::make_shared<ContextMenu>(menuItem("Refer to Nothing", "clear-reference", "", [] {}));
        problems_->setContextMenu(problemMenu_);
        subscriptions_.emplace_back(problems_->getSelectionModel()->getSelectedIndices().subscribe([this] { later([this] { fillProblemMenu(); }); }));
        inspector_.onListen = [this](const Uuid& clip, float volume, float pitch, float pan) { listen(clip, volume, pitch, pan); };
        inspector_.onStopListening = [this] { if (sounds_ != nullptr) { sounds_->stopPreview(); } };
        assetPane_.onOpenScene = [this](const std::string& path) {
            whenSaved([this, path] { (void)session_.openScene(session_.studio().getAssets().resolvePath(path)); });
        };
        assetPane_.onPlace = [this](const Uuid& asset) { view_.refresh(); (void)session_.placeAsset(asset, view_.placeForNew()); };
        assetPane_.onImport = [this] { importAssets(assetPane_.folder()); };
        assetPane_.onAskName = [this](const std::string& question, const std::string& name, std::function<void(const std::string&)> done) { askName("Assets", question, name, std::move(done)); };
        assetPane_.onConfirm = [this](const std::string& question, const std::string& text, std::function<void()> go) {
            static const ButtonType kDelete{"Delete", ButtonBar::ButtonData::OK_DONE};
            auto alert = std::make_shared<Alert>(Alert::AlertType::CONFIRMATION, text, std::vector<ButtonType>{kDelete, ButtonType::CANCEL});
            alert->setHeaderText(question);
            alert->initOwner(&stage_);
            alert->setOnHidden([this, go = std::move(go), raw = alert.get()](DialogEvent&) { if (raw->getResult() == kDelete) { later(go); } });
            dialog_ = alert;
            alert->show();
        };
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
        recent_ = std::make_shared<VBox>(4);
        recent_->setId("recent");
        recent_->setMaxWidth(520);
        auto box = std::make_shared<VBox>(16, title, text, buttons, recent_);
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

    void EditorWindow::toggleShown()
    {
        const StudioEntity* first = session_.scene().findEntity(session_.studio().getPrimarySelection());
        if (first != nullptr) { session_.setSelectedEnabled(!first->isEnabled()); }
    }

    void EditorWindow::toggleLocked()
    {
        const StudioEntity* first = session_.scene().findEntity(session_.studio().getPrimarySelection());
        if (first != nullptr) { session_.setSelectedLocked(!isEntityLockedItself(*first)); }
    }

    void EditorWindow::listen(const Uuid& clip, float volume, float pitch, float pan)
    {
        if (sounds_ == nullptr) { sounds_ = std::make_unique<Gameplay::AudioPlayer>(session_.studio().getAssets()); }
        sounds_->preview(clip, volume, pitch, pan);
        for (const std::string& problem : sounds_->takeProblems()) { session_.studio().log(LogSeverity::Warning, problem); }
    }

    void EditorWindow::update(float seconds)
    {
        listening_ = sounds_ != nullptr && sounds_->listen(seconds);
        // Only while a name is being typed: a press on a row would begin an edit, not a drag.
        if (tree_->isEditable() && tree_->getEditingItem() == nullptr) { tree_->setEditable(false); }
        for (const std::function<void()>& action : std::exchange(later_, {})) { action(); }
        dock_.update();
        view_.fly(seconds, flying_, false);
        code_.poll();
        debugPane_.update();
        if (dock_.isShown("profiler")) { profilerPane_.update(); }
        if (coding_) { codePane_.update(); }
        const NodePtr wanted = session_.studio().hasProject() || !session_.studio().getScenePath().empty() ? workspace_ : start_;
        if (root_->getCenter() != wanted) { root_->setCenter(wanted); }

        if (seen_ != session_.revision())
        {
            seen_ = session_.revision();
            sceneName_->setText(session_.scene().getName());
            refreshTree();
            refreshSelection();
            refreshHistory();
        }
        for (const auto& [id, pane] : pluginPanes_) { if (dock_.isShown(id)) { pane->update(); } }
        inspector_.refresh();  // Every time: the brush is no part of the scene.
        assetPane_.update();
        refreshRecent();
        offerRecovery();
        warnOpenElsewhere();
        refreshToolbar();
        refreshConsole();
        if (seenGame_ != session_.game().state() || session_.game().state() == GameWorkflow::State::Building)
        {
            seenGame_ = session_.game().state();
            refreshProblems();
        }
        if (compareAfterBuild_ && session_.game().state() != GameWorkflow::State::Building)
        {
            compareAfterBuild_ = false;
            if (session_.game().isScenesOnly() || session_.game().lastBuildSucceeded() == true)
            {
                StudioContext& studio = session_.studio();
                RendererComparison::Request request;
                request.executable = session_.game().isScenesOnly() ? GameWorkflow::scenePlayer() : studio.getLanguage()->builtGame(studio.getProject()).executable;
                request.project = studio.getProject().getFilePath();
                request.scene = std::filesystem::relative(studio.getScenePath(), studio.getProject().getRootPath()).generic_string();
                request.directory = (std::filesystem::path{studio.getProject().getRootPath()} / "Captures" / "renderers").string();
                request.renderers = renderers;
                if (const std::string problem = comparison_.start(request); !problem.empty()) { tell("The renderers were not compared.", problem); }
            }
        }
        if (comparison_.poll()) { showComparison(); }
        // Not at every step of a drag: it looks at every entity.
        if (const auto now = std::chrono::steady_clock::now(); checked_ != session_.revision() && now - checkedAt_ > std::chrono::milliseconds{300} && !view_.isDragging())
        {
            checked_ = session_.revision();
            checkedAt_ = now;
            issues_ = session_.checkScene();
            missing_ = session_.missingReferences();
            projectIssues_ = session_.checkProject();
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
        // While something is searched: what is called so, and what it is in.
        const std::string wanted = treeSearch_->getText();
        std::unordered_set<Uuid> found;
        if (!wanted.empty())
        {
            const auto same = [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); };
            for (const StudioEntity& entity : scene.getEntities())
            {
                const std::string& name = entity.getName();
                if (std::search(name.begin(), name.end(), wanted.begin(), wanted.end(), same) == name.end()) { continue; }
                for (const StudioEntity* one = &entity; one != nullptr && found.insert(one->getId()).second; one = scene.findEntity(one->getParentId())) {}
            }
        }
        const auto fill = [&](const TreeItemPtr& parent, const std::vector<Uuid>& ids, const auto& self) -> void {
            std::vector<TreeItemPtr> children;
            for (const Uuid& id : ids)
            {
                if (!wanted.empty() && !found.contains(id)) { continue; }
                const StudioEntity* entity = scene.findEntity(id);
                const EntityRow row{id, entity->getName(), entity->isEnabled(), isEntityLockedItself(*entity)};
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
        groupItem_->setDisable(coding_ || session_.studio().getSelection().empty());
        ungroupItem_->setDisable(coding_ || !session_.canUngroup());
        convertItem_->setDisable(session_.scene().getCoordinates() == SceneCoordinates::YUp);
        for (const auto& [mode, button] : modes_) { button->setSelected(!coding_ && view_.mode() == mode); }
        codeMode_->setSelected(coding_);
        for (const auto& [tool, button] : tools_) { button->setSelected(view_.tool() == tool); button->setDisable(coding_ || (tool == Tool::Tiles && !view_.canPaint())); }
        if (view_.tool() == Tool::Tiles && !view_.canPaint()) { view_.setTool(Tool::Move); }
        snap_->setDisable(coding_);
        snap_->setSelected(view_.snapping);
        adoptItem_->setDisable(!session_.game().isScenesOnly() || state != State::Idle);
        const DebugAdapter& debugger = session_.game().debugger();
        const bool halted = debugger.isHalted();
        play_->setText(halted ? "\u25b6 Continue" : "\u25b6 Play");
        play_->setDisable(!session_.game().canPlay() || state == State::Building || (state == State::Playing && !halted));
        debug_->setDisable(!session_.game().canDebug() || state != State::Idle);
        debugItem_->setDisable(debug_->isDisable());
        for (const auto& item : {continueItem_, overItem_, intoItem_, outItem_}) { item->setDisable(!halted); }
        haltItem_->setDisable(debugger.state() != DebugAdapter::State::Running);
        pause_->setDisable(halted || (state != State::Playing && state != State::Paused));
        pause_->setText(state == State::Paused ? "Resume" : "Pause");
        step_->setDisable(halted || state != State::Paused);
        stop_->setDisable(state == State::Idle);
    }

    void EditorWindow::refreshRecent()
    {
        if (std::exchange(seenRecent_, true) && seenScene_ == recentScene_) { return; }
        recentScene_ = seenScene_;
        recent_->getChildren().clear();
        recentMenu_->getItems().clear();
        const std::vector<StudioRecentProject> projects = session_.recent().load();
        if (!projects.empty()) { recent_->getChildren().add(styled(std::make_shared<Label>("Recent"), "panel-title")); }
        for (std::size_t i = 0; i < projects.size() && i < 8; ++i)
        {
            const StudioRecentProject& project = projects[i];
            auto open = styled(std::make_shared<Button>(project.name + "   " + project.directory()), "recent");
            open->setId("recent/" + project.name);
            open->setMaxWidth(1e6);
            open->setTooltip(std::make_shared<Tooltip>(project.available ? project.path : project.problem));
            open->setDisable(!project.available);
            open->setOnAction([this, path = project.path](event::ActionEvent&) { openRecent(path); });
            recent_->getChildren().add(open);
            auto item = menuItem(project.name + "   " + project.directory(), "", "", [this, path = project.path] { openRecent(path); });
            item->setMnemonicParsing(false);
            item->setDisable(!project.available);
            recentMenu_->getItems().add(item);
        }
        recentMenu_->setDisable(projects.empty());
    }

    void EditorWindow::offerRecovery()
    {
        const bool scene = session_.recovery().hasRecoverable();
        const std::optional<UnsavedCode>& code = code_.unsavedCode();
        if ((!scene && !code) || offered_ == session_.sceneRevision() || (dialog_ != nullptr && dialog_->isShowing())) { return; }
        offered_ = session_.sceneRevision();
        static const ButtonType kRecover{"Recover", ButtonBar::ButtonData::OK_DONE};
        static const ButtonType kDiscard{"Discard", ButtonBar::ButtonData::NO};
        std::string text = session_.recovery().describe();
        if (code)
        {
            std::string names;
            for (const auto& [name, bytes] : code->files) { names += (names.empty() ? "" : ", ") + name; }
            text += (text.empty() ? "" : "\n\n") + std::string{"Code that was not saved on "} + formatRecoveryTime(code->savedAtSeconds) + ": " + names + ".";
        }
        auto alert = std::make_shared<Alert>(Alert::AlertType::CONFIRMATION, text, std::vector<ButtonType>{kRecover, kDiscard, ButtonType::CANCEL});
        alert->setHeaderText("Recover unsaved work?");
        alert->initOwner(&stage_);
        alert->setOnHidden([this, raw = alert.get()](DialogEvent&) {
            const std::optional<ButtonType> answer = raw->getResult();
            if (answer == kRecover)
            {
                later([this] {
                    if (session_.recovery().hasRecoverable()) { (void)session_.recover(); }
                    if (code_.unsavedCode()) { code_.recoverCode(); showCode(true); }
                    offered_ = session_.sceneRevision();
                });
            }
            else if (answer == kDiscard)
            {
                later([this] {
                    (void)session_.recovery().discard();
                    code_.discardUnsavedCode();
                    offered_ = 0;  // There may be another scene's.
                });
            }
        });
        dialog_ = alert;
        alert->show();
    }

    void EditorWindow::warnOpenElsewhere()
    {
        const std::string project = session_.projectLock().isHeldElsewhere() ? session_.studio().getProject().getFilePath() : std::string{};
        if (project == warnedElsewhere_ || (dialog_ != nullptr && dialog_->isShowing())) { return; }
        warnedElsewhere_ = project;
        if (project.empty()) { return; }
        auto alert = std::make_shared<Alert>(Alert::AlertType::WARNING, "Each of the two overwrites the settings and assets the other saves. Close one of them before you go on.");
        alert->setHeaderText(session_.studio().getProject().getName() + " is open in another Studio");
        alert->initOwner(&stage_);
        dialog_ = alert;
        alert->show();
    }

    void EditorWindow::refreshHistory()
    {
        const CommandHistory& history = session_.studio().getHistory();
        std::vector<std::string> lines{"The scene as it was opened"};
        for (std::size_t i = 0; i < history.getCount(); ++i) { lines.push_back(history.getDescriptionAt(i) + (i < history.getCursor() ? "" : "  (undone)")); }
        replace(*history_, std::move(lines));
        const int now = static_cast<int>(history.getCursor());
        if (history_->getSelectionModel()->getSelectedIndex() != now)
        {
            history_->getSelectionModel()->clearAndSelect(now);
            history_->scrollTo(now);
        }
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
        for (const SceneIssue& issue : issues_) { lines.push_back((issue.entityName.empty() ? std::string{"Scene"} : issue.entityName) + ": " + issue.message); }
        for (const MissingReference& one : missing_)
        {
            const AssetRecord* asset = session_.studio().getAssets().find(one.assetId);
            lines.push_back(one.entityName + ": " + one.propertyName + (asset != nullptr ? " refers to '" + asset->sourcePath + "', whose file is gone" : " refers to an asset that the project has not got"));
        }
        for (const StudioProjectDiagnostic& one : projectIssues_) { if (one.severity != StudioProjectDiagnosticSeverity::Information) lines.push_back("Project: " + one.message + (one.remedy.empty() ? "" : " " + one.remedy)); }
        const std::string title = lines.empty() ? "Problems" : "Problems (" + std::to_string(lines.size()) + ")";
        dock_.setTitle("problems", title);
        replace(*problems_, std::move(lines));
        const std::vector<std::string> log = session_.game().buildProcess().readLogTail(400);
        const std::size_t before = static_cast<std::size_t>(buildLog_->getItems().size());
        replace(*buildLog_, log);
        if (!log.empty() && log.size() != before) { buildLog_->scrollTo(static_cast<int>(log.size()) - 1); }
        // A failed build shows itself; nothing else takes the panel the user is looking at.
        if (session_.game().state() == GameWorkflow::State::Idle && session_.game().lastBuildSucceeded() == false && found.errorCount() > 0)
        {
            dock_.select("problems");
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

    void EditorWindow::close()
    {
        if ((session_.isModified() || code_.isModified()) && dialog_ != nullptr && dialog_->isShowing()) { return; }
        whenSaved([this] { if (onQuit) { onQuit(); } });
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
            session_.giveUpChanges();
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
        dock_.showLayout(code ? "code" : "scene");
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
        if (row >= static_cast<int>(entries.size()) && row < static_cast<int>(entries.size() + issues_.size()))
        {
            if (const Uuid id = issues_[static_cast<std::size_t>(row) - entries.size()].entityId; session_.scene().findEntity(id) != nullptr) { session_.select(id); }
            return;
        }
        if (const int at = row - static_cast<int>(entries.size() + issues_.size()); at >= 0 && at < static_cast<int>(missing_.size()))
        {
            session_.select(missing_[static_cast<std::size_t>(at)].entityId);
            return;
        }
        if (row < 0 || static_cast<std::size_t>(row) >= entries.size()) { return; }
        const BuildDiagnostic& entry = entries[static_cast<std::size_t>(row)];
        if (entry.file.empty()) { return; }
        openCode(entry.file, TextPosition{static_cast<std::size_t>(std::max(entry.line, 1) - 1), static_cast<std::size_t>(std::max(entry.column, 1) - 1)});
    }

    void EditorWindow::fillProblemMenu()
    {
        const int at = problems_->getSelectionModel()->getSelectedIndex() - static_cast<int>(session_.game().diagnostics().entries.size() + issues_.size());
        const bool is = at >= 0 && at < static_cast<int>(missing_.size());
        const Uuid asset = is ? missing_[static_cast<std::size_t>(at)].assetId : Uuid{};
        std::vector<MenuItemPtr> items;
        for (const RelinkCandidate& candidate : is ? session_.candidatesFor(asset) : std::vector<RelinkCandidate>{})
        {
            items.push_back(menuItem("Use '" + candidate.path + "' (" + candidate.reason + ")", "relink/" + candidate.path, "", [this, asset, candidate] { later([this, asset, candidate] { (void)session_.relink(asset, candidate); }); }));
        }
        auto clear = menuItem("Refer to Nothing", "clear-reference", "", [this, asset] { later([this, asset] { (void)session_.replaceReferences(asset, {}); }); });
        clear->setDisable(!is);
        items.push_back(clear);
        problemMenu_->getItems().setAll(items);
    }

    // --- files ------------------------------------------------------------------------------------

    void EditorWindow::save(std::function<void()> then)
    {
        if (!saveCode()) { return; }
        // While code is written, a scene that has not changed is left alone, one without a file above all.
        if (coding_ && !session_.isModified()) { if (then) { then(); } return; }
        if (session_.studio().getScenePath().empty()) { saveAs(std::move(then)); return; }
        if (session_.save()) { if (then) { then(); } }
        else if (session_.studio().isSceneChangedOutside()) { askWhichToKeep(std::move(then)); }
        else { tell("The scene was not saved.", session_.log().entries().empty() ? std::string{} : session_.log().entries().back().message); }
    }

    void EditorWindow::askWhichToKeep(std::function<void()> then)
    {
        static const ButtonType kMine{"Overwrite the File", ButtonBar::ButtonData::YES};
        static const ButtonType kTheirs{"Load the File", ButtonBar::ButtonData::NO};
        auto alert = std::make_shared<Alert>(Alert::AlertType::CONFIRMATION, "Another program, or another Studio, has written it since it was opened here. Overwriting loses what is in the file; loading it loses the changes made here.",
                                             std::vector<ButtonType>{kMine, kTheirs, ButtonType::CANCEL});
        alert->setHeaderText("The scene's file has changed. Which one is to stay?");
        alert->initOwner(&stage_);
        alert->setOnHidden([this, then = std::move(then), raw = alert.get()](DialogEvent&) {
            const std::optional<ButtonType> answer = raw->getResult();
            if (answer == kMine)
            {
                later([this, then] {
                    if (!session_.save({}, true)) { tell("The scene was not saved.", session_.log().entries().empty() ? std::string{} : session_.log().entries().back().message); }
                    else if (then) { then(); }
                });
            }
            else if (answer == kTheirs)
            {
                later([this, then] {
                    session_.giveUpChanges();
                    if (session_.openScene(session_.studio().getScenePath()) && then) { then(); }
                });
            }
        });
        dialog_ = alert;
        alert->show();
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

    void EditorWindow::makePackage(StudioBuildKind kind)
    {
        if (!saveCode()) { return; }
        dock_.select("build");
        (void)session_.game().package(kind);
    }

    void EditorWindow::savePicture()
    {
        if (!session_.studio().hasProject() || !onSavePicture) { return; }
        const std::filesystem::path directory = std::filesystem::path{session_.studio().getProject().getRootPath()} / "Captures";
        std::error_code failed;
        std::filesystem::create_directories(directory, failed);
        std::filesystem::path path;
        for (int number = 1; path.empty() || std::filesystem::exists(path, failed); ++number) { path = directory / (session_.scene().getName() + "-" + std::to_string(number) + ".png"); }
        // Of the game while it runs, else of the view.
        if (const auto state = session_.game().state(); state == GameWorkflow::State::Playing || state == GameWorkflow::State::Paused)
        {
            (void)session_.game().send(StudioMessage::makeScreenshot(path.string()));
            return;
        }
        if (const std::string problem = onSavePicture(path.string()); !problem.empty()) { tell("The picture was not saved.", problem); return; }
        session_.studio().log(LogSeverity::Info, "Saved the picture " + path.string() + ".");
    }

    void EditorWindow::compareRenderers()
    {
        if (!session_.game().isAvailable() && !session_.game().isScenesOnly()) { tell("The renderers were not compared.", "Only a game on the CNA gameplay runtime can be told which renderer to use."); return; }
        if (!saveCode() || comparison_.isRunning() || session_.game().state() != GameWorkflow::State::Idle) { return; }
        save([this] {
            dock_.select("build");
            compareAfterBuild_ = session_.game().isScenesOnly() || session_.game().build();
        });
    }

    void EditorWindow::showComparison()
    {
        const auto shown = [](const ImageBuffer& picture) {
            auto view = std::make_shared<scene::image::ImageView>(std::make_shared<scene::image::Image>(picture.width, picture.height, picture.pixels));
            view->setFitWidth(380);
            view->setPreserveRatio(true);
            return view;
        };
        auto grid = std::make_shared<scene::layout::GridPane>();
        grid->setId("comparison");
        grid->setHgap(8);
        grid->setVgap(6);
        int row = 0;
        const std::vector<RendererComparison::Entry>& entries = comparison_.entries();
        for (const RendererComparison::Entry& entry : entries)
        {
            std::string text = entry.renderer;
            if (!entry.problem.empty()) { text += ": " + entry.problem; }
            else if (row == 0) { text += ", which the others are held against"; }
            else if (!entry.difference.comparable) { text += ": " + entry.difference.incomparableReason; }
            else if (entry.difference.matches()) { text += ": the same picture"; }
            else
            {
                std::ostringstream share;
                share << std::fixed << std::setprecision(2) << entry.difference.getDifferingFraction() * 100.0;
                text += ": " + share.str() + " % of the points differ, by " + std::to_string(entry.difference.maxChannelDelta) + " of 255 at most";
            }
            session_.studio().log(entry.problem.empty() ? LogSeverity::Info : LogSeverity::Error, "Comparison: " + text + ".");
            grid->add(std::make_shared<Label>(text), 0, row * 2, 2, 1);
            if (!entry.picture.isEmpty()) { grid->add(shown(entry.picture), 0, row * 2 + 1); }
            if (!entry.differencePicture.isEmpty() && !entry.difference.matches()) { grid->add(shown(entry.differencePicture), 1, row * 2 + 1); }
            ++row;
        }
        auto dialog = std::make_shared<Dialog<ButtonType>>();
        dialog->setTitle("Renderers");
        dialog->getDialogPane()->setContent(grid);
        dialog->getDialogPane()->getButtonTypes().setAll(ButtonType::CLOSE);
        dialog->initOwner(&stage_);
        dialog_ = dialog;
        dialog->show();
    }

    void EditorWindow::showDiagnostics()
    {
        const StudioContext& studio = session_.studio();
        std::ostringstream text;
        text << "CNA Studio " << CNA_STUDIO_VERSION << ", compiled with "
#if defined(__clang__)
             << "Clang "
#elif defined(__GNUC__)
             << "GCC "
#endif
             << __VERSION__ << "\n";
#if defined(__linux__)
        std::ifstream release{"/etc/os-release"};
        for (std::string line; std::getline(release, line);) { if (line.starts_with("PRETTY_NAME=")) { text << "System: " << line.substr(12) << "\n"; } }
#endif
        text << "Processors: " << std::thread::hardware_concurrency() << "\n";
        text << "Renderer: " << renderer << "; this build has";
        for (const std::string& name : renderers) { text << " " << name; }
        text << "\nWindow: " << scene_->getWidth() << " x " << scene_->getHeight() << ", interface " << session_.preferences().uiScale * 100.0f << " %\n";
        text << "View: " << viewStatus_->getText() << "\n";
        if (const auto language = studio.getLanguage(); language != nullptr)
        {
            const StudioToolchainReport tools = language->probeToolchain(session_.preferences().cmakePath);
            text << "Build tool: " << (tools.toolchainPath.empty() ? "not found" : tools.toolchainPath) << "\n";
            text << "Game SDK: " << (tools.gameplaySdk.empty() ? "not found" : tools.gameplaySdk) << "\n";
        }
        if (studio.hasProject())
        {
            text << "Project: " << studio.getProject().getName() << ", scene " << session_.scene().getName() << " with " << session_.scene().getEntities().size() << " entities\n";
            const std::optional<bool> built = session_.game().lastBuildSucceeded();
            text << "Last build: " << (!built ? "none" : *built ? "succeeded" : "failed") << "\n";
            if (!session_.game().lastFailure().empty()) { text << "Last game: " << session_.game().lastFailure() << "\n"; }
        }
        auto area = std::make_shared<TextArea>(text.str());
        area->setId("diagnostics-text");
        takeMouse(area);
        area->setEditable(false);
        area->setPrefWidth(620);
        area->setPrefHeight(260);
        const ButtonType copy{"Copy", ButtonBar::ButtonData::LEFT};
        auto dialog = std::make_shared<Dialog<ButtonType>>();
        dialog->setTitle("Diagnostics");
        dialog->getDialogPane()->setContent(area);
        dialog->getDialogPane()->getButtonTypes().setAll(copy, ButtonType::CLOSE);
        dialog->initOwner(&stage_);
        dialog->setOnHidden([raw = dialog.get(), copy, all = text.str()](DialogEvent&) {
            if (raw->getResult() == copy) { scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString(all)); }
        });
        dialog_ = dialog;
        dialog->show();
    }

    void EditorWindow::openExternally()
    {
        if (!session_.studio().hasProject() || !saveCode()) { return; }
        const CodeFile* file = coding_ ? code_.active() : nullptr;
        const std::string problem = session_.openInExternalEditor(file != nullptr ? file->path : std::string{}, file != nullptr ? static_cast<int>(file->cursor.caret().line) + 1 : 0);
        if (!problem.empty()) { tell("The external editor did not start.", problem + "\nIt is set in Edit > Preferences."); }
    }

    void EditorWindow::editPreferences()
    {
        const StudioPreferences now = session_.preferences();
        auto scale = std::make_shared<ComboBox<std::string>>();
        scale->setId("pref-scale");
        std::set<int> steps{75, 100, 125, 150, 175, 200, 250, 300, static_cast<int>(std::lround(now.uiScale * 100.0f))};
        for (const int step : steps) { scale->getItems().add(std::to_string(step) + " %"); }
        scale->setValue(std::to_string(std::lround(now.uiScale * 100.0f)) + " %");
        const auto field = [](const std::string& id, const std::string& value, const std::string& prompt) {
            auto made = std::make_shared<TextField>(value);
            made->setId(id);
            made->setPromptText(prompt);
            made->setPrefColumnCount(24);
            return made;
        };
        auto theme = std::make_shared<ComboBox<std::string>>();
        theme->setId("pref-theme");
        theme->getItems().addAll("Dark", "Light");
        theme->setValue(now.theme == "light" ? "Light" : "Dark");
        auto style = std::make_shared<ComboBox<std::string>>();
        style->setId("pref-navigation");
        style->getItems().addAll("CNA Studio", "Maya", "Blender");
        style->setValue(style->getItems().get(static_cast<int>(now.navigation)));
        auto speed = std::make_shared<ComboBox<std::string>>();
        speed->setId("pref-speed");
        std::set<int> speeds{25, 50, 100, 200, 400, static_cast<int>(std::lround(now.cameraSpeed * 100.0f))};
        for (const int step : speeds) { speed->getItems().add(std::to_string(step) + " %"); }
        speed->setValue(std::to_string(std::lround(now.cameraSpeed * 100.0f)) + " %");
        auto invert = std::make_shared<CheckBox>("Turning the wheel up moves away");
        invert->setId("pref-invert");
        invert->setSelected(now.invertZoom);
        auto external = field("pref-editor", now.externalEditor, "found by itself, or a program");
        auto jobs = field("pref-jobs", now.buildJobs == 0 ? "" : std::to_string(now.buildJobs), "3");
        auto rescue = field("pref-autosave", std::to_string(now.autosaveSeconds), "0 keeps no copies");
        auto reopen = std::make_shared<CheckBox>("Open the last project when Studio starts");
        reopen->setId("pref-reopen");
        reopen->setSelected(now.reopenLastProject);

        auto grid = std::make_shared<scene::layout::GridPane>();
        grid->setHgap(8);
        grid->setVgap(8);
        grid->addRow(0, std::make_shared<Label>("Size of the interface"), scale);
        grid->addRow(1, std::make_shared<Label>("External editor"), external);
        grid->addRow(2, std::make_shared<Label>("Files compiled at once"), jobs);
        grid->addRow(3, std::make_shared<Label>("Seconds between rescue copies"), rescue);
        grid->addRow(4, std::make_shared<Label>("Colours"), theme);
        grid->addRow(5, std::make_shared<Label>("Mouse in the 3D view as in"), style);
        grid->addRow(6, std::make_shared<Label>("Speed of flying"), speed);
        grid->add(invert, 0, 7, 2, 1);
        grid->add(reopen, 0, 8, 2, 1);

        auto dialog = std::make_shared<Dialog<ButtonType>>();
        dialog->setTitle("Preferences");
        dialog->getDialogPane()->setContent(grid);
        dialog->getDialogPane()->getButtonTypes().setAll(ButtonType::OK, ButtonType::CANCEL);
        dialog->initOwner(&stage_);
        dialog->setOnHidden([this, now, scale, theme, style, speed, invert, external, jobs, rescue, reopen, raw = dialog.get()](DialogEvent&) {
            if (raw->getResult() != ButtonType::OK) { return; }
            StudioPreferences next = now;
            next.uiScale = static_cast<float>(std::atoi(scale->getValue().c_str())) / 100.0f;
            next.externalEditor = external->getText();
            next.buildJobs = std::atoi(jobs->getText().c_str());
            next.autosaveSeconds = std::atoi(rescue->getText().c_str());
            next.reopenLastProject = reopen->isSelected();
            next.theme = theme->getValue() == "Light" ? "light" : "dark";
            next.navigation = static_cast<StudioNavigationStyle>(std::max(style->getSelectionModel()->getSelectedIndex(), 0));
            next.cameraSpeed = static_cast<float>(std::atoi(speed->getValue().c_str())) / 100.0f;
            next.invertZoom = invert->isSelected();
            later([this, next] {
                if (const std::string problem = session_.setPreferences(next); !problem.empty()) { tell("The preferences were not kept.", problem); }
                applyTheme();
            });
        });
        dialog_ = dialog;
        dialog->show();
    }

    void EditorWindow::openRecent(const std::string& path)
    {
        whenSaved([this, path] {
            if (!session_.openProject(path)) { tell("The project was not opened.", session_.log().entries().back().message); }
        });
    }

    void EditorWindow::askName(const std::string& title, const std::string& question, const std::string& name, std::function<void(const std::string&)> done)
    {
        auto dialog = std::make_shared<TextInputDialog>(name);
        dialog->setTitle(title);
        dialog->setHeaderText("");
        dialog->setContentText(question);
        dialog->getEditor()->setId("name");
        dialog->initOwner(&stage_);
        dialog->setOnHidden([this, done = std::move(done), raw = dialog.get()](DialogEvent&) {
            if (const std::optional<std::string> answer = raw->getResult()) { later([done, answer = *answer] { done(answer); }); }
        });
        dialog_ = dialog;
        dialog->show();
    }

    void EditorWindow::importAssets(const std::string& folder)
    {
        if (!session_.studio().hasProject()) { return; }
        chooser_.setTitle("Import files");
        chooser_.getExtensionFilters().setAll(stage::FileChooser::ExtensionFilter("All files", "*.*"));
        chooser_.showOpenMultipleDialog(&stage_, [this, folder](std::vector<std::filesystem::path> paths) {
            std::vector<std::string> names;
            for (const std::filesystem::path& path : paths) { names.push_back(path.string()); }
            if (!names.empty()) { (void)session_.importFiles(names, folder); }
        });
    }

    bool EditorWindow::dropAsset(const scene::input::DragEvent& event, const std::optional<StudioVector2>& at, const Uuid& onto)
    {
        std::vector<Uuid> assets;
        if (event.getDragboard().hasFiles())
        {
            std::vector<std::string> paths;
            for (const std::filesystem::path& path : event.getDragboard().getFiles()) { paths.push_back(path.string()); }
            assets = session_.importFiles(paths, assetPane_.folder());
        }
        else if (const Uuid asset = draggedThing(event, "asset"); asset.isValid()) { assets.push_back(asset); }
        bool done = false;
        for (const Uuid& asset : assets)
        {
            const AssetRecord* record = session_.studio().getAssets().find(asset);
            if (record == nullptr) { continue; }
            if (record->type == AssetType::Material)
            {
                const Uuid target = at ? view_.pick(*at) : onto;
                if (session_.assignMaterial(target, asset)) { done = true; }
                else { session_.studio().log(LogSeverity::Warning, "Drop a material onto a mesh or a model."); }
                continue;
            }
            // Below a parent the place is counted from it, so there it begins at the parent itself.
            const StudioVector3 place = at ? view_.placeAt(*at) : onto.isValid() ? StudioVector3{} : view_.placeForNew();
            done = session_.placeAsset(asset, place, onto).isValid() || done;
        }
        return done;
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

    void EditorWindow::adoptGameplay()
    {
        if (!session_.game().isScenesOnly()) { return; }
        whenSaved([this] {
            static const ButtonType kChange{"Make It a Game"};
            auto alert = std::make_shared<Alert>(Alert::AlertType::CONFIRMATION, "The project gets the files a game with C++ behaviours is built with. Scenes and assets stay as they are. "
                                                                                 "A CMakeLists.txt or Source/Main.cpp that is there now stays beside the new one, with .studio-1.0 after its name. Studio 1.0 can no longer build the project.",
                                                 std::vector<ButtonType>{kChange, ButtonType::CANCEL});
            alert->setHeaderText("Make this project a C++ game?");
            alert->initOwner(&stage_);
            alert->setOnHidden([this, raw = alert.get()](DialogEvent&) {
                if (raw->getResult() != kChange) { return; }
                later([this] {
                    const std::string project = session_.studio().getProject().getFilePath(), scene = session_.studio().getScenePath();
                    if (const std::string problem = session_.game().adoptGameplay(); !problem.empty()) { tell("The project was not changed.", problem); return; }
                    if (session_.openProject(project) && !scene.empty()) { (void)session_.openScene(scene); }
                });
            });
            dialog_ = alert;
            alert->show();
        });
    }

    void EditorWindow::newBehaviour()
    {
        if (session_.game().isScenesOnly()) { adoptGameplay(); return; }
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

    void EditorWindow::debug()
    {
        if (session_.game().state() != GameWorkflow::State::Idle || !saveCode()) { return; }
        dock_.select(session_.game().debug() ? "build" : "console");
    }

    void EditorWindow::restart()
    {
        // Code that cannot be saved leaves the running game alone.
        if (!saveCode()) { return; }
        const bool debugged = session_.game().debugger().isActive();
        session_.game().stop();
        if (debugged) { debug(); } else { playOrResume(); }
    }

    void EditorWindow::playOrResume()
    {
        if (session_.game().debugger().isHalted()) { session_.game().debugger().resume(); return; }
        if (session_.game().state() == GameWorkflow::State::Paused) { (void)session_.game().setPaused(false); return; }
        if (!saveCode()) { return; }
        if (session_.game().play()) { dock_.select(session_.game().isScenesOnly() ? "console" : "build"); }
        else { dock_.select("console"); }
    }
}
