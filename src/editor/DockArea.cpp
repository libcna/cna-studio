// SPDX-License-Identifier: MS-PL
#include "DockArea.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include <CNAUI/scene/control/ContextMenu.hpp>
#include <CNAUI/scene/control/Label.hpp>
#include <CNAUI/scene/control/Tab.hpp>

#include "Widgets.hpp"

namespace CNA::Studio::Editor
{
    using namespace cnaui;
    using namespace cnaui::scene::control;
    using namespace cnaui::scene::input;
    using scene::NodePtr;
    using scene::layout::StackPane;

    namespace
    {
        constexpr int kMiddle = -1;

        std::string draggedPanel(const DragEvent& event)
        {
            if (!event.getDragboard().hasString()) { return {}; }
            const std::string text = event.getDragboard().getString();
            return text.starts_with("panel:") ? text.substr(6) : std::string{};
        }

        /** @brief The side of an area whose outer quarter holds the point, or the middle. */
        int sideAt(double x, double y, double width, double height, bool pinned)
        {
            const double left = x / std::max(width, 1.0), top = y / std::max(height, 1.0);
            const double distance[] = {left, 1.0 - left, top, 1.0 - top};  // As in StudioDockSide.
            const int nearest = static_cast<int>(std::min_element(std::begin(distance), std::end(distance)) - std::begin(distance));
            return !pinned && distance[nearest] > 0.25 ? kMiddle : nearest;
        }
    }

    DockArea::DockArea(std::string path) : store_(std::move(path)), node_(std::make_shared<StackPane>()) { node_->setId("dock"); }

    DockArea::~DockArea() { (void)save(); }

    void DockArea::addPanel(const std::string& id, const std::string& title, NodePtr content)
    {
        order_.push_back(id);
        panels_[id] = {title, std::move(content), nullptr};
    }

    void DockArea::setTitle(const std::string& id, const std::string& title)
    {
        Panel& panel = panels_.at(id);
        if (panel.title == title) { return; }
        panel.title = title;
        if (panel.label != nullptr) { panel.label->setText(title); }
    }

    bool DockArea::adopt(Layout& layout, StudioDockTree tree) const
    {
        for (const std::string& id : tree.panels()) { if (!panels_.contains(id)) { (void)tree.removePanel(id); } }
        const StudioDockNodeId place = tree.findPanel(layout.main);
        // The main panel is alone in its place, and nothing floats.
        if (place == kInvalidDockNode || tree.node(place).panels.size() != 1 || !tree.floating().empty() || !tree.isWellFormed()) { return false; }
        layout.tree = std::move(tree);
        return true;
    }

    void DockArea::addLayout(const std::string& name, const std::string& mainPanel, StudioDockTree initial)
    {
        Layout layout;
        layout.main = mainPanel;
        layout.initial = initial;
        layout.tree = std::move(initial);
        for (const StudioNamedLayout& stored : store_.load().named)
        {
            std::string problem;
            if (stored.name != name) { continue; }
            StudioDockTree tree = StudioDockTree::fromJson(stored.layout, &problem);
            if (problem.empty()) { (void)adopt(layout, std::move(tree)); }
        }
        layout.saved = Json::write(layout.tree.toJson(), false);
        layouts_[name] = std::move(layout);
    }

    void DockArea::showLayout(const std::string& name)
    {
        if (current_ == name) { return; }
        readBack();
        current_ = name;
        rebuild();
    }

    std::vector<std::pair<std::string, std::string>> DockArea::panels() const
    {
        std::vector<std::pair<std::string, std::string>> found;
        for (const std::string& id : order_)
        {
            const bool main = std::any_of(layouts_.begin(), layouts_.end(), [&](const auto& one) { return one.second.main == id; });
            if (!main) { found.emplace_back(id, panels_.at(id).title); }
        }
        return found;
    }

    bool DockArea::isShown(const std::string& id) const { return !current_.empty() && tree().findPanel(id) != kInvalidDockNode; }

    void DockArea::setShown(const std::string& id, bool shown)
    {
        if (current_.empty() || isShown(id) == shown) { return; }
        readBack();
        if (!shown) { (void)tree().removePanel(id); rebuild(); return; }
        // Beside the panels it began with, or where it began, or below everything.
        const StudioDockTree& initial = layouts_.at(current_).initial;
        const StudioDockNodeId home = initial.findPanel(id);
        StudioDockNodeId place = kInvalidDockNode;
        if (home != kInvalidDockNode)
        {
            for (const std::string& other : initial.node(home).panels) { if (place == kInvalidDockNode) { place = tree().findPanel(other); } }
        }
        if (place == kInvalidDockNode)
        {
            StudioDockSide side = StudioDockSide::Bottom;
            if (home != kInvalidDockNode && home != initial.root())
            {
                const StudioDockNode& above = initial.node(initial.node(home).parent);
                const bool first = above.first == home;
                side = above.orientation == StudioDockOrientation::Horizontal ? (first ? StudioDockSide::Left : StudioDockSide::Right) : (first ? StudioDockSide::Top : StudioDockSide::Bottom);
            }
            place = tree().split(tree().findPanel(layouts_.at(current_).main), side, 0.25f);
        }
        (void)tree().addPanel(place, id);
        (void)tree().activatePanel(id);
        rebuild();
    }

    void DockArea::select(const std::string& id)
    {
        if (!isShown(id)) { return; }
        const StudioDockNodeId leaf = tree().findPanel(id);
        const auto shown = tabs_.find(leaf);
        const auto& panels = tree().node(leaf).panels;
        const auto at = std::find(panels.begin(), panels.end(), id);
        if (shown != tabs_.end() && at != panels.end()) { shown->second->getSelectionModel()->select(static_cast<int>(at - panels.begin())); }
    }

    void DockArea::reset()
    {
        if (current_.empty()) { return; }
        Layout& layout = layouts_.at(current_);
        layout.tree = layout.initial;
        rebuild();
    }

    void DockArea::move(const std::string& panel, StudioDockNodeId leaf, int side)
    {
        readBack();
        StudioDockTree& now = tree();
        if (!now.isLive(leaf) || !now.node(leaf).isLeaf()) { return; }
        if (side == kMiddle) { if (!now.movePanel(panel, leaf)) { return; } }
        else
        {
            // Beside itself there is nothing to divide.
            if (now.node(leaf).panels.size() == 1 && now.node(leaf).panels.front() == panel) { return; }
            const StudioDockNodeId fresh = now.split(leaf, static_cast<StudioDockSide>(side), 0.3f);
            (void)now.movePanel(panel, fresh);
        }
        (void)now.activatePanel(panel);
        rebuild();
    }

    // --- nodes ------------------------------------------------------------------------------------

    void DockArea::takeDown()
    {
        // A panel's node has one parent, so it leaves the old one before it is given to another.
        for (const auto& [id, pane] : tabs_) { for (const TabPtr& tab : pane->getTabs().asVector()) { tab->setContent(nullptr); } }
        for (const auto& [id, pane] : splits_) { pane->getItems().clear(); }
        node_->getChildren().clear();
        for (auto& [id, panel] : panels_) { panel.label = nullptr; }
        tabs_.clear();
        splits_.clear();
        main_ = nullptr;
    }

    void DockArea::rebuild()
    {
        if (main_ != nullptr) { main_->getChildren().clear(); }
        takeDown();
        node_->getChildren().add(build(tree().root()));
    }

    void DockArea::readBack()
    {
        if (current_.empty()) { return; }
        for (const auto& [id, pane] : splits_)
        {
            const std::vector<double> at = pane->getDividerPositions();
            // Before the first layout there is nothing to read, and what was set still holds.
            if (!at.empty() && pane->getWidth() > 0.0 && std::isfinite(at.front())) { tree().node(id).fraction = static_cast<float>(std::clamp(at.front(), 0.05, 0.95)); }
        }
        for (const auto& [id, pane] : tabs_)
        {
            const int front = pane->getSelectionModel()->getSelectedIndex();
            if (front >= 0) { tree().node(id).activePanel = static_cast<std::size_t>(front); }
        }
    }

    bool DockArea::holdsMain(StudioDockNodeId id) const
    {
        for (StudioDockNodeId at = tree().findPanel(layouts_.at(current_).main); at != kInvalidDockNode; at = tree().node(at).parent) { if (at == id) { return true; } }
        return false;
    }

    NodePtr DockArea::build(StudioDockNodeId id)
    {
        const StudioDockNode& node = tree().node(id);
        if (node.isLeaf()) { return buildLeaf(id); }
        auto pane = std::make_shared<SplitPane>(build(node.first), build(node.second));
        pane->setOrientation(node.orientation == StudioDockOrientation::Horizontal ? geometry::Orientation::HORIZONTAL : geometry::Orientation::VERTICAL);
        pane->setDividerPositions(node.fraction);
        // What a larger window gives goes to the main panel.
        const bool first = holdsMain(node.first), second = holdsMain(node.second);
        if (first || second) { SplitPane::setResizableWithParent(*pane->getItems().get(first ? 1 : 0), false); }
        splits_[id] = pane;
        return pane;
    }

    NodePtr DockArea::buildLeaf(StudioDockNodeId id)
    {
        const StudioDockNode& node = tree().node(id);
        const bool pinned = node.panels.size() == 1 && node.panels.front() == layouts_.at(current_).main;
        auto place = std::make_shared<StackPane>();
        if (pinned)
        {
            place->getChildren().add(panels_.at(node.panels.front()).content);
            main_ = place;
        }
        else
        {
            auto pane = std::make_shared<TabPane>();
            pane->setTabClosingPolicy(TabPane::TabClosingPolicy::UNAVAILABLE);
            pane->setMinSize(60, 40);
            for (const std::string& name : node.panels)
            {
                Panel& panel = panels_.at(name);
                panel.label = styled(std::make_shared<Label>(panel.title), "dock-title");
                panel.label->setId("panel/" + name);
                auto tab = std::make_shared<Tab>("", panel.content);
                tab->setGraphic(panel.label);
                pane->getTabs().add(tab);
            }
            if (node.activePanel < node.panels.size()) { pane->getSelectionModel()->select(static_cast<int>(node.activePanel)); }
            // A tab does not take part in events itself, so its pane looks which one is meant.
            const auto tabUnder = [this, panels = node.panels](const PointerEvent& event) {
                for (const std::string& name : panels)
                {
                    const std::shared_ptr<Label> label = panels_.at(name).label;
                    if (label == nullptr) { continue; }
                    const geometry::Bounds area = label->localToScene(label->getLayoutBounds());
                    if (event.getSceneX() >= area.getMinX() - 8 && event.getSceneX() <= area.getMaxX() + 8 && event.getSceneY() >= area.getMinY() - 5 && event.getSceneY() <= area.getMaxY() + 5) { return name; }
                }
                return std::string{};
            };
            pane->setOnDragDetected([raw = pane.get(), tabUnder](MouseEvent& event) {
                const std::string name = tabUnder(event);
                if (name.empty()) { return; }
                raw->startDragAndDrop(TransferMode::MOVE).setContent(ClipboardContent().putString("panel:" + name));
                event.consume();
            });
            pane->setOnContextMenuRequested([this, raw = pane.get(), tabUnder](ContextMenuEvent& event) {
                const std::string name = tabUnder(event);
                if (name.empty()) { return; }
                menu_ = std::make_shared<ContextMenu>(menuItem("Hide " + panels_.at(name).title, "hide-panel", "", [this, name] { later_.push_back([this, name] { setShown(name, false); }); }),
                                                      menuItem("Reset Layout", "", "", [this] { later_.push_back([this] { reset(); }); }));
                menu_->show(*raw, event.getScreenX(), event.getScreenY());
                event.consume();
            });
            place->getChildren().add(pane);
            tabs_[id] = pane;
        }

        // Shows where the panel will be. Filters, because what lies below has drops of its own.
        auto mark = styled(std::make_shared<scene::layout::Region>(), "dock-mark");
        mark->setMouseTransparent(true);
        mark->setManaged(false);
        mark->setVisible(false);
        place->getChildren().add(mark);
        const auto sideOf = [raw = place.get(), pinned](const DragEvent& event) {
            const geometry::Point2D at = raw->sceneToLocal(event.getSceneX(), event.getSceneY());
            return sideAt(at.getX(), at.getY(), raw->getWidth(), raw->getHeight(), pinned);
        };
        (void)place->addEventFilter(DragEvent::DRAG_OVER, [raw = place.get(), mark = mark.get(), sideOf](DragEvent& event) {
            if (draggedPanel(event).empty()) { return; }
            const double width = raw->getWidth(), height = raw->getHeight();
            const int side = sideOf(event);
            const auto is = [side](StudioDockSide one) { return side == static_cast<int>(one); };
            const double w = is(StudioDockSide::Left) || is(StudioDockSide::Right) ? width * 0.3 : width;
            const double h = is(StudioDockSide::Top) || is(StudioDockSide::Bottom) ? height * 0.3 : height;
            mark->resizeRelocate(is(StudioDockSide::Right) ? width - w : 0.0, is(StudioDockSide::Bottom) ? height - h : 0.0, w, h);
            mark->setVisible(true);
            event.acceptTransferModes(TransferMode::MOVE);
            event.consume();
        });
        (void)place->addEventFilter(DragEvent::DRAG_EXITED, [mark = mark.get()](DragEvent&) { mark->setVisible(false); });
        (void)place->addEventFilter(DragEvent::DRAG_DROPPED, [this, id, sideOf, mark = mark.get()](DragEvent& event) {
            const std::string panel = draggedPanel(event);
            mark->setVisible(false);
            if (panel.empty()) { return; }
            later_.push_back([this, id, panel, side = sideOf(event)] { move(panel, id, side); });
            event.setDropCompleted(true);
            event.consume();
        });
        return place;
    }

    // --- keeping ----------------------------------------------------------------------------------

    namespace
    {
        /** @brief Told from the arrangements in use, whose names have no colon. */
        std::string keptAs(const std::string& layout, const std::string& name) { return layout + ": " + name; }
    }

    std::vector<std::string> DockArea::kept() const
    {
        std::vector<std::string> names;
        const std::string start = keptAs(current_, {});
        for (const StudioNamedLayout& stored : store_.load().named) { if (stored.name.starts_with(start)) { names.push_back(stored.name.substr(start.size())); } }
        return names;
    }

    std::string DockArea::keep(const std::string& name)
    {
        readBack();
        std::string problem;
        if (StudioWorkspaceStore::sanitizeName(name).empty()) { return "It needs a name."; }
        if (!store_.saveNamed(keptAs(current_, name), tree().toJson(), &problem) && problem.empty()) { problem = "It could not be written."; }
        return problem;
    }

    void DockArea::recall(const std::string& name)
    {
        for (const StudioNamedLayout& stored : store_.load().named)
        {
            std::string problem;
            if (stored.name != keptAs(current_, name)) { continue; }
            StudioDockTree tree = StudioDockTree::fromJson(stored.layout, &problem);
            if (problem.empty() && adopt(layouts_.at(current_), std::move(tree))) { rebuild(); }
        }
    }

    void DockArea::forget(const std::string& name) { (void)store_.removeNamed(keptAs(current_, name)); }

    void DockArea::update()
    {
        for (const std::function<void()>& action : std::exchange(later_, {})) { action(); }
        const auto now = std::chrono::steady_clock::now();
        if (now - checked_ < std::chrono::seconds{2}) { return; }
        checked_ = now;
        (void)save();
    }

    std::string DockArea::save()
    {
        readBack();
        std::string problem;
        for (auto& [name, layout] : layouts_)
        {
            const JsonValue json = layout.tree.toJson();
            std::string text = Json::write(json, false);
            if (text == layout.saved || store_.getPath().empty()) { continue; }
            if (store_.saveNamed(name, json, &problem)) { layout.saved = std::move(text); }
        }
        return problem;
    }
}
