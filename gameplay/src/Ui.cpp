// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Ui.hpp"

#include "CNA/Gameplay/World.hpp"

#include <unordered_set>
#include <algorithm>
#include <array>
#include <cmath>

namespace CNA::Gameplay
{
    // --- the components ---------------------------------------------------------------------------

    void UiElement::describe(ComponentType<UiElement>& type)
    {
        type.field("size", &UiElement::size);
        type.enumField("anchor", &UiElement::anchor,
                       {{"TopLeft", ScreenAnchor::TopLeft}, {"Top", ScreenAnchor::Top}, {"TopRight", ScreenAnchor::TopRight},
                        {"Left", ScreenAnchor::Left}, {"Center", ScreenAnchor::Center}, {"Right", ScreenAnchor::Right},
                        {"BottomLeft", ScreenAnchor::BottomLeft}, {"Bottom", ScreenAnchor::Bottom}, {"BottomRight", ScreenAnchor::BottomRight}});
        type.enumField("stretch", &UiElement::stretch, {{"None", UiStretch::None}, {"Width", UiStretch::Width}, {"Height", UiStretch::Height}, {"Both", UiStretch::Both}});
        type.field("margin", &UiElement::margin);
        type.field("focused", &UiElement::focused);
        type.field("overCurtain", &UiElement::overCurtain).label("Over Curtain").tooltip("Drawn over the dark the picture fades to: what is read while a scene is loaded.");
    }

    void UiLayout::describe(ComponentType<UiLayout>& type)
    {
        type.enumField("direction", &UiLayout::direction, {{"Column", UiDirection::Column}, {"Row", UiDirection::Row}, {"Grid", UiDirection::Grid}});
        type.enumField("gather", &UiLayout::gather, {{"Begin", UiGather::Begin}, {"Middle", UiGather::Middle}, {"End", UiGather::End}});
        type.field("spacing", &UiLayout::spacing);
        type.field("padding", &UiLayout::padding);
        type.field("columns", &UiLayout::columns).range(1, 100);
        type.field("scrolls", &UiLayout::scrolls);
    }

    void UiImage::describe(ComponentType<UiImage>& type)
    {
        type.field("texture", &UiImage::texture).asset("Texture2D");
        type.field("color", &UiImage::color);
        type.field("border", &UiImage::border).range(0, 1024);
        type.field("keepShape", &UiImage::keepShape);
    }

    void UiButton::describe(ComponentType<UiButton>& type)
    {
        type.field("interactable", &UiButton::interactable);
        type.field("highlighted", &UiButton::highlighted);
        type.field("pressed", &UiButton::pressed);
        type.field("disabled", &UiButton::disabled);
        type.field("opens", &UiButton::opens);
    }

    void UiToggle::describe(ComponentType<UiToggle>& type)
    {
        type.field("on", &UiToggle::on);
        type.field("interactable", &UiToggle::interactable);
        type.field("box", &UiToggle::box);
        type.field("mark", &UiToggle::mark);
    }

    void UiSlider::describe(ComponentType<UiSlider>& type)
    {
        type.field("value", &UiSlider::value);
        type.field("minimum", &UiSlider::minimum);
        type.field("maximum", &UiSlider::maximum);
        type.field("step", &UiSlider::step);
        type.field("interactable", &UiSlider::interactable);
        type.field("track", &UiSlider::track);
        type.field("fill", &UiSlider::fill);
        type.field("handle", &UiSlider::handle);
    }

    float UiSlider::share() const { return maximum > minimum ? std::clamp((value - minimum) / (maximum - minimum), 0.0f, 1.0f) : 0.0f; }

    void UiProgress::describe(ComponentType<UiProgress>& type)
    {
        type.field("value", &UiProgress::value);
        type.field("maximum", &UiProgress::maximum);
        type.field("background", &UiProgress::background);
        type.field("fill", &UiProgress::fill);
    }

    void UiTextInput::describe(ComponentType<UiTextInput>& type)
    {
        type.field("value", &UiTextInput::value);
        type.field("maximumLength", &UiTextInput::maximumLength).range(1, 100000);
        type.field("interactable", &UiTextInput::interactable);
    }

    // --- where they are ---------------------------------------------------------------------------

    UiBox UiBox::common(const UiBox& other) const
    {
        const float left = std::max(x, other.x), top = std::max(y, other.y);
        return {left, top, std::max(std::min(x + width, other.x + other.width) - left, 0.0f), std::max(std::min(y + height, other.y + other.height) - top, 0.0f)};
    }

    namespace
    {
        bool wide(const UiElement& element) { return element.stretch == UiStretch::Width || element.stretch == UiStretch::Both; }
        bool high(const UiElement& element) { return element.stretch == UiStretch::Height || element.stretch == UiStretch::Both; }

        /** @param moved Whether the entity's own position counts. */
        UiBox boxIn(const UiElement& element, const UiBox& area, bool moved)
        {
            const int anchor = static_cast<int>(element.anchor);
            const Vector3 at = moved ? element.transform().position : Vector3{};
            UiBox box;
            box.width = std::max(wide(element) ? area.width - element.margin.x * 2.0f : element.size.x, 0.0f);
            box.height = std::max(high(element) ? area.height - element.margin.y * 2.0f : element.size.y, 0.0f);
            box.x = area.x + (area.width - box.width) * 0.5f * static_cast<float>(wide(element) ? 1 : anchor % 3) + (wide(element) ? 0.0f : at.x);
            box.y = area.y + (area.height - box.height) * 0.5f * static_cast<float>(high(element) ? 1 : anchor / 3) + (high(element) ? 0.0f : element.world().isYUp() ? -at.y : at.y);
            return box;
        }

        template <typename T>
        T* active(const Entity& entity)
        {
            T* found = entity.get<T>();
            return found != nullptr && found->isActive() ? found : nullptr;
        }

        std::vector<Entity*> ordered(std::vector<Entity*> entities)
        {
            std::ranges::stable_sort(entities, {}, &Entity::sortOrder);
            return entities;
        }

        struct Placing
        {
            std::vector<UiPlace> places;
            /** @brief The entities with an element on them or somewhere below them. A world of thousands of entities has
                its interface on a few dozen, and the rest is not walked through: it would be twice in every frame. */
            std::unordered_set<const Entity*> worth;

            void add(Entity& entity, const UiBox& area, const UiBox& seen, const UiBox* given)
            {
                if (!worth.contains(&entity)) { return; }
                if (!entity.isActive()) { return; }
                const UiElement* element = active<UiElement>(entity);
                if (element == nullptr)
                {
                    for (Entity* child : ordered(entity.children())) { add(*child, area, seen, nullptr); }
                    return;
                }
                const UiBox box = given != nullptr ? *given : boxIn(*element, area, true);
                places.push_back({&entity, box, seen});
                if (UiLayout* layout = active<UiLayout>(entity)) { arrange(entity, *layout, box, layout->scrolls ? seen.common(box) : seen); }
                else { for (Entity* child : ordered(entity.children())) { add(*child, box, seen, nullptr); } }
            }

            void arrange(const Entity& entity, UiLayout& layout, const UiBox& box, const UiBox& seen)
            {
                std::vector<Entity*> inside;
                std::vector<const UiElement*> elements;
                for (Entity* child : ordered(entity.children()))
                {
                    if (!child->isActive()) { continue; }
                    if (const UiElement* element = active<UiElement>(*child)) { inside.push_back(child); elements.push_back(element); }
                    else { add(*child, box, seen, nullptr); }
                }
                if (inside.empty()) { layout.offset = 0.0f; return; }
                const UiBox area{box.x + layout.padding.x, box.y + layout.padding.y, std::max(box.width - layout.padding.x * 2.0f, 0.0f), std::max(box.height - layout.padding.y * 2.0f, 0.0f)};
                const bool row = layout.direction == UiDirection::Row;
                const std::size_t columns = layout.direction == UiDirection::Grid ? static_cast<std::size_t>(std::clamp(layout.columns, 1, 100)) : 1;
                const std::size_t lines = (inside.size() + columns - 1) / columns;

                // How long each line is along the way it goes; those that stretch share what is left.
                std::vector<float> lengths(lines, 0.0f);
                std::size_t stretching = 0;
                float total = layout.spacing * static_cast<float>(lines - 1);
                for (std::size_t i = 0; i < inside.size(); ++i)
                {
                    const bool stretches = columns == 1 && (row ? wide(*elements[i]) : high(*elements[i]) && !layout.scrolls);
                    if (stretches) { ++stretching; lengths[i] = -1.0f; }
                    else { lengths[i / columns] = std::max(lengths[i / columns], row ? elements[i]->size.x : elements[i]->size.y); }
                }
                for (const float length : lengths) { total += std::max(length, 0.0f); }
                const float space = row ? area.width : area.height;
                for (float& length : lengths) { if (length < 0.0f) { length = std::max(space - total, 0.0f) / static_cast<float>(stretching); } }
                if (stretching > 0) { total = std::max(total, space); }

                const bool scrolls = layout.scrolls && !row;
                layout.offset = scrolls ? std::clamp(layout.offset, 0.0f, std::max(total - space, 0.0f)) : 0.0f;
                float at = (row ? area.x : area.y) - layout.offset + (scrolls && total > space ? 0.0f : (space - total) * 0.5f * static_cast<float>(layout.gather));
                const float cell = columns > 1 ? std::max((area.width - layout.spacing * static_cast<float>(columns - 1)) / static_cast<float>(columns), 0.0f) : area.width;
                for (std::size_t line = 0; line < lines; ++line)
                {
                    for (std::size_t i = line * columns; i < std::min((line + 1) * columns, inside.size()); ++i)
                    {
                        const UiBox place = row ? UiBox{at, area.y, lengths[line], area.height}
                                                : UiBox{area.x + static_cast<float>(i % columns) * (cell + layout.spacing), at, cell, lengths[line]};
                        const UiBox own = boxIn(*elements[i], place, false);
                        add(*inside[i], place, seen, &own);
                    }
                    at += lengths[line] + layout.spacing;
                }
            }
        };

        constexpr float kFirstRepeat = 0.4f;
        constexpr float kRepeat = 0.09f;
        constexpr float kStickPushed = 0.5f;

        std::size_t characters(std::string_view text)
        {
            return static_cast<std::size_t>(std::ranges::count_if(text, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
        }
        std::size_t before(std::string_view text, std::size_t at)
        {
            if (at > 0) { --at; }
            while (at > 0 && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) { --at; }
            return at;
        }
        std::size_t after(std::string_view text, std::size_t at)
        {
            if (at < text.size()) { ++at; }
            while (at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) { ++at; }
            return at;
        }
    }

    std::vector<UiPlace> placeUi(const World& world, float aspectRatio)
    {
        const UiBox window{0.0f, 0.0f, OnScreen::kScreenHeight * (aspectRatio > 0.0f ? aspectRatio : 1.0f), OnScreen::kScreenHeight};
        Placing placing;
        world.each<UiElement>([&](UiElement& element) {
            for (const Entity* at = &element.entity(); at != nullptr && placing.worth.insert(at).second; at = at->parent()) {}
        });
        if (placing.worth.empty()) { return {}; }
        std::vector<Entity*> roots;
        for (Entity* entity : world.entities()) { if (entity->parent() == nullptr && placing.worth.contains(entity)) { roots.push_back(entity); } }
        for (Entity* root : ordered(std::move(roots))) { placing.add(*root, window, window, nullptr); }
        return std::move(placing.places);
    }

    // --- the player's hands -----------------------------------------------------------------------

    bool Ui::isInteractable(const Entity& element)
    {
        const auto usable = [](const auto* one) { return one != nullptr && one->interactable; };
        return element.isActive() && active<UiElement>(element) != nullptr
            && (usable(active<UiButton>(element)) || usable(active<UiToggle>(element)) || usable(active<UiSlider>(element)) || usable(active<UiTextInput>(element)));
    }

    Entity* Ui::focused() const
    {
        Entity* entity = world_->find(focused_);
        return entity != nullptr && isInteractable(*entity) ? entity : nullptr;
    }
    void Ui::focus(Entity* element)
    {
        focused_ = element != nullptr ? element->handle() : EntityHandle{};
        byKeys_ = element != nullptr;
    }
    bool Ui::isUnderPointer(const Entity& element) const { return !byKeys_ && element.handle() == hovered_; }
    bool Ui::isPressed(const Entity& element) const { return element.handle() == pressed_; }
    bool Ui::isTyping() const { const Entity* entity = focused(); return entity != nullptr && active<UiTextInput>(*entity) != nullptr; }

    bool Ui::counts(std::string_view name)
    {
        const Input& input = world_->input();
        bool down = input.raw().down.contains(name);
        const auto stick = [&](std::string_view axis, float sign) {
            const auto found = input.raw().axes.find(axis);
            return found != input.raw().axes.end() && found->second * sign > kStickPushed;
        };
        if (name == "PadDPadLeft") { down = down || stick("PadLeftX", -1.0f); }
        if (name == "PadDPadRight") { down = down || stick("PadLeftX", 1.0f); }
        if (name == "PadDPadUp") { down = down || stick("PadLeftY", 1.0f); }
        if (name == "PadDPadDown") { down = down || stick("PadLeftY", -1.0f); }
        const auto held = held_.find(name);
        if (!down) { if (held != held_.end()) { held_.erase(held); } return false; }
        if (held == held_.end()) { held_.emplace(name, kFirstRepeat); return !input.rawBefore().down.contains(name); }
        held->second -= seconds_;
        if (held->second > 0.0f) { return false; }
        held->second = kRepeat;
        return true;
    }

    void Ui::press(Entity& element)
    {
        const EntityHandle handle = element.handle();
        if (UiButton* button = active<UiButton>(element); button != nullptr && button->interactable)
        {
            button->clicked = true;
            if (!button->opens.empty()) { world_->loadScene(button->opens); }
            world_->tell({element, UiEvent::Kind::Clicked});
        }
        if (Entity* still = world_->find(handle); still == nullptr || still->isDestroyed()) { return; }
        if (UiToggle* toggle = active<UiToggle>(element); toggle != nullptr && toggle->interactable)
        {
            toggle->on = !toggle->on;
            world_->tell({element, UiEvent::Kind::Changed});
        }
    }

    void Ui::change(UiSlider& slider, float value)
    {
        if (slider.step > 0.0f) { value = slider.minimum + std::round((value - slider.minimum) / slider.step) * slider.step; }
        value = std::clamp(value, std::min(slider.minimum, slider.maximum), std::max(slider.minimum, slider.maximum));
        if (value == slider.value) { return; }
        slider.value = value;
        world_->tell({slider.entity(), UiEvent::Kind::Changed});
    }

    void Ui::slide(Entity& element, const UiBox& box, float x)
    {
        UiSlider* slider = active<UiSlider>(element);
        if (slider == nullptr || !slider->interactable) { return; }
        // The middle of the handle, which stays inside the box, is under the pointer.
        const float handle = std::min(box.height, box.width) * 0.5f, way = box.width - handle;
        const float share = way > 0.0f ? std::clamp((x - box.x - handle * 0.5f) / way, 0.0f, 1.0f) : 0.0f;
        change(*slider, slider->minimum + (slider->maximum - slider->minimum) * share);
    }

    void Ui::write(UiTextInput& input)
    {
        const std::string old = input.value;
        input.caret = std::min(input.caret, input.value.size());
        if (counts("Left")) { input.caret = before(input.value, input.caret); }
        if (counts("Right")) { input.caret = after(input.value, input.caret); }
        if (counts("Home")) { input.caret = 0; }
        if (counts("End")) { input.caret = input.value.size(); }
        if (counts("Back"))
        {
            const std::size_t from = before(input.value, input.caret);
            input.value.erase(from, input.caret - from);
            input.caret = from;
        }
        if (counts("Delete")) { input.value.erase(input.caret, after(input.value, input.caret) - input.caret); }
        const std::string& typed = world_->input().raw().typed;
        for (std::size_t at = 0; at < typed.size();)
        {
            const std::size_t end = after(typed, at);
            const std::string_view one = std::string_view{typed}.substr(at, end - at);
            at = end;
            if (static_cast<unsigned char>(one.front()) < 0x20 || one.front() == 0x7F) { continue; }
            if (characters(input.value) >= static_cast<std::size_t>(std::max(input.maximumLength, 0))) { break; }
            input.value.insert(input.caret, one);
            input.caret += one.size();
        }
        if (input.value != old) { world_->tell({input.entity(), UiEvent::Kind::Changed}); }
    }

    void Ui::move(Vector2 direction, const std::vector<UiPlace>& places)
    {
        const Entity* from = focused();
        const auto here = std::ranges::find(places, from, &UiPlace::entity);
        if (here == places.end()) { return; }
        const auto middle = [](const UiBox& box) { return Vector2{box.x + box.width * 0.5f, box.y + box.height * 0.5f}; };
        const UiPlace* best = nullptr;
        float nearest = 0.0f;
        for (const UiPlace& place : places)
        {
            if (place.entity == from || !isInteractable(*place.entity)) { continue; }
            const Vector2 way = middle(place.box) - middle(here->box);
            const float along = way.x * direction.x + way.y * direction.y, aside = std::fabs(way.x * direction.y) + std::fabs(way.y * direction.x);
            if (along <= 0.5f || aside > along * 8.0f) { continue; }
            const float distance = along + aside * 2.0f;
            if (best == nullptr || distance < nearest) { best = &place; nearest = distance; }
        }
        if (best != nullptr) { focus(best->entity); show(*best->entity); }
    }

    /** @brief Scrolls so far that all of @p element is seen. */
    void Ui::show(const Entity& element)
    {
        for (const Entity* above = element.parent(); above != nullptr; above = above->parent())
        {
            UiLayout* layout = active<UiLayout>(*above);
            if (layout == nullptr || !layout->scrolls) { continue; }
            const Vector2 surface = world_->input().raw().surface;
            const std::vector<UiPlace> places = placeUi(*world_, surface.y > 0.0f ? surface.x / surface.y : 16.0f / 9.0f);
            const auto own = std::ranges::find(places, &element, &UiPlace::entity);
            const auto outer = std::ranges::find(places, above, &UiPlace::entity);
            if (own == places.end() || outer == places.end()) { return; }
            const float top = outer->box.y + layout->padding.y, bottom = outer->box.y + outer->box.height - layout->padding.y;
            if (own->box.y < top) { layout->offset -= top - own->box.y; }
            else if (own->box.y + own->box.height > bottom) { layout->offset += own->box.y + own->box.height - bottom; }
        }
    }

    void Ui::advance(float seconds)
    {
        seconds_ = seconds;
        world_->each<UiButton>([](UiButton& button) { button.clicked = false; });
        Input& input = world_->input();
        const InputSnapshot now = input.raw(), before = input.rawBefore();
        const Vector2 surface = now.surface.x > 0.0f && now.surface.y > 0.0f ? now.surface : Vector2{1280.0f, 720.0f};
        std::vector<UiPlace> places = placeUi(*world_, surface.x / surface.y);
        if (places.empty()) { covered_ = false; hovered_ = pressed_ = focused_ = {}; known_.clear(); return; }

        // Whoever wants the focus gets it when it appears, once.
        std::vector<EntityHandle> wishing;
        for (const UiPlace& place : places)
        {
            if (!active<UiElement>(*place.entity)->focused || !isInteractable(*place.entity)) { continue; }
            wishing.push_back(place.entity->handle());
            if (std::ranges::find(known_, wishing.back()) == known_.end()) { focus(place.entity); }
        }
        known_ = std::move(wishing);

        // --- the pointer
        const float unit = OnScreen::kScreenHeight / surface.y;
        const Vector2 pointer{now.pointer.x * unit, now.pointer.y * unit};
        // A pointer that looks about in the game has nothing to do here.
        const bool free = !world_->input().holdsPointer();
        const bool down = free && now.down.contains("MouseLeft"), wasDown = before.down.contains("MouseLeft"), moved = free && now.pointer != before.pointer;
        pointerUsed_ = free && (pointerUsed_ || down || moved);
        if (moved || down) { byKeys_ = byKeys_ && !(moved || (down && !wasDown)); }
        const UiPlace* under = nullptr;
        if (pointerUsed_)
        {
            for (auto place = places.rbegin(); place != places.rend() && under == nullptr; ++place)
            {
                const Entity& entity = *place->entity;
                const bool solid = isInteractable(entity) || active<UiImage>(entity) != nullptr || active<UiButton>(entity) != nullptr;
                if (solid && place->box.common(place->seen).contains(pointer)) { under = &*place; }
            }
        }
        covered_ = under != nullptr;
        const bool usable = under != nullptr && isInteractable(*under->entity);
        hovered_ = usable ? under->entity->handle() : EntityHandle{};
        const EntityHandle hovered = hovered_;
        if (down && !wasDown)
        {
            pressed_ = hovered;
            if (usable) { focused_ = hovered; }
            else if (isTyping()) { focused_ = {}; }
            if (usable) { if (UiTextInput* text = active<UiTextInput>(*under->entity)) { text->caret = std::string::npos; } }
        }
        // The innermost list under the pointer, also between two of its rows.
        for (auto place = places.rbegin(); now.wheel != 0.0f && pointerUsed_ && place != places.rend(); ++place)
        {
            UiLayout* layout = active<UiLayout>(*place->entity);
            if (layout != nullptr && layout->scrolls && place->box.common(place->seen).contains(pointer)) { layout->offset -= now.wheel * 40.0f; break; }
        }
        // A press that began on the interface does not shoot, and neither does its end.
        if (covered_ && down) { input.swallow("MouseLeft"); }
        if (Entity* held = world_->find(pressed_))
        {
            input.swallow("MouseLeft");
            if (down)
            {
                const auto place = std::ranges::find(places, held, &UiPlace::entity);
                if (place != places.end()) { slide(*held, place->box, pointer.x); }
            }
            else
            {
                pressed_ = {};
                if (wasDown && held->handle() == hovered) { press(*held); }
            }
        }

        // --- the keys. What was told above may have changed who has them.
        Entity* own = focused();
        if (own == nullptr) { held_.clear(); return; }
        const bool typing = isTyping();
        const auto taken = [&](std::string_view name) { const bool found = counts(name); if (now.down.contains(name)) { input.swallow(name); } return found; };
        const auto any = [&](std::initializer_list<std::string_view> names) { bool found = false; for (const std::string_view name : names) { found = taken(name) || found; } return found; };
        const auto pushed = [&](std::initializer_list<std::string_view> names) {  // Not again while it is held.
            bool found = false;
            for (const std::string_view name : names) { if (now.down.contains(name)) { found = found || !before.down.contains(name); input.swallow(name); } }
            return found;
        };
        input.swallowAxes();
        if (typing)
        {
            write(*active<UiTextInput>(*own));
            if (pushed({"Enter"}) && focused() == own) { world_->tell({*own, UiEvent::Kind::Submitted}); }
        }
        else if (pushed({"Enter", "Space", "PadA"})) { byKeys_ = true; press(*own); }
        own = focused();
        if (own == nullptr) { if (typing) { input.swallowKeys(); } return; }

        UiSlider* slider = active<UiSlider>(*own);
        const bool sliding = slider != nullptr && slider->interactable;
        const float step = sliding ? (slider->step > 0.0f ? slider->step : (slider->maximum - slider->minimum) * 0.05f) : 0.0f;
        const bool left = typing ? any({"PadDPadLeft"}) : any({"Left", "PadDPadLeft"}), right = typing ? any({"PadDPadRight"}) : any({"Right", "PadDPadRight"});
        const bool up = any({"Up", "PadDPadUp"}), lower = any({"Down", "PadDPadDown"}), next = any({"Tab"});
        if (left || right)
        {
            if (sliding) { byKeys_ = true; change(*slider, slider->value + (right ? step : -step)); }
            else { move({right ? 1.0f : -1.0f, 0.0f}, places); }
        }
        if (up || lower) { move({0.0f, lower ? 1.0f : -1.0f}, places); }
        if (next)
        {
            std::vector<Entity*> usables;
            for (const UiPlace& place : places) { if (!place.entity->isDestroyed() && isInteractable(*place.entity)) { usables.push_back(place.entity); } }
            const auto at = std::ranges::find(usables, focused());
            if (at != usables.end())
            {
                const bool back = now.down.contains("LeftShift") || now.down.contains("RightShift");
                const std::size_t index = static_cast<std::size_t>(at - usables.begin());
                Entity* chosen = usables[(index + (back ? usables.size() - 1 : 1)) % usables.size()];
                focus(chosen);
                show(*chosen);
            }
        }
        if (typing || isTyping()) { input.swallowKeys(); }
    }
}
