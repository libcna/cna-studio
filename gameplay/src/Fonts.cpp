// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Fonts.hpp"

#include "CNA/Studio/Assets/AssetDatabase.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <unordered_map>
#include <utility>

// The functions are static: whoever else is in the program may have a copy of its own.
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "stb_truetype.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace CNA::Gameplay
{
    namespace
    {
        constexpr char32_t kReplacement = 0xFFFD;

        /** @brief The next character of UTF-8; what is none becomes U+FFFD, a byte at a time. */
        char32_t next(const std::string& text, std::size_t& at)
        {
            const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
            const unsigned char first = byte(at++);
            if (first < 0x80) { return first; }
            const int more = first >= 0xF0 && first < 0xF5 ? 3 : first >= 0xE0 && first < 0xF0 ? 2 : first >= 0xC2 && first < 0xE0 ? 1 : 0;
            if (more == 0 || at + static_cast<std::size_t>(more) > text.size()) { return kReplacement; }
            char32_t value = first & (0x3F >> more);
            for (int i = 0; i < more; ++i)
            {
                const unsigned char following = byte(at + static_cast<std::size_t>(i));
                if ((following & 0xC0) != 0x80) { return kReplacement; }
                value = value << 6 | (following & 0x3F);
            }
            constexpr char32_t kLeast[] = {0, 0x80, 0x800, 0x10000};
            if (value < kLeast[more] || value > 0x10FFFF || (value >= 0xD800 && value < 0xE000)) { return kReplacement; }
            at += static_cast<std::size_t>(more);
            return value;
        }

        struct Face
        {
            std::vector<unsigned char> bytes;
            stbtt_fontinfo info{};
            bool kerning = true;
        };
    }

    struct Fonts::Impl
    {
        const Studio::AssetDatabase& assets;
        std::unordered_map<Uuid, std::unique_ptr<Face>> faces;  ///< Null: tried and failed.
        std::vector<std::string> problems;

        Face* face(const Uuid& id)
        {
            if (!id.isValid()) { return nullptr; }
            if (const auto found = faces.find(id); found != faces.end()) { return found->second.get(); }
            std::unique_ptr<Face>& slot = faces[id];
            const Studio::AssetRecord* asset = assets.find(id);
            if (asset == nullptr) { problems.push_back("font " + id.toString() + " is not in the project"); return nullptr; }
            auto made = std::make_unique<Face>();
            std::ifstream file{assets.resolvePath(asset->sourcePath), std::ios::binary};
            made->bytes.assign(std::istreambuf_iterator<char>{file}, {});
            // The library trusts offsets in the file; a file too short to have a table is refused here.
            const int start = made->bytes.size() > 512 ? stbtt_GetFontOffsetForIndex(made->bytes.data(), 0) : -1;
            if (start < 0 || stbtt_InitFont(&made->info, made->bytes.data(), start) == 0) { problems.push_back("'" + asset->sourcePath + "' is not a font that can be read"); return nullptr; }
            made->kerning = asset->importerSettings["useKerning"].asBoolean(true);
            slot = std::move(made);
            return slot.get();
        }
    };

    Fonts::Fonts(const Studio::AssetDatabase& assets) : impl_(std::make_unique<Impl>(assets)) {}
    Fonts::~Fonts() = default;

    TextLayout Fonts::layout(const Text& text)
    {
        TextLayout made;
        const Face* face = impl_->face(text.font.id);
        if (face == nullptr || !(text.size > 0.0f)) { return made; }
        int ascent = 0, descent = 0, gap = 0;
        stbtt_GetFontVMetrics(&face->info, &ascent, &descent, &gap);
        const float scale = stbtt_ScaleForMappingEmToPixels(&face->info, text.size);
        const float lineHeight = static_cast<float>(ascent - descent + gap) * scale;

        struct Line { std::size_t begin; float width; };
        std::vector<Line> lines{{0, 0.0f}};
        float x = 0.0f, y = static_cast<float>(ascent) * scale;
        int before = 0;
        for (std::size_t at = 0; at < text.text.size();)
        {
            const char32_t character = next(text.text, at);
            if (character == U'\r') { continue; }
            if (character == U'\n')
            {
                lines.back().width = x;
                lines.push_back({made.glyphs.size(), 0.0f});
                x = 0.0f;
                y += lineHeight;
                before = 0;
                continue;
            }
            const int index = stbtt_FindGlyphIndex(&face->info, static_cast<int>(character));
            if (before != 0 && face->kerning) { x += static_cast<float>(stbtt_GetGlyphKernAdvance(&face->info, before, index)) * scale; }
            if (stbtt_IsGlyphEmpty(&face->info, index) == 0) { made.glyphs.push_back({character, x, y}); }
            int advance = 0, bearing = 0;
            stbtt_GetGlyphHMetrics(&face->info, index, &advance, &bearing);
            x += static_cast<float>(advance) * scale;
            before = index;
        }
        lines.back().width = x;
        for (const Line& line : lines) { made.size.x = std::max(made.size.x, line.width); }
        made.size.y = lineHeight * static_cast<float>(lines.size());

        const float share = text.alignment == TextAlignment::Left ? 0.0f : text.alignment == TextAlignment::Center ? 0.5f : 1.0f;
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            const std::size_t end = i + 1 < lines.size() ? lines[i + 1].begin : made.glyphs.size();
            for (std::size_t k = lines[i].begin; k < end; ++k) { made.glyphs[k].x += (made.size.x - lines[i].width) * share; }
        }
        return made;
    }

    GlyphImage Fonts::glyph(const Uuid& font, char32_t character, int pixels)
    {
        GlyphImage image;
        const Face* face = impl_->face(font);
        if (face == nullptr || pixels <= 0) { return image; }
        const float scale = stbtt_ScaleForMappingEmToPixels(&face->info, static_cast<float>(pixels));
        const int index = stbtt_FindGlyphIndex(&face->info, static_cast<int>(character));
        int right = 0, bottom = 0;
        stbtt_GetGlyphBitmapBox(&face->info, index, scale, scale, &image.left, &image.top, &right, &bottom);
        image.width = std::max(right - image.left, 0);
        image.height = std::max(bottom - image.top, 0);
        image.coverage.assign(static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height), 0);
        if (!image.coverage.empty()) { stbtt_MakeGlyphBitmap(&face->info, image.coverage.data(), image.width, image.height, image.width, scale, scale, index); }
        return image;
    }

    void Fonts::invalidate(const Uuid& font)
    {
        if (font.isValid()) { impl_->faces.erase(font); }
        else { impl_->faces.clear(); }
    }

    std::vector<std::string> Fonts::takeProblems() { return std::exchange(impl_->problems, {}); }
}
