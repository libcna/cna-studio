// SPDX-License-Identifier: MS-PL
#include "PluginPane.hpp"

#include <algorithm>
#include <utility>

#include <CNAUI/scene/control/Button.hpp>
#include <CNAUI/scene/control/CheckBox.hpp>
#include <CNAUI/scene/control/ComboBox.hpp>
#include <CNAUI/scene/control/Label.hpp>
#include <CNAUI/scene/control/ScrollPane.hpp>
#include <CNAUI/scene/control/Separator.hpp>
#include <CNAUI/scene/control/TextField.hpp>
#include <CNAUI/scene/input/Clipboard.hpp>
#include <CNAUI/scene/layout/HBox.hpp>

#include "CNA/Studio/Core/Json.hpp"
#include "CNA/Studio/StudioContext.hpp"

namespace CNA::Studio::Editor
{
    using namespace cnaui;
    using namespace cnaui::scene::control;
    using scene::layout::HBox;
    using scene::layout::Priority;

    namespace
    {
        constexpr std::chrono::milliseconds kEvery{100};

        /** @brief Names and texts as they are, everything else as in a scene's file. */
        std::string textOf(const PropertyValue& value)
        {
            const JsonValue json = value.toJson();
            return json.getType() == JsonType::String ? json.asString() : Json::write(json, false);
        }
        std::optional<PropertyValue> valueOf(const std::string& text, PropertyType type)
        {
            if (type == PropertyType::String || type == PropertyType::Enum || type == PropertyType::Color) { return PropertyValue::fromJson(JsonValue{text}, type); }
            const JsonParseResult read = Json::parse(text);
            if (!read.succeeded) { return PropertyValue::defaultOf(type).toJson().getType() == JsonType::String ? std::optional{PropertyValue::fromJson(JsonValue{text}, type)} : std::nullopt; }
            if (read.value.getType() != PropertyValue::defaultOf(type).toJson().getType()) { return std::nullopt; }
            return PropertyValue::fromJson(read.value, type);
        }
    }

    PluginPane::PluginPane(PluginPanel panel, StudioContext& context) : panel_(std::move(panel)), context_(context), rows_(std::make_shared<scene::layout::VBox>(4))
    {
        rows_->setPadding(geometry::Insets(8));
        auto scroll = std::make_shared<ScrollPane>(rows_);
        scroll->setId("plugin-panel");
        scroll->setFitToWidth(true);
        node_ = scroll;
    }

    void PluginPane::update()
    {
        const auto now = std::chrono::steady_clock::now();
        if (failed_ || !panel_.draw || (acts_.empty() && now - drawn_ < kEvery)) { return; }
        drawn_ = now;
        items_.clear();
        counts_.clear();
        depth_ = 0;
        beside_ = false;
        try { panel_.draw(*this, context_); }
        catch (const std::exception& error)
        {
            // Once: a panel that fails would fail ten times a second.
            failed_ = true;
            context_.log(LogSeverity::Error, "The panel '" + panel_.title + "' of the plugin '" + panel_.ownerId + "' failed: " + error.what());
            items_.clear();
            describe(Kind::Text, "This panel failed. The Console says why.");
        }
        acts_.clear();  // Also of nodes that are no longer described.
        if (!isSameShape()) { build(); return; }
        for (std::size_t i = 0; i < items_.size(); ++i)
        {
            items_[i].node = shown_[i].node;
            if (items_[i].value != shown_[i].value || items_[i].on != shown_[i].on || items_[i].label != shown_[i].label) { filling_ = true; refresh(items_[i]); filling_ = false; }
        }
        shown_ = std::move(items_);
    }

    PluginPane::Item& PluginPane::describe(Kind kind, const std::string& label)
    {
        Item item;
        item.kind = kind;
        item.label = label;
        // A text is told by its place, so that a number that counts keeps its node.
        const std::string name = std::to_string(static_cast<int>(kind)) + "/" + (kind == Kind::Text ? std::string{} : label);
        item.key = name + "/" + std::to_string(counts_[name]++);
        item.beside = std::exchange(beside_, false) && !items_.empty();
        item.depth = depth_;
        return items_.emplace_back(std::move(item));
    }

    PluginPane::Act PluginPane::take(const std::string& key)
    {
        const auto found = acts_.find(key);
        return found == acts_.end() ? Act{} : std::exchange(found->second, {});
    }

    void PluginPane::act(const std::string& key, const std::function<void(Act&)>& what)
    {
        if (!filling_) { what(acts_[key]); }
    }

    void PluginPane::text(const std::string& value) { (void)describe(Kind::Text, value); }
    void PluginPane::separator() { (void)describe(Kind::Line, {}); }
    bool PluginPane::button(const std::string& label) { return take(describe(Kind::Button, label).key).pressed; }

    bool PluginPane::checkbox(const std::string& label, bool& value)
    {
        Item& item = describe(Kind::Check, label);
        const std::optional<bool> on = take(item.key).on;
        const bool changed = on.has_value() && *on != value;
        if (changed) { value = *on; }
        item.on = value;
        return changed;
    }

    bool PluginPane::propertyField(const std::string& label, PropertyValue& value, const std::vector<std::string>& enumOptions, bool readOnly)
    {
        const PropertyType type = value.getType();
        if (type == PropertyType::Boolean && !readOnly)
        {
            bool on = value.get<bool>();
            if (!checkbox(label, on)) { return false; }
            value = PropertyValue{on};
            return true;
        }
        Item& item = describe(type == PropertyType::Enum && !enumOptions.empty() && !readOnly ? Kind::Choice : Kind::Field, label);
        item.options = enumOptions;
        item.fixed = readOnly;
        const std::string before = textOf(value);
        bool changed = false;
        if (const std::optional<std::string> typed = take(item.key).text; typed && *typed != before)
        {
            if (const std::optional<PropertyValue> read = valueOf(*typed, type)) { value = *read; changed = true; }
            // What is not understood does not stay in the field.
            else if (!shown_.empty()) { for (Item& old : shown_) { if (old.key == item.key) { old.value = *typed; } } }
        }
        item.value = textOf(value);
        return changed;
    }

    UiTreeNodeResult PluginPane::treeNode(const std::string& id, const std::string& label, bool selected, bool leaf)
    {
        Item& item = describe(Kind::Branch, label);
        item.key = "branch/" + id;
        item.on = selected;
        item.fixed = leaf;
        const Act done = take(item.key);
        if (done.on) { if (*done.on) { open_.insert(id); } else { open_.erase(id); } }
        UiTreeNodeResult result;
        result.expanded = !leaf && open_.contains(id);
        result.clicked = done.pressed;
        result.doubleClicked = done.twice;
        item.value = leaf ? "" : result.expanded ? "\u25be" : "\u25b8";
        if (result.expanded) { ++depth_; }
        return result;
    }

    UiTextFieldResult PluginPane::inputText(const std::string& id, std::string& text, bool takeFocus)
    {
        Item& item = describe(Kind::Input, id);
        const Act done = take(item.key);
        UiTextFieldResult result;
        result.changed = done.text.has_value() && *done.text != text;
        result.committed = done.committed;
        if (result.changed) { text = *done.text; }
        item.value = text;
        if (takeFocus) { for (const Item& old : shown_) { if (old.key == item.key && old.node != nullptr) { old.node->requestFocus(); } } }
        return result;
    }

    void PluginPane::log(LogSeverity severity, const std::string& message) { context_.log(severity, message); }
    void PluginPane::setClipboardText(const std::string& text) { scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString(text)); }

    bool PluginPane::isSameShape() const
    {
        return std::ranges::equal(items_, shown_, [](const Item& a, const Item& b) {
            return a.kind == b.kind && a.key == b.key && a.options == b.options && a.fixed == b.fixed && a.beside == b.beside && a.depth == b.depth;
        });
    }

    void PluginPane::refresh(const Item& item) const
    {
        switch (item.kind)
        {
            case Kind::Text: std::static_pointer_cast<Label>(item.node)->setText(item.label); break;
            case Kind::Check: std::static_pointer_cast<CheckBox>(item.node)->setSelected(item.on); break;
            case Kind::Choice: std::static_pointer_cast<ComboBox<std::string>>(item.node)->setValue(item.value); break;
            case Kind::Field:
            case Kind::Input:
            {
                const auto field = std::static_pointer_cast<TextField>(item.node);
                if (field->getText() != item.value) { field->setText(item.value); }
                break;
            }
            case Kind::Branch:
                std::static_pointer_cast<Label>(item.node)->setText((item.value.empty() ? std::string{"   "} : item.value + " ") + item.label);
                item.node->setStyle(item.on ? "-fx-font-weight: bold;" : "");
                break;
            case Kind::Button:
            case Kind::Line: break;
        }
    }

    void PluginPane::build()
    {
        filling_ = true;
        std::vector<scene::NodePtr> rows;
        std::shared_ptr<HBox> last;
        for (Item& item : items_)
        {
            const std::string key = item.key;
            scene::NodePtr whole;
            switch (item.kind)
            {
                case Kind::Text:
                {
                    auto label = std::make_shared<Label>(item.label);
                    label->setWrapText(true);
                    item.node = label;
                    break;
                }
                case Kind::Button:
                {
                    auto button = std::make_shared<Button>(item.label);
                    button->setMnemonicParsing(false);
                    button->setOnAction([this, key](event::ActionEvent&) { act(key, [](Act& done) { done.pressed = true; }); });
                    item.node = button;
                    break;
                }
                case Kind::Check:
                {
                    auto box = std::make_shared<CheckBox>(item.label);
                    box->setOnAction([this, key, raw = box.get()](event::ActionEvent&) { act(key, [raw](Act& done) { done.on = raw->isSelected(); }); });
                    item.node = box;
                    break;
                }
                case Kind::Choice:
                {
                    auto choice = std::make_shared<ComboBox<std::string>>();
                    choice->getItems().setAll(item.options);
                    choice->setOnAction([this, key, raw = choice.get()](event::ActionEvent&) { act(key, [raw](Act& done) { done.text = raw->getValue(); }); });
                    item.node = choice;
                    break;
                }
                case Kind::Field:
                case Kind::Input:
                {
                    auto field = std::make_shared<TextField>();
                    field->setEditable(!item.fixed);
                    const auto give = [this, key, raw = field.get()](bool committed) { act(key, [raw, committed](Act& done) { done.text = raw->getText(); done.committed = done.committed || committed; }); };
                    field->setOnAction([give](event::ActionEvent&) { give(true); });
                    // The plugin hears of a value when it is finished, of a text at every letter.
                    if (item.kind == Kind::Input) { field->textProperty().subscribe([give] { give(false); }); }
                    else { field->focusedProperty().subscribe([give, raw = field.get()] { if (!raw->isFocused()) { give(true); } }); }
                    item.node = field;
                    break;
                }
                case Kind::Branch:
                {
                    auto label = std::make_shared<Label>();
                    label->setOnMouseClicked([this, key, leaf = item.fixed, id = key.substr(7)](scene::input::MouseEvent& event) {
                        // On the arrow it opens, on the name it is chosen, as a tree does.
                        const bool arrow = !leaf && event.getX() < 14;
                        act(key, [&](Act& done) {
                            if (arrow) { done.on = !open_.contains(id); return; }
                            done.pressed = true;
                            done.twice = event.getClickCount() == 2;
                        });
                    });
                    item.node = label;
                    break;
                }
                case Kind::Line: item.node = std::make_shared<Separator>(); break;
            }
            refresh(item);
            whole = item.node;
            if ((item.kind == Kind::Field || item.kind == Kind::Choice) && !item.label.empty())
            {
                HBox::setHgrow(item.node, Priority::ALWAYS);
                auto name = std::make_shared<Label>(item.label);
                name->setMinWidth(90);
                whole = std::make_shared<HBox>(6, name, item.node);
            }
            if (item.beside && last != nullptr) { last->getChildren().add(whole); continue; }
            last = std::make_shared<HBox>(6, whole);
            last->setPadding(geometry::Insets(0, 0, 0, item.depth * 14.0));
            HBox::setHgrow(whole, Priority::ALWAYS);
            rows.push_back(last);
        }
        rows_->getChildren().setAll(rows);
        shown_ = std::move(items_);
        filling_ = false;
    }
}
