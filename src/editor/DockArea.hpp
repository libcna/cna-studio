// SPDX-License-Identifier: MS-PL
#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <CNAUI/scene/control/ContextMenu.hpp>
#include <CNAUI/scene/control/Label.hpp>
#include <CNAUI/scene/control/SplitPane.hpp>
#include <CNAUI/scene/control/TabPane.hpp>
#include <CNAUI/scene/input/DragEvent.hpp>
#include <CNAUI/scene/layout/BorderPane.hpp>
#include <CNAUI/scene/layout/StackPane.hpp>

#include "CNA/Studio/UiCore/StudioDockTree.hpp"
#include "CNA/Studio/UiCore/StudioWorkspaceStore.hpp"

namespace CNA::Studio::Editor
{
    /**
     * @brief The panels, arranged as the user wants them.
     *
     * A panel is moved by its tab: into the middle of another place it joins the tabs there, at an
     * edge it takes that side. There are several arrangements, each of all the panels round a main
     * panel of its own, which has no tab and always stays. They are kept in a file of the user's.
     *
     * StudioDockTree holds the arrangement; the nodes here only show it and are made anew when it
     * changes. The panels' own nodes live on.
     */
    class DockArea
    {
    public:
        /** @param path Where the arrangements are kept; empty keeps none. */
        explicit DockArea(std::string path);
        ~DockArea();

        [[nodiscard]] const std::shared_ptr<cnaui::scene::layout::StackPane>& node() const { return node_; }

        void addPanel(const std::string& id, const std::string& title, std::shared_ptr<cnaui::scene::Node> content);
        void setTitle(const std::string& id, const std::string& title);
        /** @param initial How it is arranged before the user changes anything. */
        void addLayout(const std::string& name, const std::string& mainPanel, StudioDockTree initial);
        void showLayout(const std::string& name);
        [[nodiscard]] const std::string& layout() const { return current_; }

        /** @brief Panels that can be hidden, with their titles. */
        [[nodiscard]] std::vector<std::pair<std::string, std::string>> panels() const;
        [[nodiscard]] bool isShown(const std::string& id) const;
        void setShown(const std::string& id, bool shown);
        /** @brief Lets the panel float over the others, where it can be moved and sized; Dock on it puts it back. */
        void lift(const std::string& id);
        [[nodiscard]] bool isFloating(const std::string& id) const { return !current_.empty() && tree().findFloatingPanel(id) != kInvalidFloatingDock; }
        /** @brief Brings the panel's tab to the front, if the panel is in this arrangement. */
        void select(const std::string& id);
        /** @brief This arrangement as it was in the beginning. */
        void reset();

        /** @brief Arrangements the user gave a name, for the one that is shown. */
        [[nodiscard]] std::vector<std::string> kept() const;
        /** @return What is wrong, or an empty string. */
        std::string keep(const std::string& name);
        void recall(const std::string& name);
        void forget(const std::string& name);

        /** @brief Writes what the user changed, now and then. Once per frame. */
        void update();
        /** @return What is wrong, or an empty string. */
        std::string save();

    private:
        struct Panel
        {
            std::string title;
            std::shared_ptr<cnaui::scene::Node> content;
            std::shared_ptr<cnaui::scene::control::Label> label;  ///< On its tab, while it has one.
        };
        struct Layout
        {
            std::string main;
            StudioDockTree tree, initial;
            std::string saved;
        };

        void rebuild();
        void takeDown();
        /** @brief Takes over where the user left the dividers and which tabs are in front. */
        void readBack();
        [[nodiscard]] std::shared_ptr<cnaui::scene::Node> build(StudioDockNodeId id);
        [[nodiscard]] std::shared_ptr<cnaui::scene::Node> buildLeaf(StudioDockNodeId id);
        [[nodiscard]] std::shared_ptr<cnaui::scene::layout::BorderPane> buildFloating(const std::string& panel);
        /** @brief Puts the floating panels where they were left, as far as they fit. */
        void placeFloating();
        [[nodiscard]] bool holdsMain(StudioDockNodeId id) const;
        /** @brief Makes a stored arrangement fit the panels there are. */
        [[nodiscard]] bool adopt(Layout& layout, StudioDockTree tree) const;
        void move(const std::string& panel, StudioDockNodeId leaf, int side);
        [[nodiscard]] StudioDockTree& tree() { return layouts_.at(current_).tree; }
        [[nodiscard]] const StudioDockTree& tree() const { return layouts_.at(current_).tree; }

        StudioWorkspaceStore store_;
        std::map<std::string, Panel> panels_;
        std::vector<std::string> order_;
        std::map<std::string, Layout> layouts_;
        std::string current_;
        std::shared_ptr<cnaui::scene::layout::StackPane> node_;
        std::map<StudioDockNodeId, std::shared_ptr<cnaui::scene::control::SplitPane>> splits_;
        std::map<StudioDockNodeId, std::shared_ptr<cnaui::scene::control::TabPane>> tabs_;
        std::shared_ptr<cnaui::scene::layout::Pane> above_;  ///< Holds the floating panels.
        std::map<std::string, std::shared_ptr<cnaui::scene::layout::BorderPane>> floating_;
        std::pair<double, double> grab_;  ///< Where the pointer took hold of the panel it moves or sizes.
        std::shared_ptr<cnaui::scene::layout::StackPane> main_;  ///< Holds the main panel.
        std::shared_ptr<cnaui::scene::control::ContextMenu> menu_;
        std::vector<std::function<void()>> later_;  ///< Nodes are not replaced while one of them handles an event.
        std::chrono::steady_clock::time_point checked_ = std::chrono::steady_clock::now();
    };
}
