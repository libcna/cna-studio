// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/SceneView.hpp"
#include "CNA/Studio/Assets/AssetDatabase.hpp"

#include <filesystem>
#include <fstream>

using namespace CNA::Gameplay;
namespace fs = std::filesystem;

namespace
{
    /** @brief A project of one font, and of a file that only says that it is one. */
    struct Type
    {
        Type() : root(fs::temp_directory_path() / "cna-gameplay-text")
        {
            fs::remove_all(root);
            fs::create_directories(root / "Assets");
            fs::copy_file(fs::path{CNA_STUDIO_SOURCE_ROOT} / "third_party/fonts/IBMPlexSans-Regular.ttf", root / "Assets/Plex.ttf");
            std::ofstream{root / "Assets/Broken.ttf"} << std::string(4000, 'x');
            assets.setProjectRoot(root.string());
            (void)assets.scan();
            font.id = assets.findByPath("Assets/Plex.ttf")->id;
            fonts = std::make_unique<Fonts>(assets);
        }
        ~Type() { fs::remove_all(root); }

        TextLayout lay(const std::string& words, TextAlignment alignment = TextAlignment::Left)
        {
            Text text;
            text.text = words;
            text.font = font;
            text.size = 20.0f;
            text.alignment = alignment;
            return fonts->layout(text);
        }

        fs::path root;
        CNA::Studio::AssetDatabase assets;
        CNA::Gameplay::AssetRef font;
        std::unique_ptr<Fonts> fonts;
    };

    bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }
}

CNA_STUDIO_TEST(TextIsLaidOutInLinesOfTheFont)
{
    Type type;
    const TextLayout one = type.lay("Score 10"), two = type.lay("Score 10\nHi");
    CNA_STUDIO_EXPECT_EQ(one.glyphs.size(), std::size_t{7});  // Not the space.
    CNA_STUDIO_EXPECT(near(two.size.x, one.size.x) && near(two.size.y, one.size.y * 2.0f));
    CNA_STUDIO_EXPECT(one.size.y > 20.0f && one.size.y < 32.0f && one.size.x > 60.0f && one.size.x < 100.0f);
    CNA_STUDIO_EXPECT(near(two.glyphs[7].x, 0.0f) && near(two.glyphs[7].y - two.glyphs[0].y, one.size.y));
    const TextLayout right = type.lay("Score 10\nHi", TextAlignment::Right), middle = type.lay("Score 10\nHi", TextAlignment::Center);
    CNA_STUDIO_EXPECT(near(right.glyphs[7].x, one.size.x - type.lay("Hi").size.x));
    CNA_STUDIO_EXPECT(near(middle.glyphs[7].x * 2.0f, right.glyphs[7].x));
}

CNA_STUDIO_TEST(TextIsUtf8AndBrokenBytesDoNotStopIt)
{
    Type type;
    const TextLayout czech = type.lay("\u017elu\u0165");
    CNA_STUDIO_EXPECT_EQ(czech.glyphs.size(), std::size_t{4});
    CNA_STUDIO_EXPECT(czech.glyphs[0].character == U'\u017e' && czech.glyphs[3].character == U'\u0165');
    for (const char* broken : {"a\xC5", "a\xFF", "a\xE2\x82", "a\xED\xA0\x80", "a\xC0\x80", "a\xF4\x90\x80\x80"})
    {
        const TextLayout made = type.lay(std::string{broken} + "b");
        CNA_STUDIO_EXPECT(!made.glyphs.empty() && made.glyphs.front().character == U'a' && made.glyphs.back().character == U'b');
    }
    CNA_STUDIO_EXPECT(type.lay("").glyphs.empty());
}

CNA_STUDIO_TEST(AFontThatCannotBeReadIsAProblemSaidOnce)
{
    Type type;
    const CNA::Gameplay::AssetRef good = type.font;
    type.font.id = type.assets.findByPath("Assets/Broken.ttf")->id;
    CNA_STUDIO_EXPECT(type.lay("a").glyphs.empty() && type.lay("b").glyphs.empty());
    CNA_STUDIO_EXPECT_EQ(type.fonts->takeProblems().size(), std::size_t{1});
    // Once its file is right and Studio says so, it is read.
    fs::copy_file(type.root / "Assets/Plex.ttf", type.root / "Assets/Broken.ttf", fs::copy_options::overwrite_existing);
    type.fonts->invalidate(type.font.id);
    CNA_STUDIO_EXPECT(type.lay("a").glyphs.size() == 1 && type.fonts->takeProblems().empty());
    type.font = good;
    const GlyphImage dot = type.fonts->glyph(good.id, U'.', 40), letter = type.fonts->glyph(good.id, U'H', 40);
    CNA_STUDIO_EXPECT(dot.height > 2 && dot.height < 9 && letter.height > 24 && letter.height < 34);
    CNA_STUDIO_EXPECT(letter.top == -letter.height);
}

CNA_STUDIO_TEST(TextOnScreenKeepsToItsPlaceInTheWindow)
{
    Type type;
    const TextLayoutProvider texts = [&](const Text& text) { return type.fonts->layout(text); };
    World world{std::make_shared<ComponentTypes>()};
    const auto words = [&](Entity& entity) {
        Text& text = entity.add<Text>();
        text.font = type.font;
    };
    Entity& corner = world.createEntity("Corner");
    corner.add<OnScreen>().anchor = ScreenAnchor::BottomRight;
    corner.transform().position = {-10, 40, 0};
    Entity& inside = world.createEntity("Inside");
    inside.setParent(&corner, false);
    words(inside);
    Entity& scene = world.createEntity("Scene");
    words(scene);

    const auto inScene = spriteQuads(world, {}, texts);
    CNA_STUDIO_EXPECT(inScene.size() == 1 && inScene[0].entity == &scene && inScene[0].text != nullptr);
    for (const float aspect : {1.0f, 16.0f / 9.0f})
    {
        const auto over = screenQuads(world, aspect, {}, texts);
        CNA_STUDIO_EXPECT(over.size() == 1 && over[0].entity == &inside);
        // Ten left of the right edge and forty above the bottom, in a window twice 720 high.
        const Vector2 size{1440.0f * aspect, 1440.0f};
        const auto at = project(screenCamera(aspect), over[0].corners[0], size);
        CNA_STUDIO_EXPECT(at && std::fabs(at->x - (size.x - 20.0f)) < 0.1f && std::fabs(at->y - (size.y - 80.0f)) < 0.1f);
        const auto hits = pickQuads(over, pointerRay(screenCamera(aspect), {at->x + 5.0f, at->y + 5.0f}, size));
        CNA_STUDIO_EXPECT(hits.size() == 1 && hits[0].entity == &inside);
    }
    // Without its font there is still something to see and to click.
    inside.get<Text>()->font = {};
    const auto over = screenQuads(world, 1.0f, {}, texts);
    CNA_STUDIO_EXPECT(over.size() == 1 && over[0].missing && over[0].text == nullptr);
}
