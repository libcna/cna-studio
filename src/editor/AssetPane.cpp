// SPDX-License-Identifier: MS-PL
#include "AssetPane.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>

#include <CNAUI/scene/control/Button.hpp>
#include <CNAUI/scene/control/Label.hpp>
#include <CNAUI/scene/control/SplitPane.hpp>
#include <CNAUI/scene/control/ToggleButton.hpp>
#include <CNAUI/scene/control/Tooltip.hpp>
#include <CNAUI/scene/image/ImageView.hpp>
#include <CNAUI/scene/layout/BorderPane.hpp>
#include <CNAUI/scene/layout/Pane.hpp>
#include <CNAUI/scene/layout/StackPane.hpp>

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Assets/AssetDependencies.hpp"
#include "Widgets.hpp"

namespace fs = std::filesystem;

namespace CNA::Studio::Editor
{
    using namespace cnaui;
    using namespace cnaui::scene::control;
    using namespace cnaui::scene::input;
    using scene::layout::HBox;
    using scene::layout::StackPane;

    namespace
    {
        constexpr double kIcon = 26, kLargeIcon = 88;
        constexpr const char* kAll = "This folder";
        constexpr const char* kFavourites = "Favourites";
        constexpr const char* kRecent = "Used last";
        constexpr AssetType kKinds[] = {AssetType::Texture2D, AssetType::Model, AssetType::Material, AssetType::Prefab, AssetType::Scene, AssetType::SoundEffect, AssetType::Song, AssetType::SpriteFont, AssetType::Font, AssetType::EnvironmentMap};

        void showDrop(scene::Node& node, bool over) { node.pseudoClassStateChanged(css::PseudoClass::getPseudoClass("drop"), over); }

        bool contains(const std::string& text, const std::string& part)
        {
            const auto same = [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); };
            return std::search(text.begin(), text.end(), part.begin(), part.end(), same) != text.end();
        }

        std::string letters(const AssetRow& row)
        {
            if (row.isFolder()) { return "\u25B8"; }
            switch (row.type)
            {
                case AssetType::Texture2D: return "Tx";
                case AssetType::Model: return "3D";
                case AssetType::Scene: return "Sc";
                case AssetType::Prefab: return "Pf";
                case AssetType::Material: return "Mt";
                case AssetType::EnvironmentMap: return "Sk";
                case AssetType::SoundEffect:
                case AssetType::Song: return "Au";
                case AssetType::SpriteFont:
                case AssetType::Font: return "Aa";
                default: return "\u00b7";
            }
        }

        class FolderCell final : public TreeCell<FolderRow>
        {
        public:
            explicit FolderCell(std::function<bool(const DragEvent&, const std::string&)> drop)
            {
                setOnDragOver([this](DragEvent& event) {
                    if (!isEmpty() && (event.getDragboard().hasFiles() || draggedThing(event, "asset").isValid()))
                    {
                        event.acceptTransferModes(TransferMode::COPY, TransferMode::MOVE);
                        showDrop(*this, true);
                    }
                    event.consume();
                });
                setOnDragExited([this](DragEvent&) { showDrop(*this, false); });
                setOnDragDropped([this, drop = std::move(drop)](DragEvent& event) {
                    event.setDropCompleted(!isEmpty() && drop(event, getItem().path));
                    event.consume();
                });
            }

        protected:
            void updateItem(const FolderRow& row, bool empty) override
            {
                TreeCell::updateItem(row, empty);
                showItem(row, empty);
            }
        };
    }

    class AssetCell final : public ListCell<AssetRow>
    {
    public:
        explicit AssetCell(AssetPane& pane)
            : pane_(&pane), letters_(styled(std::make_shared<Label>(), "asset-letters")), picture_(std::make_shared<scene::image::ImageView>()),
              name_(std::make_shared<Label>()), kind_(styled(std::make_shared<Label>(), "hint"))
        {
            picture_->setPreserveRatio(true);
            auto icon = std::make_shared<StackPane>(letters_, picture_);
            icon_ = icon;
            setLarge(pane.large_);
            grow(name_);
            kind_->setMinWidth(scene::layout::Region::USE_PREF_SIZE);
            line_ = std::make_shared<HBox>(8, icon, name_, kind_);
            line_->setAlignment(geometry::Pos::CENTER_LEFT);
            pane.cells_.insert(this);

            setOnDragDetected([this](MouseEvent& event) {
                if (isEmpty() || !getItem().id.isValid()) { return; }
                startDragAndDrop(TransferMode::COPY, TransferMode::MOVE).setContent(ClipboardContent().putString("asset:" + getItem().id.toString()));
                event.consume();
            });
        }
        ~AssetCell() override { if (pane_ != nullptr) { pane_->cells_.erase(this); } }
        void leave() { pane_ = nullptr; }
        void setLarge(bool large)
        {
            const double size = large ? kLargeIcon : kIcon;
            picture_->setFitWidth(size);
            picture_->setFitHeight(size);
            icon_->setMinSize(size, size);
            icon_->setMaxSize(size, size);
        }

        void showPicture(const std::shared_ptr<scene::image::Image>& image)
        {
            if (picture_->getImage() == image) { return; }
            picture_->setImage(image);
            letters_->setVisible(image == nullptr);
        }

    protected:
        void updateItem(const AssetRow& row, bool empty) override
        {
            ListCell::updateItem(row, empty);
            setText("");
            setGraphic(empty ? nullptr : line_);
            pseudoClassStateChanged(css::PseudoClass::getPseudoClass("missing"), !empty && row.missing);
            if (empty) { return; }
            letters_->setText(letters(row));
            name_->setText(row.favourite ? row.name + "  *" : row.name);
            kind_->setText(row.missing ? "missing" : row.isFolder() ? "" : toString(row.type));
            showPicture(nullptr);
        }

    private:
        AssetPane* pane_;
        std::shared_ptr<Label> letters_;
        std::shared_ptr<scene::image::ImageView> picture_;
        std::shared_ptr<Label> name_, kind_;
        std::shared_ptr<HBox> line_;
        std::shared_ptr<StackPane> icon_;
    };

    AssetPane::AssetPane(EditorSession& session)
        : session_(session), folders_(std::make_shared<TreeView<FolderRow>>()), list_(std::make_shared<ListView<AssetRow>>()), search_(std::make_shared<TextField>())
    {
        folders_->setId("asset-folders");
        folders_->setFixedCellSize(24);
        folders_->setRoot(std::make_shared<FolderItem>(FolderRow{}));
        folders_->setShowRoot(false);
        folders_->setCellFactory([this](TreeView<FolderRow>&) {
            return std::make_shared<FolderCell>([this](const DragEvent& event, const std::string& folder) { return dropInto(event, folder); });
        });
        subscriptions_.emplace_back(folders_->getSelectionModel()->getSelectedIndices().subscribe([this] {
            const auto& rows = folders_->getSelectionModel()->getSelectedIndices().asVector();
            const auto item = rows.empty() ? nullptr : folders_->getTreeItem(rows.front());
            if (!syncing_ && item != nullptr) { showFolder(item->getValue().path); }
        }));

        list_->setId("assets");
        list_->setFixedCellSize(30);
        list_->setPlaceholder(std::make_shared<Label>("Nothing is here. Drop files, or use Import."));
        list_->setCellFactory([this](ListView<AssetRow>&) { return std::make_shared<AssetCell>(*this); });
        subscriptions_.emplace_back(list_->getSelectionModel()->getSelectedIndices().subscribe([this] {
            if (!syncing_ && !pressed_) { takeSelection(); }
        }));
        (void)list_->addEventFilter(MouseEvent::MOUSE_PRESSED, [this](MouseEvent& event) { pressed_ = event.getButton() == MouseButton::PRIMARY; });
        (void)list_->addEventFilter(MouseEvent::MOUSE_RELEASED, [this](MouseEvent&) { if (std::exchange(pressed_, false)) { takeSelection(); } });
        (void)list_->addEventFilter(DragEvent::DRAG_DONE, [this](DragEvent&) { pressed_ = false; refreshSelection(); });
        list_->setOnMouseClicked([this](MouseEvent& event) {
            if (event.getButton() == MouseButton::PRIMARY && event.getClickCount() == 2) { open(selected()); }
        });
        list_->setOnKeyPressed([this](KeyEvent& event) {
            switch (event.getCode())
            {
                case KeyCode::ENTER: open(selected()); break;
                case KeyCode::F2: rename(); break;
                case KeyCode::DELETE: remove(); break;
                default: return;
            }
            event.consume();
        });
        list_->setOnDragOver([](DragEvent& event) {
            if (event.getDragboard().hasFiles()) { event.acceptTransferModes(TransferMode::COPY); }
            event.consume();
        });
        list_->setOnDragDropped([this](DragEvent& event) { event.setDropCompleted(dropInto(event, folder_)); event.consume(); });
        menu_ = makeMenu();
        list_->setContextMenu(menu_);
        which_ = std::make_shared<ComboBox<std::string>>();
        which_->setId("asset-which");
        which_->getItems().addAll(kAll, kFavourites, kRecent);
        for (const AssetType kind : kKinds) { which_->getItems().add(toString(kind)); }
        which_->setValue(kAll);
        order_ = std::make_shared<ComboBox<std::string>>();
        order_->setId("asset-order");
        order_->getItems().addAll("By name", "By kind", "Newest first", "Largest first");
        order_->setValue("By name");
        for (const auto& choice : {which_, order_}) { subscriptions_.emplace_back(choice->valueProperty().subscribe([this] { listChanged_ = true; })); }
        auto large = std::make_shared<ToggleButton>("Large");
        large->setId("asset-large");
        large->setTooltip(std::make_shared<Tooltip>("Large pictures"));
        large->setOnAction([this, raw = large.get()](event::ActionEvent&) { setLarge(raw->isSelected()); });

        search_->setId("asset-search");
        search_->setPromptText("Search assets");
        grow(search_);
        subscriptions_.emplace_back(search_->textProperty().subscribe([this] { listChanged_ = true; }));
        const auto button = [](const std::string& text, const std::string& id, const std::string& tip, std::function<void()> action) {
            auto made = std::make_shared<Button>(text);
            made->setId(id);
            made->setTooltip(std::make_shared<Tooltip>(tip));
            made->setOnAction([action = std::move(action)](event::ActionEvent&) { action(); });
            return made;
        };
        auto head = styled(std::make_shared<HBox>(4, search_, which_, order_, large, button("Import\u2026", "asset-import", "Copy files into this folder", [this] { if (onImport) { onImport(); } }),
                                                  button("New Material", "asset-new-material", "Create a material in this folder", [this] { (void)session_.createMaterial(folder_); })),
                           "panel-head");
        head->setAlignment(geometry::Pos::CENTER_LEFT);
        auto right = std::make_shared<scene::layout::BorderPane>();
        right->setTop(head);
        right->setCenter(list_);
        auto split = std::make_shared<SplitPane>(folders_, right);
        split->setDividerPositions(0.2);
        SplitPane::setResizableWithParent(*split->getItems().get(0), false);
        node_ = split;
    }

    AssetPane::~AssetPane()
    {
        for (AssetCell* cell : cells_) { cell->leave(); }
        jobs_.cancelAll();
    }

    void AssetPane::setLarge(bool large)
    {
        large_ = large;
        for (AssetCell* cell : cells_) { cell->setLarge(large); }
        list_->setFixedCellSize(large ? kLargeIcon + 6 : 30);
    }

    std::shared_ptr<ContextMenu> AssetPane::makeMenu()
    {
        favouriteItem_ = menuItem("Favourite", "asset-favourite", "", [this] { session_.toggleFavourite(selected().id); });
        startItem_ = menuItem("Begin the Game with This Scene", "asset-start", "", [this] { if (selected().type == AssetType::Scene) { (void)session_.setStartScene(selected().path); } });
        skyItem_ = menuItem("Make a Sky of It", "asset-sky", "", [this] { (void)session_.createSky(selected().id); });
        const auto line = [] { return std::make_shared<SeparatorMenuItem>(); };
        return std::make_shared<ContextMenu>(menuItem("Open or Place", "asset-open", "", [this] { open(selected()); }),
                                             menuItem("Rename\u2026", "asset-rename", "", [this] { rename(); }),
                                             menuItem("Duplicate", "asset-duplicate", "", [this] { if (selected().id.isValid()) { (void)session_.duplicateAsset(selected().id); } }),
                                             menuItem("Delete", "asset-delete", "", [this] { remove(); }), line(), favouriteItem_, startItem_, skyItem_,
                                             menuItem("Show in File Manager", "asset-reveal", "", [this] { (void)session_.reveal(selected().path.empty() ? folder_ : selected().path); }),
                                             menuItem("Read the File Again", "asset-reimport", "", [this] { session_.reimport(selected().id); }), line(),
                                             menuItem("New Material", "asset-menu-material", "", [this] { (void)session_.createMaterial(folder_); }),
                                             menuItem("New Folder\u2026", "asset-new-folder", "", [this] { newFolder(); }),
                                             menuItem("Import\u2026", "asset-menu-import", "", [this] { if (onImport) { onImport(); } }));
    }

    AssetRow AssetPane::selected() const
    {
        const auto& chosen = list_->getSelectionModel()->getSelectedIndices().asVector();
        const int index = chosen.empty() ? -1 : chosen.front();
        return index >= 0 && index < list_->getItems().size() ? list_->getItems().get(index) : AssetRow{};
    }

    void AssetPane::takeSelection()
    {
        const AssetRow row = selected();
        startItem_->setDisable(row.type != AssetType::Scene || !row.id.isValid());
        skyItem_->setDisable(row.type != AssetType::Texture2D || !row.id.isValid());
        if (row.id.isValid()) { session_.selectAsset(row.id); }
    }

    void AssetPane::open(const AssetRow& row)
    {
        if (row.isFolder()) { showFolder(row.path); return; }
        if (!row.id.isValid()) { return; }
        if (row.type == AssetType::Scene) { if (onOpenScene) { onOpenScene(row.path); } }
        else if (row.type != AssetType::Material && onPlace) { onPlace(row.id); }
    }

    void AssetPane::rename()
    {
        const AssetRow row = selected();
        if (row.path.empty() || !onAskName) { return; }
        onAskName(row.isFolder() ? "New name of the folder:" : "New name of the asset:", row.name, [this, row](const std::string& name) {
            if (!row.isFolder()) { (void)session_.renameAsset(row.id, name); return; }
            (void)session_.moveFolder(row.path, row.path.substr(0, row.path.rfind('/') + 1) + name);
        });
    }

    void AssetPane::remove()
    {
        const AssetRow row = selected();
        if (!row.id.isValid()) { return; }
        const std::vector<AssetUsage> uses = session_.usesOf(row.id);
        const auto go = [this, id = row.id] { (void)session_.deleteAsset(id); };
        if (uses.empty() || !onConfirm) { go(); return; }
        std::string text;
        for (std::size_t i = 0; i < uses.size() && i < 6; ++i) { text += uses[i].describe() + "\n"; }
        if (uses.size() > 6) { text += "and " + std::to_string(uses.size() - 6) + " more"; }
        onConfirm("'" + row.name + "' is used. Delete it?", text, go);
    }

    void AssetPane::newFolder()
    {
        if (!onAskName) { return; }
        onAskName("Name of the folder:", "New Folder", [this](const std::string& name) {
            if (name.empty() || name.find_first_of("/\\") != std::string::npos || name.starts_with(".")) { session_.studio().log(LogSeverity::Error, "'" + name + "' cannot be the name of a folder."); return; }
            std::error_code code;
            fs::create_directories(session_.studio().getAssets().resolvePath(folder_ + "/" + name), code);
            if (code) { session_.studio().log(LogSeverity::Error, "The folder could not be created: " + code.message()); return; }
            seen_ = 0;
        });
    }

    bool AssetPane::dropInto(const DragEvent& event, const std::string& folder)
    {
        if (event.getDragboard().hasFiles())
        {
            std::vector<std::string> paths;
            for (const fs::path& path : event.getDragboard().getFiles()) { paths.push_back(path.string()); }
            return !session_.importFiles(paths, folder).empty();
        }
        const Uuid asset = draggedThing(event, "asset");
        return asset.isValid() && session_.moveAsset(asset, folder);
    }

    void AssetPane::showFolder(const std::string& folder)
    {
        if (folder == folder_) { return; }
        folder_ = folder;
        listChanged_ = true;
    }

    void AssetPane::update()
    {
        const StudioContext& studio = session_.studio();
        const std::string project = studio.hasProject() ? studio.getProject().getRootPath() : std::string{};
        if (project != seenProject_)
        {
            seenProject_ = project;
            folder_ = studio.hasProject() ? studio.getProject().getAssetDirectory() : std::string{};
            pictures_.clear();
            thumbnails_.invalidate();
            seen_ = 0;
        }
        if (seen_ != session_.assetRevision())
        {
            seen_ = session_.assetRevision();
            refreshFolders();
            listChanged_ = true;
        }
        if (seenAsset_ != studio.getSelectedAsset())
        {
            seenAsset_ = studio.getSelectedAsset();
            // An asset that something else selected, such as a new material, is brought into view.
            const AssetRecord* record = studio.getAssets().find(seenAsset_);
            if (record != nullptr && selected().id != seenAsset_) { search_->setText(""); which_->setValue(kAll); showFolder(record->sourcePath.substr(0, record->sourcePath.rfind('/'))); }
            refreshList();
            refreshSelection();
        }
        // Not while the button is down: the new list would select again what the session still has.
        else if (listChanged_ && !pressed_) { refreshList(); refreshSelection(); }
        refreshPictures();
    }

    void AssetPane::refreshFolders()
    {
        std::set<std::string> paths;
        if (!seenProject_.empty())
        {
            const std::string top = session_.studio().getProject().getAssetDirectory();
            paths.insert(top);
            for (const std::string& path : session_.studio().getAssets().getFolderPaths()) { paths.insert(path); }
            // Folders that hold nothing yet are known to the disk only.
            const fs::path root = session_.studio().getAssets().resolvePath(top);
            std::error_code code;
            for (fs::recursive_directory_iterator it{root, fs::directory_options::skip_permission_denied, code}, end; !code && it != end; it.increment(code))
            {
                std::error_code other;
                if (!it->is_directory(other)) { continue; }
                if (it->path().filename().string().starts_with(".")) { it.disable_recursion_pending(); continue; }
                paths.insert(top + "/" + it->path().lexically_relative(root).generic_string());
            }
        }
        std::vector<std::string> known;
        for (const auto& [path, item] : items_) { known.push_back(path); }
        if (std::equal(known.begin(), known.end(), paths.begin(), paths.end())) { return; }

        syncing_ = true;
        const auto before = std::exchange(items_, {});
        folders_->getRoot()->getChildren().clear();
        for (const std::string& path : paths)
        {
            const auto old = before.find(path);
            auto item = std::make_shared<FolderItem>(FolderRow{path});
            const std::size_t slash = path.rfind('/');
            const auto above = slash == std::string::npos ? items_.end() : items_.find(path.substr(0, slash));
            item->setExpanded(old != before.end() ? old->second->isExpanded() : above == items_.end());
            (above == items_.end() ? folders_->getRoot() : above->second)->getChildren().add(item);
            items_[path] = item;
        }
        if (!paths.contains(folder_)) { folder_ = paths.empty() ? std::string{} : *paths.begin(); }
        syncing_ = false;
    }

    void AssetPane::refreshList()
    {
        listChanged_ = false;
        const std::string wanted = search_->getText(), which = which_->getValue();
        const StudioAssetShortcuts& shortcuts = session_.shortcuts();
        std::vector<AssetRow> rows;
        // Whatever is not one folder's is looked for in all of them.
        const bool everywhere = !wanted.empty() || which != kAll;
        if (!everywhere)
        {
            for (const auto& [path, item] : items_)
            {
                if (path.size() > folder_.size() && path.starts_with(folder_ + "/") && path.find('/', folder_.size() + 1) == std::string::npos)
                {
                    rows.push_back({{}, path, path.substr(folder_.size() + 1), AssetType::Unknown, false});
                }
            }
        }
        for (const auto& [path, id] : session_.studio().getAssets().getPathIndex())
        {
            const std::size_t slash = path.rfind('/');
            const std::string name = path.substr(slash + 1);
            if (name.starts_with(".")) { continue; }
            const bool here = everywhere ? contains(name, wanted) : slash != std::string::npos && path.compare(0, slash, folder_) == 0;
            const AssetRecord* record = here ? session_.studio().getAssets().find(id) : nullptr;
            if (record == nullptr) { continue; }
            if (which == kFavourites ? !shortcuts.isFavourite(id) : which == kRecent ? std::ranges::find(shortcuts.recent, id) == shortcuts.recent.end() : which != kAll && which != toString(record->type)) { continue; }
            rows.push_back({id, path, name, record->type, !record->sourcePresent, shortcuts.isFavourite(id)});
        }
        const auto record = [this](const AssetRow& row) { return session_.studio().getAssets().find(row.id); };
        const std::string order = order_->getValue();
        const auto sort = [&](const auto& before) { std::ranges::stable_sort(rows, [&](const AssetRow& a, const AssetRow& b) { return a.isFolder() || b.isFolder() ? a.isFolder() && !b.isFolder() : before(a, b); }); };
        if (which == kRecent)
        {
            // The one used last comes first, whatever the order chosen for the rest.
            sort([&](const AssetRow& a, const AssetRow& b) { return std::ranges::find(shortcuts.recent, a.id) < std::ranges::find(shortcuts.recent, b.id); });
        }
        else if (order == "By kind") { sort([](const AssetRow& a, const AssetRow& b) { return std::string{toString(a.type)} < toString(b.type); }); }
        else if (order == "Newest first") { sort([&](const AssetRow& a, const AssetRow& b) { return record(a)->sourceModifiedTime > record(b)->sourceModifiedTime; }); }
        else if (order == "Largest first") { sort([&](const AssetRow& a, const AssetRow& b) { return record(a)->sourceSize > record(b)->sourceSize; }); }
        syncing_ = true;
        if (list_->getItems().asVector() != rows) { list_->getItems().setAll(rows); }
        if (const auto item = items_.find(folder_); item != items_.end())
        {
            for (auto above = item->second->getParent(); above != nullptr; above = above->getParent()) { above->setExpanded(true); }
            if (const int row = folders_->getRow(item->second); row >= 0) { folders_->getSelectionModel()->clearAndSelect(row); }
        }
        syncing_ = false;
    }

    void AssetPane::refreshSelection()
    {
        syncing_ = true;
        const auto& rows = list_->getItems();
        int row = -1;
        for (int i = 0; i < rows.size() && seenAsset_.isValid(); ++i) { if (rows.get(i).id == seenAsset_) { row = i; break; } }
        if (row >= 0) { if (list_->getSelectionModel()->getSelectedIndex() != row) { list_->getSelectionModel()->clearAndSelect(row); list_->scrollTo(row); } }
        else { list_->getSelectionModel()->clearSelection(); }
        syncing_ = false;
    }

    void AssetPane::refreshPictures()
    {
        std::vector<Uuid> wanted;
        for (const AssetCell* cell : cells_)
        {
            if (!cell->isEmpty() && cell->getItem().type == AssetType::Texture2D && !cell->getItem().missing) { wanted.push_back(cell->getItem().id); }
        }
        std::sort(wanted.begin(), wanted.end());
        wanted.erase(std::unique(wanted.begin(), wanted.end()), wanted.end());
        if (wanted != wanted_) { wanted_ = wanted; thumbnails_.setWanted(std::move(wanted)); }
        (void)jobs_.drain();
        (void)thumbnails_.pump(jobs_, session_.studio().getAssets());
        for (AssetCell* cell : cells_)
        {
            if (cell->isEmpty() || cell->getItem().type != AssetType::Texture2D) { continue; }
            const StudioThumbnail* small = thumbnails_.find(cell->getItem().id);
            if (small == nullptr || small->isEmpty()) { continue; }
            Picture& picture = pictures_[cell->getItem().id];
            if (picture.image == nullptr || picture.key != small->key)
            {
                picture = {small->key, std::make_shared<scene::image::Image>(static_cast<int>(small->width), static_cast<int>(small->height), small->pixels)};
            }
            cell->showPicture(picture.image);
        }
        // Pictures are remade in a moment, so a few hundred are kept and no more.
        if (pictures_.size() > StudioThumbnailCache::kMaximumEntries) { std::erase_if(pictures_, [this](const auto& one) { return !std::binary_search(wanted_.begin(), wanted_.end(), one.first); }); }
    }
}
