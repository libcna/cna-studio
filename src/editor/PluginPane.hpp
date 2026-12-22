// SPDX-License-Identifier: MS-PL
#pragma once

#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <CNAUI/scene/layout/VBox.hpp>

#include "CNA/Studio/Plugins/PluginExtensions.hpp"

namespace CNA::Studio::Editor
{
    /**
     * @brief A panel a plugin draws, in the plugin interface of Studio 1.0, shown with CNAUI's nodes.
     *
     * The plugin describes its panel anew every time; the nodes stay as long as it describes the same
     * ones, and only take over new texts and values. What the user does with a node is what the plugin
     * gets as its answer the next time.
     *
     * Not here: pictures, whose textures belonged to the 1.0 interface, and dragging, context menus
     * and keys, for which StudioUi's own answers of "nothing happened" hold.
     */
    class PluginPane final : public StudioUi
    {
    public:
        PluginPane(PluginPanel panel, StudioContext& context);

        [[nodiscard]] const std::shared_ptr<cnaui::scene::Node>& node() const { return node_; }
        /** @brief Has the plugin draw, ten times a second and at once after the user did something. */
        void update();

        [[nodiscard]] const char* getBackendName() const override { return "CNAUI"; }
        [[nodiscard]] bool isRunning() const override { return true; }
        bool beginFrame() override { return true; }
        void endFrame() override {}
        void beginDockSpace() override {}
        void endDockSpace() override {}
        bool beginPanel(const std::string&, DockSide) override { return true; }
        void endPanel() override {}
        void text(const std::string& value) override;
        bool button(const std::string& label) override;
        bool checkbox(const std::string& label, bool& value) override;
        bool propertyField(const std::string& label, PropertyValue& value, const std::vector<std::string>& enumOptions = {}, bool readOnly = false) override;
        UiTreeNodeResult treeNode(const Uuid& id, const std::string& label, bool selected, bool leaf) override { return treeNode(id.toString(), label, selected, leaf); }
        UiTreeNodeResult treeNode(const std::string& id, const std::string& label, bool selected, bool leaf) override;
        void treePop() override { if (depth_ > 0) { --depth_; } }
        UiTextFieldResult inputText(const std::string& id, std::string& text, bool takeFocus = false) override;
        bool beginMenu(const std::string&) override { return false; }
        void endMenu() override {}
        bool menuItem(const std::string&, const std::string& = {}, bool = true) override { return false; }
        void separator() override;
        void sameLine() override { beside_ = true; }
        void log(LogSeverity severity, const std::string& message) override;
        void setClipboardText(const std::string& text) override;

    private:
        enum class Kind { Text, Button, Check, Field, Choice, Branch, Input, Line };
        struct Item
        {
            Kind kind;
            std::string key, label;
            std::string value;
            std::vector<std::string> options;
            bool on = false;       ///< Checked, selected or open.
            bool fixed = false;    ///< Read-only; of a branch, without anything in it.
            bool beside = false;
            int depth = 0;
            std::shared_ptr<cnaui::scene::Node> node;
        };
        /** @brief What the user did with one node since it was last described. */
        struct Act { bool pressed = false, twice = false, committed = false; std::optional<bool> on; std::optional<std::string> text; };

        Item& describe(Kind kind, const std::string& label);
        [[nodiscard]] Act take(const std::string& key);
        void act(const std::string& key, const std::function<void(Act&)>& what);
        [[nodiscard]] bool isSameShape() const;
        void build();
        void refresh(const Item& item) const;

        PluginPanel panel_;
        StudioContext& context_;
        std::shared_ptr<cnaui::scene::layout::VBox> rows_;
        std::shared_ptr<cnaui::scene::Node> node_;
        std::vector<Item> items_, shown_;
        std::map<std::string, int> counts_;
        std::map<std::string, Act> acts_;
        std::set<std::string> open_;
        int depth_ = 0;
        bool beside_ = false, failed_ = false;
        bool filling_ = false;  ///< A value is put into a node; that is nothing the user did.
        std::chrono::steady_clock::time_point drawn_{};
    };
}
