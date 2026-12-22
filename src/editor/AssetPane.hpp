// SPDX-License-Identifier: MS-PL
#pragma once

#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include <CNAUI/scene/control/ComboBox.hpp>
#include <CNAUI/scene/control/ContextMenu.hpp>
#include <CNAUI/scene/control/ListView.hpp>
#include <CNAUI/scene/control/TextField.hpp>
#include <CNAUI/scene/control/TreeView.hpp>
#include <CNAUI/scene/image/Image.hpp>

#include "CNA/Studio/Assets/ThumbnailCache.hpp"
#include "CNA/Studio/Core/StudioJobs.hpp"
#include "CNA/Studio/Editor/EditorSession.hpp"

namespace CNA::Studio::Editor
{
    /** @brief A row of the asset list: an asset, or a folder when it has no identifier. */
    struct AssetRow
    {
        Uuid id;
        std::string path;
        std::string name;
        AssetType type = AssetType::Unknown;
        bool missing = false;
        bool favourite = false;
        [[nodiscard]] std::string toString() const { return name; }
        [[nodiscard]] bool isFolder() const { return !path.empty() && !id.isValid(); }
        friend bool operator==(const AssetRow&, const AssetRow&) = default;
    };

    struct FolderRow
    {
        std::string path;
        [[nodiscard]] std::string toString() const { return path.substr(path.rfind('/') + 1); }
        friend bool operator==(const FolderRow&, const FolderRow&) = default;
    };

    class AssetCell;

    /**
     * @brief The project's assets: its folders, what is in the one chosen, and a search through all of them.
     *
     * Assets are dragged from here into the picture, the scene's tree, a field of the Inspector or
     * another folder; files dragged here from other programs are copied into the project.
     */
    class AssetPane
    {
    public:
        explicit AssetPane(EditorSession& session);
        ~AssetPane();

        [[nodiscard]] const std::shared_ptr<cnaui::scene::Node>& node() const { return node_; }
        /** @brief Shows what changed, and the small pictures that are ready. Once per frame. */
        void update();
        [[nodiscard]] const std::string& folder() const { return folder_; }
        void showFolder(const std::string& folder);
        /** @brief Small pictures made so far. */
        [[nodiscard]] std::size_t pictureCount() const { return pictures_.size(); }

        std::function<void(const std::string& path)> onOpenScene;
        std::function<void(const Uuid& asset)> onPlace;
        /** @brief Asks for files of the computer to copy into the folder shown. */
        std::function<void()> onImport;
        /** @brief Asks for a name, then calls @p done with it. */
        std::function<void(const std::string& question, const std::string& name, std::function<void(const std::string&)> done)> onAskName;
        std::function<void(const std::string& question, const std::string& text, std::function<void()> go)> onConfirm;

    private:
        friend class AssetCell;
        using FolderItem = cnaui::scene::control::TreeItem<FolderRow>;

        void refreshFolders();
        void refreshList();
        void setLarge(bool large);
        void refreshSelection();
        void refreshPictures();
        void takeSelection();
        void open(const AssetRow& row);
        void rename();
        void remove();
        void newFolder();
        [[nodiscard]] AssetRow selected() const;
        [[nodiscard]] bool dropInto(const cnaui::scene::input::DragEvent& event, const std::string& folder);
        [[nodiscard]] std::shared_ptr<cnaui::scene::control::ContextMenu> makeMenu();

        EditorSession& session_;
        std::string folder_;
        std::shared_ptr<cnaui::scene::Node> node_;
        std::shared_ptr<cnaui::scene::control::TreeView<FolderRow>> folders_;
        std::map<std::string, std::shared_ptr<FolderItem>> items_;
        std::shared_ptr<cnaui::scene::control::ListView<AssetRow>> list_;
        std::shared_ptr<cnaui::scene::control::TextField> search_;
        std::shared_ptr<cnaui::scene::control::ComboBox<std::string>> which_, order_;
        std::shared_ptr<cnaui::scene::control::MenuItem> favouriteItem_, startItem_, skyItem_;
        std::shared_ptr<cnaui::scene::control::ContextMenu> menu_;
        bool large_ = false;
        std::vector<cnaui::util::ScopedSubscription> subscriptions_;

        std::set<AssetCell*> cells_;  ///< Those there are; what they show has its picture made.
        StudioJobSystem jobs_{StudioJobMode::Threaded, 1};
        StudioThumbnailCache thumbnails_;
        struct Picture { std::string key; std::shared_ptr<cnaui::scene::image::Image> image; };
        std::unordered_map<Uuid, Picture> pictures_;
        std::vector<Uuid> wanted_;

        std::uint64_t seen_ = 0;
        std::string seenProject_;
        Uuid seenAsset_;
        bool listChanged_ = true;
        bool pressed_ = false;  ///< A press may begin a drag, which must not change what the Inspector shows.
        bool syncing_ = false;
    };
}
