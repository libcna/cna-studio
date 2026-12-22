// SPDX-License-Identifier: MS-PL
#include "Inspector.hpp"

#include <algorithm>
#include <filesystem>
#include <cmath>
#include <map>

#include <CNAUI/scene/Cursor.hpp>
#include <CNAUI/scene/control/Button.hpp>
#include <CNAUI/scene/control/CheckBox.hpp>
#include <CNAUI/scene/control/ColorPicker.hpp>
#include <CNAUI/scene/control/ComboBox.hpp>
#include <CNAUI/scene/control/ContextMenu.hpp>
#include <CNAUI/scene/control/Label.hpp>
#include <CNAUI/scene/control/Menu.hpp>
#include <CNAUI/scene/control/MenuButton.hpp>
#include <CNAUI/scene/control/TextArea.hpp>
#include <CNAUI/scene/control/TextField.hpp>
#include <CNAUI/scene/control/Tooltip.hpp>
#include <CNAUI/scene/input/Clipboard.hpp>
#include <CNAUI/scene/layout/HBox.hpp>

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Core/Json.hpp"
#include "CNA/Studio/Core/NumberText.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/Scene/SceneTransform.hpp"
#include "Widgets.hpp"

namespace CNA::Studio::Editor
{
    using namespace cnaui;
    using namespace cnaui::scene::control;
    using scene::layout::HBox;
    using scene::layout::VBox;

    namespace
    {
        /** @brief A number that is typed, or dragged by its name. Handlers share it; it owns no node. */
        struct NumberField
        {
            TextField* text = nullptr;
            double value = 0.0;
            double low = 0.0, high = 0.0;
            bool whole = false;
            std::string shown;
            double dragFrom = 0.0, dragX = 0.0;
            std::function<void(double, bool)> commit;

            [[nodiscard]] double limited(double wanted) const
            {
                if (whole) { wanted = std::round(wanted); }
                return high > low ? std::clamp(wanted, low, high) : wanted;
            }
            [[nodiscard]] std::string textOf(double number) const
            {
                return whole ? std::to_string(static_cast<std::int64_t>(number)) : studioFormatFloat(static_cast<float>(number));
            }
            void show(double number)
            {
                value = number;
                const std::string now = textOf(number);
                // What is half typed is not overwritten.
                if (text->isFocused() && text->getText() != shown) { return; }
                if (now != text->getText()) { text->setText(now); }
                shown = now;
            }
            void typed()
            {
                if (text->getText() == shown) { return; }
                float number = 0.0f;
                std::int64_t integer = 0;
                const std::string written = text->getText();
                const bool good = whole ? studioParseInteger(written, integer) : studioParseFloat(written, number) && std::isfinite(number);
                shown = written;  // From here on the field may be told its value.
                if (!good) { show(value); return; }
                const double wanted = limited(whole ? static_cast<double>(integer) : static_cast<double>(number));
                show(wanted);
                commit(wanted, false);
            }
        };

        std::pair<std::shared_ptr<scene::Node>, std::shared_ptr<NumberField>> makeNumber(const std::string& name, const std::string& id, bool whole,
                                                                                         double low, double high, std::function<void(double, bool)> commit)
        {
            auto field = std::make_shared<NumberField>();
            field->whole = whole;
            field->low = low;
            field->high = high;
            field->commit = std::move(commit);
            auto text = std::make_shared<TextField>();
            text->setId(id);
            text->setPrefColumnCount(4);
            text->setMinWidth(30);
            grow(text);
            field->text = text.get();
            text->setOnAction([field](event::ActionEvent&) { field->typed(); });
            (void)text->focusedProperty().subscribe([field] { if (!field->text->isFocused()) { field->typed(); } });

            auto grip = styled(std::make_shared<Label>(name.empty() ? "\u2194" : name), "grip");
            grip->setMinWidth(scene::layout::Region::USE_PREF_SIZE);
            grip->setId(id + "/grip");
            grip->setCursor(scene::Cursor::H_RESIZE);
            grip->setOnMousePressed([field](scene::input::MouseEvent& event) { field->dragFrom = field->value; field->dragX = event.getScreenX(); event.consume(); });
            grip->setOnMouseDragged([field](scene::input::MouseEvent& event) {
                // A hundredth of the range, or of the size of the value, per pixel.
                const double span = field->high > field->low ? field->high - field->low : std::max(std::fabs(field->dragFrom), 1.0);
                const double step = field->whole ? std::max(span / 200.0, 0.1) : span / 100.0;
                const double wanted = field->limited(field->dragFrom + (event.getScreenX() - field->dragX) * step);
                const double rounded = field->whole ? wanted : std::round(wanted * 1000.0) / 1000.0;
                if (rounded == field->value) { return; }
                field->show(rounded);
                field->commit(rounded, true);
                event.consume();
            });
            auto box = std::make_shared<HBox>(3, grip, text);
            box->setAlignment(geometry::Pos::CENTER_LEFT);
            grow(box);
            return {box, field};
        }

    }

    Inspector::Inspector(EditorSession& session)
        : session_(session), content_(std::make_shared<VBox>(6)), scroll_(std::make_shared<ScrollPane>(content_))
    {
        content_->getStyleClass().add("inspector");
        scroll_->setId("inspector");
        scroll_->setFitToWidth(true);
        scroll_->setHbarPolicy(ScrollPane::ScrollBarPolicy::NEVER);
        // The end of a drag anywhere here ends the step that can be undone.
        (void)scroll_->addEventFilter(scene::input::MouseEvent::MOUSE_RELEASED, [this](scene::input::MouseEvent&) { session_.endInteraction(); });
    }

    std::string Inspector::signature() const
    {
        const StudioEntity* entity = session_.scene().findEntity(session_.studio().getPrimarySelection());
        std::string text = std::to_string(session_.sceneRevision());
        if (entity == nullptr) { return text + assetSignature(); }
        text += session_.prefabInstanceOf(entity->getId()).toString();
        for (const Uuid& id : session_.studio().getSelection()) { text += id.toString(); }
        text += entity->getId().toString();
        for (const std::string& layer : session_.studio().getProject().getLayers()) { text += "/" + layer; }
        for (const StudioComponent& component : entity->getComponents())
        {
            text += "|" + component.getTypeId() + std::to_string(session_.selectedWith(component.getTypeId()).size());
            const ComponentDescriptor* type = session_.studio().getComponentRegistry().find(component.getTypeId());
            if (type == nullptr) { text += "?" + std::to_string(component.getProperties().size()); continue; }
            for (const PropertyDescriptor& property : type->properties)
            {
                const PropertyValue value = component.getPropertyOrDefault(property.name, type);
                text += "," + property.name;
                for (const auto& [name, choice] : session_.choicesFor(component.getTypeId() + "/" + property.name)) { text += "\"" + choice; }
                if (property.type == PropertyType::List) { text += std::to_string(value.get<PropertyValue::ListValue>().items.size()); }
                if (!property.appliesWhen.isAlways())
                {
                    const PropertyValue sibling = component.getPropertyOrDefault(property.appliesWhen.property, type);
                    text += studioPropertyConditionMet(property, &sibling) ? "+" : "-";
                }
            }
        }
        return text;
    }

    void Inspector::refresh()
    {
        if (showBrush_) { showBrush_(); }
        if (seen_ == session_.revision()) { return; }
        seen_ = session_.revision();
        if (std::string now = signature(); now != built_)
        {
            built_ = std::move(now);
            rebuild();
        }
        *showing_ = true;
        for (const std::function<void()>& row : rows_) { row(); }
        *showing_ = false;
    }

    void Inspector::rebuild()
    {
        // A field that loses the keyboard by being removed commits what was typed, so the nodes go first.
        content_->getChildren().clear();
        rows_.clear();
        showBrush_ = {};
        const StudioEntity* entity = session_.scene().findEntity(session_.studio().getPrimarySelection());
        if (entity == nullptr)
        {
            if (const AssetRecord* asset = session_.studio().getAssets().find(session_.studio().getSelectedAsset())) { buildAsset(*asset); }
            else { buildScene(); }
            return;
        }
        buildEntity(*entity);
        const std::size_t count = session_.studio().getSelection().size();
        if (count == 1) { buildPrefab(*entity); }
        std::size_t left = 0;
        for (const StudioComponent& component : entity->getComponents())
        {
            if (session_.selectedWith(component.getTypeId()).size() == count) { buildComponent(*entity, component); }
            else { ++left; }
        }
        if (left > 0) { content_->getChildren().add(styled(std::make_shared<Label>("Components that not all of them have are not shown."), "hint")); }
        buildAddButton();
    }

    void Inspector::buildEntity(const StudioEntity& entity)
    {
        const Uuid id = entity.getId();
        auto enabled = std::make_shared<CheckBox>();
        enabled->setId("entity-enabled");
        enabled->setTooltip(std::make_shared<Tooltip>("Whether it takes part in the game"));
        enabled->setOnAction([this, id, box = enabled.get()](event::ActionEvent&) {
            if (!*showing_) { session_.setSelectedEnabled(box->isSelected()); }
        });
        auto name = std::make_shared<TextField>();
        name->setId("entity-name");
        grow(name);
        if (const std::size_t count = session_.studio().getSelection().size(); count > 1)
        {
            name->setText(std::to_string(count) + " entities");
            name->setDisable(true);
            auto row = std::make_shared<HBox>(6, enabled, name);
            row->setAlignment(geometry::Pos::CENTER_LEFT);
            content_->getChildren().add(row);
            rows_.push_back([this, id, box = enabled.get()] { if (const StudioEntity* now = session_.scene().findEntity(id)) { box->setSelected(now->isEnabled()); } });
            return;
        }
        const auto rename = [this, id, field = name.get()] {
            const StudioEntity* now = session_.scene().findEntity(id);
            if (now != nullptr && !session_.rename(id, field->getText())) { field->setText(now->getName()); }
        };
        name->setOnAction([rename](event::ActionEvent&) { rename(); });
        (void)name->focusedProperty().subscribe([rename, field = name.get()] { if (!field->isFocused()) { rename(); } });
        auto row = std::make_shared<HBox>(6, enabled, name);
        row->setAlignment(geometry::Pos::CENTER_LEFT);
        content_->getChildren().add(row);
        rows_.push_back([this, id, box = enabled.get(), field = name.get()] {
            const StudioEntity* now = session_.scene().findEntity(id);
            if (now == nullptr) { return; }
            box->setSelected(now->isEnabled());
            if (!field->isFocused()) { field->setText(now->getName()); }
        });
    }

    std::string Inspector::sourceOf(const std::string& typeId) const
    {
        const StudioContext& studio = session_.studio();
        const std::size_t dot = typeId.rfind('.');
        if (!studio.hasProject() || !session_.game().isAvailable() || dot == std::string::npos) { return {}; }
        // Where New C++ Behaviour puts it. A class that was moved is found by searching.
        const std::string path = "Source/" + typeId.substr(dot + 1) + ".cpp";
        std::error_code code;
        return std::filesystem::is_regular_file(std::filesystem::path{studio.getProject().getRootPath()} / path, code) ? path : std::string{};
    }

    void Inspector::buildComponent(const StudioEntity& entity, const StudioComponent& component)
    {
        const Uuid id = entity.getId();
        const std::string typeId = component.getTypeId();
        const ComponentDescriptor* type = session_.studio().getComponentRegistry().find(typeId);

        auto title = styled(std::make_shared<Label>(type != nullptr ? type->displayName : typeId), "component-title");
        grow(title);
        auto header = styled(std::make_shared<HBox>(4, title), "component-header");
        header->setAlignment(geometry::Pos::CENTER_LEFT);
        if (const std::string source = sourceOf(typeId); !source.empty())
        {
            auto code = styled(std::make_shared<Button>("Code"), "flat");
            code->setId("source/" + typeId);
            code->setTooltip(std::make_shared<Tooltip>("Open " + source));
            code->setOnAction([this, source](event::ActionEvent&) { if (onOpenSource) { onOpenSource(source); } });
            header->getChildren().add(code);
        }
        if (type == nullptr || !type->required)
        {
            auto remove = styled(std::make_shared<Button>("\u2715"), "flat");
            remove->setId("remove/" + typeId);
            remove->setTooltip(std::make_shared<Tooltip>("Remove the component"));
            remove->setOnAction([this, typeId](event::ActionEvent&) { (void)session_.removeComponentFromSelected(typeId); });
            header->getChildren().add(remove);
        }
        auto body = std::make_shared<VBox>(4);
        body->getStyleClass().add("component-body");
        content_->getChildren().addAll(header, body);

        if (type == nullptr)
        {
            // Never shown as if it had default values: what the file holds is kept as it is.
            auto missing = styled(std::make_shared<Label>("The game has no component of this type. Build the project, or restore its source file; its values are kept."), "problem");
            missing->setWrapText(true);
            body->getChildren().add(missing);
            for (const auto& [name, value] : component.getProperties())
            {
                body->getChildren().add(styled(std::make_shared<Label>(name + ": " + value.toDisplayString()), "hint"));
            }
            return;
        }

        const bool several = session_.studio().getSelection().size() > 1;
        if (several && typeId == BuiltinComponentIds::kTilemap)
        {
            addHint(*body, "Tilemaps are edited one at a time.");
            return;
        }
        for (const PropertyDescriptor& property : type->properties)
        {
            if (!property.appliesWhen.isAlways())
            {
                const PropertyValue sibling = component.getPropertyOrDefault(property.appliesWhen.property, type);
                if (!studioPropertyConditionMet(property, &sibling)) { continue; }
            }
            Commit commit = [this, typeId, name = property.name](PropertyValue value, bool interaction) {
                if (!*showing_) { session_.setPropertyOfSelected(typeId, name, value, interaction); }
            };
            std::function<void()> reset;
            std::function<bool()> differs, mixed;
            if (several)
            {
                const auto any = [this, typeId, name = property.name](const auto& test) {
                    const ComponentDescriptor* known = session_.studio().getComponentRegistry().find(typeId);
                    const std::vector<Uuid> all = session_.selectedWith(typeId);
                    return known != nullptr && std::any_of(all.begin(), all.end(), [&](const Uuid& one) { return test(session_.scene().findEntity(one)->findComponent(typeId)->getPropertyOrDefault(name, known)); });
                };
                reset = [this, typeId, name = property.name, first = property.defaultValue] { session_.setPropertyOfSelected(typeId, name, first, false, true); };
                differs = [any, first = property.defaultValue] { return any([&](const PropertyValue& value) { return !(value == first); }); };
                mixed = [this, any, id, typeId, name = property.name] {
                    const StudioEntity* now = session_.scene().findEntity(id);
                    const StudioComponent* holder = now != nullptr ? now->findComponent(typeId) : nullptr;
                    if (holder == nullptr) { return false; }
                    const PropertyValue shown = holder->getPropertyOrDefault(name, session_.studio().getComponentRegistry().find(typeId));
                    return any([&](const PropertyValue& value) { return !(value == shown); });
                };
            }
            addProperty(*body, property, typeId + "/" + property.name, commit,
                        [this, id, typeId, name = property.name]() -> std::optional<PropertyValue> {
                            const StudioEntity* now = session_.scene().findEntity(id);
                            const StudioComponent* holder = now != nullptr ? now->findComponent(typeId) : nullptr;
                            const ComponentDescriptor* known = session_.studio().getComponentRegistry().find(typeId);
                            if (holder == nullptr || known == nullptr || known->findProperty(name) == nullptr) { return {}; }
                            return holder->getPropertyOrDefault(name, known);
                        }, several ? "Back to the default, all of them" : "Back to the default", reset, differs, mixed);
        }
        if (typeId == BuiltinComponentIds::kTilemap) { buildPalette(id, *body); }
        if (typeId == BuiltinComponentIds::kAudioSource)
        {
            buildListen(*body, [this, id, typeId] {
                const StudioEntity* now = session_.scene().findEntity(id);
                const StudioComponent* source = now != nullptr ? now->findComponent(typeId) : nullptr;
                if (source == nullptr || !onListen) { return; }
                const ComponentDescriptor* known = session_.studio().getComponentRegistry().find(typeId);
                const auto number = [&](const char* name) { return source->getPropertyOrDefault(name, known).get<float>(); };
                onListen(source->getPropertyOrDefault("clip", known).get<PropertyValue::AssetReference>().id, number("volume"), number("pitch"), number("pan"));
            });
        }
        if (type->properties.empty() && !sourceOf(typeId).empty())
        {
            body->getChildren().add(styled(std::make_shared<Label>("It has no fields. Fields the class declares appear after the next build."), "hint"));
        }
    }

    void Inspector::addProperty(VBox& body, const PropertyDescriptor& property, const std::string& nodeId, const Commit& commit,
                                std::function<std::optional<PropertyValue>()> read, const std::string& resetTip, std::function<void()> reset, std::function<bool()> differs, std::function<bool()> mixed)
    {
        ValueEditor editor;
        if (property.readOnly)
        {
            auto text = std::make_shared<Label>();
            text->setId(nodeId);
            grow(text);
            editor = {text, [raw = text.get()](const PropertyValue& value) {
                          const std::string shown = value.toDisplayString();
                          raw->setText(shown.empty() ? "\u2013" : shown);
                      }};
        }
        else if (const auto choices = session_.choicesFor(nodeId); !choices.empty())
        {
            std::vector<std::pair<std::string, PropertyValue>> options;
            for (const auto& [name, value] : choices) { options.emplace_back(name, PropertyValue{value}); }
            editor = makeChoice(nodeId, std::move(options), commit);
        }
        else { editor = makeEditor(property, nodeId, commit); }
        auto label = std::make_shared<Label>(property.displayName.empty() ? property.name : property.displayName);
        label->getStyleClass().add("property-name");
        label->setPrefWidth(110);
        label->setMinWidth(50);  // Gives way in a narrow panel, before the values do.
        label->setTooltip(std::make_shared<Tooltip>(property.tooltip.empty() ? label->getText() : property.tooltip));
        const bool ofParts = property.type == PropertyType::Structure || property.elementType == PropertyType::Structure;
        if (!property.readOnly && !ofParts)
        {
            // A value travels as text that says its type, so that one of another type is not taken.
            // What is chosen from a list, and a list itself, fits only a property of the same name.
            const bool named = property.type == PropertyType::Enum || property.type == PropertyType::List;
            const std::string kind = "cna-value:" + std::string{toString(property.type)} + ":" + (named ? property.name : property.assetType) + ":";
            auto copy = std::make_shared<MenuItem>("Copy Value");
            copy->setId("copy-value");
            copy->setOnAction([read, kind](event::ActionEvent&) {
                if (const auto value = read()) { scene::input::Clipboard::getSystemClipboard().setContent(scene::input::ClipboardContent().putString(kind + Json::write(value->toJson(), false))); }
            });
            auto paste = std::make_shared<MenuItem>("Paste Value");
            paste->setId("paste-value");
            paste->setOnAction([commit, kind, property](event::ActionEvent&) {
                const std::string text = scene::input::Clipboard::getSystemClipboard().getString();
                if (!text.starts_with(kind)) { return; }
                if (const JsonParseResult parsed = Json::parse(text.substr(kind.size())); parsed.succeeded) { commit(PropertyValue::fromJson(parsed.value, property.type, property.elementType), false); }
            });
            label->setId(nodeId + "/name");
            label->setContextMenu(std::make_shared<ContextMenu>(copy, paste));
        }
        auto back = styled(std::make_shared<Button>("\u21ba"), "flat");
        back->setId(nodeId + "/reset");
        back->setTooltip(std::make_shared<Tooltip>(resetTip));
        if (!reset) { reset = [commit, value = property.defaultValue] { commit(value, false); }; }
        back->setOnAction([reset = std::move(reset)](event::ActionEvent&) { reset(); });
        auto row = std::make_shared<HBox>(4, label, editor.node, back);
        row->setAlignment(property.type == PropertyType::List ? geometry::Pos::TOP_LEFT : geometry::Pos::CENTER_LEFT);
        body.getChildren().add(row);
        rows_.push_back([show = editor.show, read = std::move(read), differs = std::move(differs), mixed = std::move(mixed), title = label.get(), raw = back.get(), first = property.defaultValue, fixed = property.readOnly] {
            const std::optional<PropertyValue> value = read();
            if (!value) { return; }
            show(*value);
            if (mixed) { title->pseudoClassStateChanged(css::PseudoClass::getPseudoClass("mixed"), mixed()); }
            raw->setVisible(!fixed && (differs ? differs() : !(*value == first)));
        });
    }

    void Inspector::buildAddButton()
    {
        auto add = std::make_shared<MenuButton>("Add Component");
        add->setId("add-component");
        const ComponentRegistry& registry = session_.studio().getComponentRegistry();
        std::map<std::string, std::map<std::string, std::string>> byCategory;
        for (const std::string& typeId : registry.getTypeIds())
        {
            const ComponentDescriptor* type = registry.find(typeId);
            if (type->unique && session_.selectedWith(typeId).size() == session_.studio().getSelection().size()) { continue; }
            byCategory[type->category.empty() ? "Other" : type->category][type->displayName] = typeId;
        }
        if (session_.game().isAvailable() && session_.studio().getSelection().size() == 1)
        {
            auto behaviour = std::make_shared<MenuItem>("New C++ Behaviour\u2026");
            behaviour->setId("new-behaviour");
            behaviour->setOnAction([this](event::ActionEvent&) { if (onNewBehaviour) { onNewBehaviour(); } });
            add->getItems().addAll(behaviour, std::make_shared<SeparatorMenuItem>());
        }
        for (const auto& [category, types] : byCategory)
        {
            auto menu = std::make_shared<Menu>(category);
            for (const auto& [name, typeId] : types)
            {
                auto item = std::make_shared<MenuItem>(name);
                item->setId("add/" + typeId);
                item->setOnAction([this, typeId](event::ActionEvent&) { (void)session_.addComponentToSelected(typeId); });
                menu->getItems().add(item);
            }
            add->getItems().add(menu);
        }
        auto row = std::make_shared<HBox>(0, add);
        row->setAlignment(geometry::Pos::CENTER);
        content_->getChildren().add(row);
    }

    // --- values -----------------------------------------------------------------------------------

    Inspector::ValueEditor Inspector::makeNumbers(const std::vector<std::string>& names, const PropertyDescriptor& property, const std::string& id, bool whole,
                                                  std::function<std::vector<double>(const PropertyValue&)> split,
                                                  std::function<PropertyValue(const PropertyValue&, std::size_t, double)> join, Commit commit)
    {
        auto box = std::make_shared<HBox>(4);
        grow(box);
        auto fields = std::make_shared<std::vector<std::shared_ptr<NumberField>>>();
        auto current = std::make_shared<PropertyValue>();
        for (std::size_t i = 0; i < names.size(); ++i)
        {
            auto [node, field] = makeNumber(names[i], names.size() == 1 ? id : id + "/" + names[i], whole, property.minimum, property.maximum,
                                            [current, join, commit, i](double number, bool interaction) {
                                                *current = join(*current, i, number);
                                                commit(*current, interaction);
                                            });
            box->getChildren().add(node);
            fields->push_back(field);
        }
        return {box, [fields, current, split](const PropertyValue& value) {
                    *current = value;
                    const std::vector<double> parts = split(value);
                    for (std::size_t i = 0; i < fields->size() && i < parts.size(); ++i) { (*fields)[i]->show(parts[i]); }
                }};
    }

    Inspector::ValueEditor Inspector::makeChoice(const std::string& id, std::vector<std::pair<std::string, PropertyValue>> options, Commit commit)
    {
        auto box = std::make_shared<ComboBox<std::string>>();
        box->setId(id);
        grow(box);
        for (const auto& [name, value] : options) { box->getItems().add(name); }
        auto shared = std::make_shared<std::vector<std::pair<std::string, PropertyValue>>>(std::move(options));
        box->setOnAction([this, shared, commit, raw = box.get()](event::ActionEvent&) {
            if (*showing_) { return; }
            for (const auto& [name, value] : *shared) { if (name == raw->getValue()) { commit(value, false); return; } }
        });
        return {box, [shared, raw = box.get()](const PropertyValue& now) {
                    for (const auto& [name, value] : *shared) { if (value == now) { raw->setValue(name); return; } }
                    raw->setValue(now.toDisplayString() + " (missing)");
                }};
    }

    Inspector::ValueEditor Inspector::makeList(const PropertyDescriptor& property, const std::string& id, Commit commit)
    {
        // As many rows as the list has now; another length makes the Inspector build anew.
        const StudioEntity* entity = session_.scene().findEntity(session_.studio().getPrimarySelection());
        const std::string typeId = id.substr(0, id.find('/'));
        const StudioComponent* holder = entity != nullptr ? entity->findComponent(typeId) : nullptr;
        const auto now = std::make_shared<PropertyValue::ListValue>(
            holder != nullptr ? holder->getPropertyOrDefault(property.name, session_.studio().getComponentRegistry().find(typeId)).get<PropertyValue::ListValue>() : PropertyValue::ListValue{});

        PropertyDescriptor element = property;
        element.type = property.elementType;
        element.elementType = PropertyType::None;
        auto rows = std::make_shared<VBox>(3);
        grow(rows);
        auto shows = std::make_shared<std::vector<std::function<void(const PropertyValue&)>>>();
        constexpr std::size_t kShown = 64;  // A tile map has thousands, and is not edited by numbers.
        for (std::size_t i = 0; i < now->items.size() && i < kShown; ++i)
        {
            ValueEditor editor = makeEditor(element, id + "/" + std::to_string(i), [now, commit, i](PropertyValue value, bool interaction) {
                now->items[i] = std::move(value);
                commit(PropertyValue{*now}, interaction);
            });
            auto remove = styled(std::make_shared<Button>("\u2212"), "flat");
            remove->setOnAction([now, commit, i](event::ActionEvent&) {
                PropertyValue::ListValue without = *now;
                without.items.erase(without.items.begin() + static_cast<std::ptrdiff_t>(i));
                commit(PropertyValue{std::move(without)}, false);
            });
            auto row = std::make_shared<HBox>(3, editor.node, remove);
            row->setAlignment(geometry::Pos::CENTER_LEFT);
            rows->getChildren().add(row);
            shows->push_back(editor.show);
        }
        if (now->items.size() > kShown) { rows->getChildren().add(styled(std::make_shared<Label>("and " + std::to_string(now->items.size() - kShown) + " more"), "hint")); }
        auto add = styled(std::make_shared<Button>("+"), "flat");
        add->setId(id + "/add");
        add->setOnAction([now, commit, element](event::ActionEvent&) {
            PropertyValue::ListValue longer = *now;
            PropertyValue fresh = longer.items.empty() ? PropertyValue::defaultOf(element.type) : longer.items.back();
            if (element.type == PropertyType::Structure && longer.items.empty())
            {
                PropertyValue::StructureValue fields;
                for (const PropertyDescriptor& field : element.structureFields) { fields.set(field.name, field.defaultValue); }
                fresh = PropertyValue{std::move(fields)};
            }
            longer.items.push_back(std::move(fresh));
            commit(PropertyValue{std::move(longer)}, false);
        });
        rows->getChildren().add(add);
        return {rows, [now, shows](const PropertyValue& value) {
                    *now = value.get<PropertyValue::ListValue>();
                    for (std::size_t i = 0; i < shows->size() && i < now->items.size(); ++i) { (*shows)[i](now->items[i]); }
                }};
    }

    Inspector::ValueEditor Inspector::makeEditor(const PropertyDescriptor& property, const std::string& id, Commit commit)
    {
        switch (property.type)
        {
            case PropertyType::Boolean:
            {
                auto box = std::make_shared<CheckBox>();
                box->setId(id);
                box->setOnAction([commit, raw = box.get()](event::ActionEvent&) { commit(PropertyValue{raw->isSelected()}, false); });
                grow(box);
                return {box, [raw = box.get()](const PropertyValue& value) { raw->setSelected(value.get<bool>()); }};
            }
            case PropertyType::Integer:
                return makeNumbers({""}, property, id, true, [](const PropertyValue& v) { return std::vector<double>{static_cast<double>(v.get<std::int64_t>())}; },
                                   [](const PropertyValue&, std::size_t, double number) { return PropertyValue{static_cast<std::int64_t>(number)}; }, std::move(commit));
            case PropertyType::Float:
                return makeNumbers({""}, property, id, false, [](const PropertyValue& v) { return std::vector<double>{v.get<float>()}; },
                                   [](const PropertyValue&, std::size_t, double number) { return PropertyValue{static_cast<float>(number)}; }, std::move(commit));
            case PropertyType::Vector2:
                return makeNumbers({"X", "Y"}, property, id, false,
                                   [](const PropertyValue& v) { const auto a = v.get<StudioVector2>(); return std::vector<double>{a.x, a.y}; },
                                   [](const PropertyValue& v, std::size_t i, double number) { auto a = v.get<StudioVector2>(); (i == 0 ? a.x : a.y) = static_cast<float>(number); return PropertyValue{a}; },
                                   std::move(commit));
            case PropertyType::Vector3:
                return makeNumbers({"X", "Y", "Z"}, property, id, false,
                                   [](const PropertyValue& v) { const auto a = v.get<StudioVector3>(); return std::vector<double>{a.x, a.y, a.z}; },
                                   [](const PropertyValue& v, std::size_t i, double number) {
                                       auto a = v.get<StudioVector3>();
                                       (i == 0 ? a.x : i == 1 ? a.y : a.z) = static_cast<float>(number);
                                       return PropertyValue{a};
                                   }, std::move(commit));
            case PropertyType::Vector4:
                return makeNumbers({"X", "Y", "Z", "W"}, property, id, false,
                                   [](const PropertyValue& v) { const auto a = v.get<StudioVector4>(); return std::vector<double>{a.x, a.y, a.z, a.w}; },
                                   [](const PropertyValue& v, std::size_t i, double number) {
                                       auto a = v.get<StudioVector4>();
                                       (i == 0 ? a.x : i == 1 ? a.y : i == 2 ? a.z : a.w) = static_cast<float>(number);
                                       return PropertyValue{a};
                                   }, std::move(commit));
            case PropertyType::Quaternion:
            {
                // In degrees. The angles typed are kept as long as they mean the rotation there is:
                // others mean it too, and a field must not change by itself while it is edited.
                auto angles = std::make_shared<StudioVector3>();
                const auto anglesOf = [angles](const PropertyValue& v) {
                    const auto rotation = v.get<StudioQuaternion>();
                    const auto kept = quaternionFromEulerDegrees(*angles);
                    const float same = std::fabs(kept.x * rotation.x + kept.y * rotation.y + kept.z * rotation.z + kept.w * rotation.w);
                    if (same < 0.9999995f) { *angles = eulerDegreesOf(rotation); }
                    const auto tidy = [](float degrees) { return std::round(static_cast<double>(degrees) * 1000.0) / 1000.0 + 0.0; };
                    return std::vector<double>{tidy(angles->x), tidy(angles->y), tidy(angles->z)};
                };
                return makeNumbers({"X", "Y", "Z"}, property, id, false, anglesOf,
                                   [angles](const PropertyValue&, std::size_t i, double number) {
                                       (i == 0 ? angles->x : i == 1 ? angles->y : angles->z) = static_cast<float>(number);
                                       return PropertyValue{quaternionFromEulerDegrees(*angles)};
                                   }, std::move(commit));
            }
            case PropertyType::Rectangle:
                return makeNumbers({"X", "Y", "W", "H"}, property, id, true,
                                   [](const PropertyValue& v) { const auto a = v.get<StudioRectangle>(); return std::vector<double>{double(a.x), double(a.y), double(a.width), double(a.height)}; },
                                   [](const PropertyValue& v, std::size_t i, double number) {
                                       auto a = v.get<StudioRectangle>();
                                       (i == 0 ? a.x : i == 1 ? a.y : i == 2 ? a.width : a.height) = static_cast<int>(number);
                                       return PropertyValue{a};
                                   }, std::move(commit));
            case PropertyType::Color:
            {
                auto picker = std::make_shared<ColorPicker>();
                picker->setId(id);
                grow(picker);
                picker->setOnAction([this, commit, raw = picker.get()](event::ActionEvent&) {
                    if (*showing_) { return; }
                    const auto channel = [](double part) { return static_cast<std::uint8_t>(std::lround(std::clamp(part, 0.0, 1.0) * 255.0)); };
                    const scene::paint::Color color = raw->getValue();
                    commit(PropertyValue{StudioColor{channel(color.getRed()), channel(color.getGreen()), channel(color.getBlue()), channel(color.getOpacity())}}, false);
                });
                return {picker, [raw = picker.get()](const PropertyValue& value) {
                            const auto color = value.get<StudioColor>();
                            raw->setValue(scene::paint::Color(color.r / 255.0, color.g / 255.0, color.b / 255.0, color.a / 255.0));
                        }};
            }
            case PropertyType::Enum:
            {
                std::vector<std::pair<std::string, PropertyValue>> options;
                for (const std::string& name : property.enumOptions) { options.emplace_back(name, PropertyValue::EnumValue{name}); }
                return makeChoice(id, std::move(options), std::move(commit));
            }
            case PropertyType::AssetReference:
            {
                std::vector<std::pair<std::string, PropertyValue>> options{{"(none)", PropertyValue::AssetReference{}}};
                const std::string wanted = property.assetType;
                for (const AssetRecord* asset : session_.studio().getAssets().getAll())
                {
                    if (wanted.empty() || wanted == toString(asset->type)) { options.emplace_back(asset->sourcePath, PropertyValue::AssetReference{asset->id}); }
                }
                std::sort(options.begin() + 1, options.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
                ValueEditor editor = makeChoice(id, std::move(options), commit);
                const auto fits = [this, wanted](const scene::input::DragEvent& event) {
                    const AssetRecord* asset = session_.studio().getAssets().find(draggedThing(event, "asset"));
                    return asset != nullptr && (wanted.empty() || wanted == toString(asset->type)) ? asset->id : Uuid{};
                };
                editor.node->setOnDragOver([fits](scene::input::DragEvent& event) {
                    if (fits(event).isValid()) { event.acceptTransferModes(scene::input::TransferMode::COPY); event.consume(); }
                });
                editor.node->setOnDragDropped([fits, commit](scene::input::DragEvent& event) {
                    const Uuid asset = fits(event);
                    if (asset.isValid()) { commit(PropertyValue{PropertyValue::AssetReference{asset}}, false); }
                    event.setDropCompleted(asset.isValid());
                    event.consume();
                });
                return editor;
            }
            case PropertyType::EntityReference:
            {
                std::vector<std::pair<std::string, PropertyValue>> options{{"(none)", PropertyValue::EntityReference{}}};
                std::map<std::string, int> used;
                for (const StudioEntity& entity : session_.scene().getEntities())
                {
                    const int count = ++used[entity.getName()];
                    options.emplace_back(count == 1 ? entity.getName() : entity.getName() + " (" + std::to_string(count) + ")", PropertyValue::EntityReference{entity.getId()});
                }
                return makeChoice(id, std::move(options), std::move(commit));
            }
            case PropertyType::List: return makeList(property, id, std::move(commit));
            case PropertyType::Structure:
            {
                auto box = std::make_shared<VBox>(3);
                grow(box);
                auto current = std::make_shared<PropertyValue::StructureValue>();
                auto shows = std::make_shared<std::vector<std::pair<PropertyDescriptor, std::function<void(const PropertyValue&)>>>>();
                for (const PropertyDescriptor& field : property.structureFields)
                {
                    ValueEditor editor = makeEditor(field, id + "/" + field.name, [current, commit, name = field.name](PropertyValue value, bool interaction) {
                        current->set(name, std::move(value));
                        commit(PropertyValue{*current}, interaction);
                    });
                    auto name = styled(std::make_shared<Label>(field.displayName.empty() ? field.name : field.displayName), "property-name");
                    name->setMinWidth(scene::layout::Region::USE_PREF_SIZE);
                    auto row = std::make_shared<HBox>(4, name, editor.node);
                    row->setAlignment(geometry::Pos::CENTER_LEFT);
                    box->getChildren().add(row);
                    shows->emplace_back(field, editor.show);
                }
                return {box, [current, shows](const PropertyValue& value) {
                            *current = value.get<PropertyValue::StructureValue>();
                            for (const auto& [field, show] : *shows)
                            {
                                const PropertyValue* held = current->find(field.name);
                                show(held != nullptr ? *held : field.defaultValue);
                            }
                        }};
            }
            case PropertyType::String:
            case PropertyType::None: break;
        }
        if (property.multiline)
        {
            // Enter begins a new line here, so what was typed is taken when the field is left.
            auto area = std::make_shared<TextArea>();
            area->setId(id);
            area->setPrefRowCount(3);
            takeMouse(area);
            grow(area);
            auto was = std::make_shared<std::string>();
            (void)area->focusedProperty().subscribe([this, was, commit, raw = area.get()] {
                if (raw->isFocused() || *showing_ || raw->getText() == *was) { return; }
                *was = raw->getText();
                commit(PropertyValue{*was}, false);
            });
            return {area, [was, raw = area.get()](const PropertyValue& value) {
                        if (raw->isFocused() && raw->getText() != *was) { return; }
                        *was = value.get<std::string>();
                        if (raw->getText() != *was) { raw->setText(*was); }
                    }};
        }
        auto text = std::make_shared<TextField>();
        text->setId(id);
        grow(text);
        auto shown = std::make_shared<std::string>();
        const auto typed = [this, shown, commit, raw = text.get()] {
            if (*showing_ || raw->getText() == *shown) { return; }
            *shown = raw->getText();
            commit(PropertyValue{*shown}, false);
        };
        text->setOnAction([typed](event::ActionEvent&) { typed(); });
        (void)text->focusedProperty().subscribe([typed, raw = text.get()] { if (!raw->isFocused()) { typed(); } });
        return {text, [shown, raw = text.get()](const PropertyValue& value) {
                    if (raw->isFocused() && raw->getText() != *shown) { return; }
                    *shown = value.get<std::string>();
                    if (raw->getText() != *shown) { raw->setText(*shown); }
                }};
    }
}
