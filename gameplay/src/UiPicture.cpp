// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/SceneView.hpp"
#include "CNA/Gameplay/Ui.hpp"

#include <algorithm>

namespace CNA::Gameplay
{
    namespace
    {
        constexpr Color kFocus{255, 220, 120, 255};

        template <typename T>
        const T* active(const Entity& entity)
        {
            const T* found = entity.get<T>();
            return found != nullptr && found->isActive() ? found : nullptr;
        }

        /** @brief Turns boxes of the window into quads of `screenCamera`, cut to what may be seen. */
        struct Canvas
        {
            std::vector<SpriteQuad>& quads;
            Vector2 half;
            const TextureSizeProvider& sizes;
            const TextLayoutProvider& texts;
            Entity* entity = nullptr;
            UiBox seen;

            [[nodiscard]] Vector3 at(float x, float y) const { return {x - half.x, half.y - y, 0.0f}; }

            SpriteQuad* add(const UiBox& box, Color color, Vector2 from = {0.0f, 0.0f}, Vector2 to = {1.0f, 1.0f})
            {
                const UiBox cut = box.common(seen);
                if (cut.isEmpty()) { return nullptr; }
                const auto u = [&](float x) { return from.x + (to.x - from.x) * (x - box.x) / box.width; };
                const auto v = [&](float y) { return from.y + (to.y - from.y) * (y - box.y) / box.height; };
                const float right = cut.x + cut.width, bottom = cut.y + cut.height;
                SpriteQuad quad;
                quad.entity = entity;
                quad.plain = true;
                quad.tint = color;
                quad.corners = {at(cut.x, cut.y), at(right, cut.y), at(right, bottom), at(cut.x, bottom)};
                quad.uv = {{{u(cut.x), v(cut.y)}, {u(right), v(cut.y)}, {u(right), v(bottom)}, {u(cut.x), v(bottom)}}};
                quads.push_back(std::move(quad));
                return &quads.back();
            }

            void picture(const UiImage& image, const UiBox& box, Color color)
            {
                if (!image.texture.isSet()) { add(box, color); return; }
                const Vector2 size = sizes ? sizes(image.texture.id) : Vector2{};
                if (!(size.x > 0.0f) || !(size.y > 0.0f))
                {
                    if (SpriteQuad* quad = add(box, color)) { quad->plain = false; quad->missing = true; quad->texture = image.texture.id; }
                    return;
                }
                UiBox place = box;
                if (image.keepShape)
                {
                    const float scale = std::min(box.width / size.x, box.height / size.y);
                    place = {box.x + (box.width - size.x * scale) * 0.5f, box.y + (box.height - size.y * scale) * 0.5f, size.x * scale, size.y * scale};
                }
                const auto part = [&](const UiBox& where, Vector2 from, Vector2 to) {
                    if (SpriteQuad* quad = add(where, color, from, to)) { quad->plain = false; quad->texture = image.texture.id; }
                };
                const float border = std::min({static_cast<float>(std::max(image.border, 0)), size.x * 0.5f, size.y * 0.5f, place.width * 0.5f, place.height * 0.5f});
                if (!(border > 0.0f) || image.keepShape) { part(place, {0.0f, 0.0f}, {1.0f, 1.0f}); return; }
                const std::array<float, 4> x{0.0f, border, place.width - border, place.width}, y{0.0f, border, place.height - border, place.height};
                const std::array<float, 4> u{0.0f, border / size.x, 1.0f - border / size.x, 1.0f}, v{0.0f, border / size.y, 1.0f - border / size.y, 1.0f};
                for (std::size_t row = 0; row < 3; ++row)
                {
                    for (std::size_t column = 0; column < 3; ++column)
                    {
                        part({place.x + x[column], place.y + y[row], x[column + 1] - x[column], y[row + 1] - y[row]}, {u[column], v[row]}, {u[column + 1], v[row + 1]});
                    }
                }
            }

            /** @param shift To the left, for a line longer than its box. */
            void words(const Text& style, const std::string& text, const UiBox& box, Color color, bool wraps = true, float shift = 0.0f)
            {
                if (text.empty()) { return; }
                Text shown;
                shown.text = text;
                shown.font = style.font;
                shown.size = style.size;
                shown.alignment = style.alignment;
                if (wraps) { shown.width = std::max(box.width, 1.0f); }
                TextLayout layout = texts ? texts(shown) : TextLayout{};
                if (!(layout.size.y > 0.0f))
                {
                    if (SpriteQuad* quad = add({box.x, box.y, std::min(style.size, box.width), std::min(style.size, box.height)}, color)) { quad->plain = false; quad->missing = true; }
                    return;
                }
                if (layout.glyphs.empty()) { return; }
                const float x = box.x + (box.width - layout.size.x) * 0.5f * static_cast<float>(shift > 0.0f ? 0 : static_cast<int>(style.alignment)) - shift;
                const float y = box.y + (box.height - layout.size.y) * 0.5f * static_cast<float>(style.origin);
                const UiBox cut = box.common(seen);
                if (cut.isEmpty()) { return; }
                SpriteQuad quad;
                quad.entity = entity;
                quad.tint = color;
                quad.text = &style;
                quad.corners = {at(x, y), at(x + layout.size.x, y), at(x + layout.size.x, y + layout.size.y), at(x, y + layout.size.y)};
                quad.uv = {{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
                // Letters may reach a little beyond their lines; only what scrolls or is written is cut at the box.
                const UiBox limit = wraps ? seen : cut;
                quad.cut = std::array{at(limit.x, limit.y), at(limit.x + limit.width, limit.y + limit.height)};
                quad.layout = std::move(layout);
                quads.push_back(std::move(quad));
            }

            void frame(const UiBox& box, float width, Color color)
            {
                add({box.x, box.y, box.width, width}, color);
                add({box.x, box.y + box.height - width, box.width, width}, color);
                add({box.x, box.y + width, width, box.height - width * 2.0f}, color);
                add({box.x + box.width - width, box.y + width, width, box.height - width * 2.0f}, color);
            }
        };
    }

    std::vector<SpriteQuad> uiQuads(const World& world, float aspectRatio, const TextureSizeProvider& sizes, const TextLayoutProvider& texts)
    {
        std::vector<SpriteQuad> quads;
        const float aspect = aspectRatio > 0.0f ? aspectRatio : 1.0f;
        Canvas canvas{quads, {OnScreen::kScreenHeight * aspect * 0.5f, OnScreen::kScreenHeight * 0.5f}, sizes, texts, nullptr, {}};
        const Ui& ui = world.ui();
        const std::vector<UiPlace> places = placeUi(world, aspect);
        // Whether an element, or one it is in, is to be seen over the curtain.
        const auto over = [](const Entity& entity) {
            for (const Entity* at = &entity; at != nullptr; at = at->parent())
            {
                if (const UiElement* element = at->get<UiElement>(); element != nullptr && element->overCurtain) { return true; }
            }
            return false;
        };
        // Twice through what is placed: first what the curtain covers, then the curtain, then what lies over it.
        for (int pass = 0; pass < 2; ++pass)
        {
        if (pass == 1 && world.curtain() > 0.0f)
        {
            canvas.entity = nullptr;
            canvas.seen = {0.0f, 0.0f, OnScreen::kScreenHeight * aspect, OnScreen::kScreenHeight};
            canvas.add(canvas.seen, {0, 0, 0, static_cast<std::uint8_t>(std::lround(std::min(world.curtain(), 1.0f) * 255.0f))});
        }
        for (const UiPlace& place : places)
        {
            if (over(*place.entity) != (pass == 1)) { continue; }
            const Entity& entity = *place.entity;
            canvas.entity = place.entity;
            canvas.seen = place.seen;
            const bool focused = ui.isFocused(entity);
            UiBox forText = place.box;

            const UiButton* button = active<UiButton>(entity);
            const UiImage* image = active<UiImage>(entity);
            if (image != nullptr)
            {
                Color color = image->color;
                if (button != nullptr)
                {
                    if (!button->interactable) { color = button->disabled; }
                    else if (ui.isPressed(entity) && ui.isUnderPointer(entity)) { color = button->pressed; }
                    else if (ui.isUnderPointer(entity) || focused) { color = button->highlighted; }
                }
                const std::size_t first = quads.size();
                canvas.picture(*image, place.box, color);
                // A picture turns with its entity, about the middle of its box: the needle of a dial, an arrow that points
                // the way. Anticlockwise, as everything in a scene turns about Z.
                if (const float turn = Studio::zRotationOf(entity.transform().rotation); std::fabs(turn) > 1.0e-4f)
                {
                    const Vector3 middle = canvas.at(place.box.x + place.box.width * 0.5f, place.box.y + place.box.height * 0.5f);
                    const float c = std::cos(turn), s = std::sin(turn);
                    for (std::size_t i = first; i < quads.size(); ++i)
                    {
                        for (Vector3& corner : quads[i].corners)
                        {
                            const float x = corner.x - middle.x, y = corner.y - middle.y;
                            corner = {middle.x + x * c - y * s, middle.y + x * s + y * c, corner.z};
                        }
                    }
                }
            }
            if (const UiProgress* progress = active<UiProgress>(entity))
            {
                const float share = progress->maximum > 0.0f ? std::clamp(progress->value / progress->maximum, 0.0f, 1.0f) : 0.0f;
                canvas.add(place.box, progress->background);
                canvas.add({place.box.x, place.box.y, place.box.width * share, place.box.height}, progress->fill);
            }
            if (const UiSlider* slider = active<UiSlider>(entity))
            {
                const UiBox& box = place.box;
                const float handle = std::min(box.height, box.width) * 0.5f, thick = box.height * 0.3f, at = (box.width - handle) * slider->share();
                const float top = box.y + (box.height - thick) * 0.5f;
                canvas.add({box.x, top, box.width, thick}, slider->track);
                canvas.add({box.x, top, at + handle * 0.5f, thick}, slider->fill);
                Color color = slider->handle;
                if (!slider->interactable) { color.a = static_cast<std::uint8_t>(color.a / 2); }
                canvas.add({box.x + at, box.y, handle, box.height}, focused ? kFocus : color);
            }
            if (const UiToggle* toggle = active<UiToggle>(entity))
            {
                const float side = std::min(place.box.height, place.box.width);
                const UiBox box{place.box.x, place.box.y + (place.box.height - side) * 0.5f, side, side};
                canvas.add(box, toggle->box);
                if (toggle->on) { canvas.add({box.x + side * 0.22f, box.y + side * 0.22f, side * 0.56f, side * 0.56f}, toggle->mark); }
                if (focused) { canvas.frame(box, 2.0f, kFocus); }
                forText.x += side + 10.0f;
                forText.width = std::max(forText.width - side - 10.0f, 0.0f);
            }
            const Text* text = active<Text>(entity);
            if (const UiTextInput* input = active<UiTextInput>(entity); input != nullptr && text != nullptr)
            {
                const UiBox inside{forText.x + 8.0f, forText.y, std::max(forText.width - 16.0f, 0.0f), forText.height};
                Text line;
                line.font = text->font;
                line.size = text->size;
                line.text = input->value.substr(0, std::min(input->caret, input->value.size()));
                const TextLayout to = texts ? texts(line) : TextLayout{};
                const float shift = focused ? std::max(to.size.x + 2.0f - inside.width, 0.0f) : 0.0f;
                if (input->value.empty()) { Color hint = text->color; hint.a = static_cast<std::uint8_t>(hint.a / 2); canvas.words(*text, text->text, inside, hint, false); }
                else { canvas.words(*text, input->value, inside, text->color, false, shift); }
                if (focused)
                {
                    line.text = input->value;
                    const float whole = texts ? texts(line).size.x : 0.0f;
                    const float from = shift > 0.0f ? -shift : (inside.width - whole) * 0.5f * static_cast<float>(text->alignment);
                    canvas.add({inside.x + from + to.size.x, inside.y + inside.height * 0.15f, 2.0f, inside.height * 0.7f}, text->color);
                    canvas.frame(place.box, 2.0f, kFocus);
                }
            }
            else if (text != nullptr) { canvas.words(*text, text->text, forText, text->color); }
            if (button != nullptr && image == nullptr && focused) { canvas.frame(place.box, 2.0f, kFocus); }
        }
        }
        return quads;
    }
}
