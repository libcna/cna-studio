// SPDX-License-Identifier: MS-PL
#pragma once

/** @file Widgets.hpp @brief What the editor's panels build their nodes with. */

#include <functional>
#include <memory>
#include <string>

#include <CNAUI/scene/control/MenuItem.hpp>
#include <CNAUI/scene/control/ScrollBar.hpp>
#include <CNAUI/scene/control/TextArea.hpp>
#include <CNAUI/scene/input/DragEvent.hpp>
#include <CNAUI/scene/input/KeyCombination.hpp>
#include <CNAUI/scene/input/MouseEvent.hpp>
#include <CNAUI/scene/layout/HBox.hpp>
#include <CNAUI/scene/layout/Region.hpp>

#include "CNA/Studio/Core/Uuid.hpp"

namespace CNA::Studio::Editor
{
    template <typename NodeType>
    std::shared_ptr<NodeType> styled(std::shared_ptr<NodeType> node, const char* style)
    {
        node->getStyleClass().add(style);
        return node;
    }

    /** @brief Lets a node of a row take the room that is left. */
    inline void grow(const std::shared_ptr<cnaui::scene::layout::Region>& node)
    {
        node->setMaxWidth(1e6);
        cnaui::scene::layout::HBox::setHgrow(node, cnaui::scene::layout::Priority::ALWAYS);
    }

    /**
     * @brief Lets the mouse give a text area the focus, set its caret and select.
     *
     * In the pinned CNAUI the scroll pane inside the area keeps presses and drags for itself. Newer
     * revisions (a268b8a) do not; this goes when the pin moves there.
     */
    inline void takeMouse(const std::shared_ptr<cnaui::scene::control::TextArea>& area)
    {
        using cnaui::scene::input::MouseEvent;
        const auto pass = [raw = area.get()](MouseEvent& event) {
            auto* node = dynamic_cast<cnaui::scene::Node*>(event.getTarget());
            if (node == raw) { return; }
            for (; node != nullptr && node != raw; node = node->getParent())
            {
                if (dynamic_cast<cnaui::scene::control::ScrollBar*>(node) != nullptr) { return; }
            }
            MouseEvent own = event;
            raw->fireEvent(own);
            event.consume();
        };
        (void)area->addEventFilter(MouseEvent::MOUSE_PRESSED, pass);
        (void)area->addEventFilter(MouseEvent::MOUSE_DRAGGED, pass);
    }

    inline cnaui::scene::control::MenuItemPtr menuItem(const std::string& text, const std::string& id, const std::string& keys, std::function<void()> action)
    {
        auto item = std::make_shared<cnaui::scene::control::MenuItem>(text);
        item->setId(id);
        if (!keys.empty()) { item->setAccelerator(cnaui::scene::input::KeyCombination::keyCombination(keys)); }
        item->setOnAction([action = std::move(action)](cnaui::event::ActionEvent&) { action(); });
        return item;
    }

    /** @brief What is dragged inside the editor travels as text, `entity:` or `asset:` and its identifier. */
    inline Uuid draggedThing(const cnaui::scene::input::DragEvent& event, const std::string& kind)
    {
        if (!event.getDragboard().hasString()) { return {}; }
        const std::string text = event.getDragboard().getString();
        return text.starts_with(kind + ":") ? Uuid::parse(text.substr(kind.size() + 1)) : Uuid{};
    }
}
