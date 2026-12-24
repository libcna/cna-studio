// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Components.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

/**
 * @file
 * @brief Text as places of characters, and characters as pictures. No graphics device is involved.
 */
namespace CNA::Studio { class AssetDatabase; }

namespace CNA::Gameplay
{
    /** @brief Where the characters of a text are. Units of the scene, from the top left of the box, +Y down. */
    struct TextLayout
    {
        struct Glyph
        {
            char32_t character = 0;
            float x = 0.0f;  ///< Where the pen stands,
            float y = 0.0f;  ///< on the base line.
            Uuid font;       ///< The text's, or another of the project's that has the character.
        };
        Vector2 size;
        std::vector<Glyph> glyphs;  ///< Without those that show nothing.
    };

    /** @brief One character as it covers pixels. Its place is relative to the pen. */
    struct GlyphImage
    {
        int left = 0;
        int top = 0;  ///< Negative above the base line.
        int width = 0;
        int height = 0;
        std::vector<std::uint8_t> coverage;
    };

    /** @brief The project's fonts (TrueType and OpenType), read when they are first asked for. */
    class Fonts
    {
    public:
        explicit Fonts(const Studio::AssetDatabase& assets);
        ~Fonts();
        Fonts(const Fonts&) = delete;
        Fonts& operator=(const Fonts&) = delete;

        /** @brief Empty when the font cannot be read. */
        [[nodiscard]] TextLayout layout(const Text& text);
        /** @param pixels The font's size: the height of its em square. */
        [[nodiscard]] GlyphImage glyph(const Uuid& font, char32_t character, int pixels);

        /** @brief Reads @p font again when it is asked for next; every font when the id is invalid. */
        void invalidate(const Uuid& font);
        [[nodiscard]] std::vector<std::string> takeProblems();

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

    using TextLayoutProvider = std::function<TextLayout(const Text&)>;
}
