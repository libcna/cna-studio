// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file Ui.hpp
 * @brief Menus, scores and dialogs on the window of a game.
 *
 * An entity with a `UiElement` has a box on the window. The box lies in the one of the nearest element above it, or
 * in the window, which is `OnScreen::kScreenHeight` units high whatever its size. What the box shows are other
 * components on the same entity: a `UiImage`, a `Text`, a `UiSlider`. Later siblings lie over earlier ones, children
 * over their parents.
 *
 * What the player does is told to the behaviours of the element and of all it is in, by `Behaviour::onUi`; so one
 * behaviour at the top of a menu hears of all its buttons. Mouse, keyboard and gamepad work without any setup.
 */

#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/Fonts.hpp"

namespace CNA::Gameplay
{
    /** @brief A part of the window, in units from its top left corner, +Y down whatever the scene does. */
    struct UiBox
    {
        float x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f;
        [[nodiscard]] bool contains(Vector2 point) const { return point.x >= x && point.y >= y && point.x < x + width && point.y < y + height; }
        [[nodiscard]] UiBox common(const UiBox& other) const;
        [[nodiscard]] bool isEmpty() const { return !(width > 0.0f) || !(height > 0.0f); }
    };

    enum class UiStretch { None, Width, Height, Both };

    class UiElement final : public Component
    {
    public:
        static void describe(ComponentType<UiElement>& type);
        Vector2 size{200.0f, 50.0f};
        /** @brief Which point of the box lies on the same point of what it is in, moved by the entity's position. */
        ScreenAnchor anchor = ScreenAnchor::Center;
        UiStretch stretch = UiStretch::None;  ///< As wide or as high as what it is in,
        Vector2 margin;                       ///< but for so much on either side.
        /** @brief Has the keys and the gamepad when it appears. Until something has them, they stay the game's. */
        bool focused = false;
        /** @brief Drawn over the curtain, it and what is in it: what is to be read while the picture is dark, as the
            word a game shows while its next scene is read. A scene is read with the curtain closed, and the last
            picture stays on the window for as long as that takes. */
        bool overCurtain = false;
    };

    enum class UiDirection { Column, Row, Grid };
    enum class UiGather { Begin, Middle, End };

    /** @brief Puts the elements inside this one after another; their own positions do not count then. */
    class UiLayout final : public Component
    {
    public:
        static void describe(ComponentType<UiLayout>& type);
        UiDirection direction = UiDirection::Column;
        UiGather gather = UiGather::Begin;
        float spacing = 10.0f;
        Vector2 padding{10.0f, 10.0f};
        int columns = 3;      ///< Of a grid.
        bool scrolls = false; ///< Shows only what fits. The wheel, dragging and the focus move the rest.

        float offset = 0.0f;  ///< How far it is scrolled.
    };

    /** @brief A picture, or without one a plain box. */
    class UiImage final : public Component
    {
    public:
        static void describe(ComponentType<UiImage>& type);
        AssetRef texture;
        Color color;
        int border = 0;          ///< So many texels along the edges keep their size when the box is larger.
        bool keepShape = false;  ///< Rather smaller than the box than out of proportion.
    };

    /** @brief Can be pressed. Its colours take the place of the `UiImage`'s. */
    class UiButton final : public Component
    {
    public:
        static void describe(ComponentType<UiButton>& type);
        bool interactable = true;
        Color highlighted{120, 160, 220, 255};
        Color pressed{70, 110, 170, 255};
        Color disabled{90, 90, 90, 160};
        std::string opens;  ///< A scene to go to, such as "Scenes/Level1.cnascene". Needs no behaviour.
        /** @brief In this frame, by any device. */
        [[nodiscard]] bool wasClicked() const { return clicked; }
        bool clicked = false;
    };

    /** @brief A box to tick. Its `Text` stands to the right of it. */
    class UiToggle final : public Component
    {
    public:
        static void describe(ComponentType<UiToggle>& type);
        bool on = false;
        bool interactable = true;
        Color box{50, 60, 80, 255};
        Color mark{120, 200, 130, 255};
    };

    class UiSlider final : public Component
    {
    public:
        static void describe(ComponentType<UiSlider>& type);
        float value = 0.5f;
        float minimum = 0.0f;
        float maximum = 1.0f;
        float step = 0.0f;  ///< 0: any value. The keys move by a twentieth then.
        bool interactable = true;
        Color track{50, 60, 80, 255};
        Color fill{120, 160, 220, 255};
        Color handle;
        [[nodiscard]] float share() const;
    };

    /** @brief Shows how much there is: health, time, loading. */
    class UiProgress final : public Component
    {
    public:
        static void describe(ComponentType<UiProgress>& type);
        float value = 1.0f;
        float maximum = 1.0f;
        Color background{50, 60, 80, 255};
        Color fill{120, 200, 130, 255};
    };

    /** @brief A line the player writes, in the font of the `Text` beside it, whose words are the hint while it is empty. */
    class UiTextInput final : public Component
    {
    public:
        static void describe(ComponentType<UiTextInput>& type);
        std::string value;  ///< UTF-8.
        int maximumLength = 32;  ///< Characters.
        bool interactable = true;
        std::size_t caret = std::string::npos;  ///< Bytes from the beginning; the end when beyond it.
    };

    struct UiEvent
    {
        enum class Kind { Clicked, Changed, Submitted };
        Entity& element;
        Kind kind = Kind::Clicked;  ///< A button; a toggle, a slider, a text; Enter in a text.
    };

    /** @brief Where an element is. */
    struct UiPlace
    {
        Entity* entity = nullptr;
        UiBox box;
        UiBox seen;  ///< The part of the window it may show itself in.
    };

    /** @brief Every element that is on, in the order they are drawn, in a window of the given width / height. */
    [[nodiscard]] std::vector<UiPlace> placeUi(const World& world, float aspectRatio);

    /** @brief What the player does with the elements of a world. */
    class Ui
    {
    public:
        explicit Ui(World& world) : world_(&world) {}

        /** @brief Has the keys and the gamepad. */
        [[nodiscard]] Entity* focused() const;
        void focus(Entity* element);
        [[nodiscard]] bool isFocused(const Entity& element) const { return focused() == &element; }
        [[nodiscard]] bool isUnderPointer(const Entity& element) const;
        [[nodiscard]] bool isPressed(const Entity& element) const;
        /** @brief Whether the pointer is over an element rather than over the scene. */
        [[nodiscard]] bool hasPointer() const { return covered_; }
        /** @brief Whether keys write a text now, and not what the input map says. */
        [[nodiscard]] bool isTyping() const;

        /** @brief The world calls this at the beginning of a frame, with the time that passed whatever its `timeScale`. */
        void advance(float seconds);

    private:
        [[nodiscard]] static bool isInteractable(const Entity& element);
        void press(Entity& element);
        void slide(Entity& element, const UiBox& box, float x);
        void change(UiSlider& slider, float value);
        void write(UiTextInput& input);
        void move(Vector2 direction, const std::vector<UiPlace>& places);
        void show(const Entity& element);
        /** @brief Whether @p name was just pressed, or is held long enough to count again. */
        [[nodiscard]] bool counts(std::string_view name);

        World* world_;
        EntityHandle focused_, hovered_, pressed_;
        bool covered_ = false;
        bool pointerUsed_ = false;  ///< Without a mouse, the pointer stands in a corner and means nothing.
        bool byKeys_ = false;
        std::map<std::string, float, std::less<>> held_;  ///< Seconds until a held key counts again.
        float seconds_ = 0.0f;
        std::vector<EntityHandle> known_;  ///< Those that wished for the focus and got it.
    };
}
