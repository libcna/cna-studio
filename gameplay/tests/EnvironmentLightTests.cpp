// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/EnvironmentLight.hpp"

#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>

using namespace CNA::Gameplay;

namespace
{
    /** @brief A panorama whose colour is a question of the direction. */
    struct Sky
    {
        int width = 256, height = 128;
        std::vector<std::uint8_t> pixels;
        explicit Sky(const std::function<Color(const Vector3&)>& colourAt, int across = 256) : width(across), height(across / 2)
        {
            for (int y = 0; y < height; ++y)
            {
                for (int x = 0; x < width; ++x)
                {
                    const float longitude = ((static_cast<float>(x) + 0.5f) / static_cast<float>(width) - 0.5f) * 2.0f * kPi, latitude = (0.5f - (static_cast<float>(y) + 0.5f) / static_cast<float>(height)) * kPi;
                    const Color colour = colourAt({std::sin(longitude) * std::cos(latitude), std::sin(latitude), -std::cos(longitude) * std::cos(latitude)});
                    pixels.insert(pixels.end(), {colour.r, colour.g, colour.b, colour.a});
                }
            }
        }
    };

    constexpr Color kWhite{255, 255, 255, 255}, kBlack{0, 0, 0, 255};

    /** @brief The colour in the middle of a face, 0 to 1. */
    Vector3 middle(const CubePicture& cube, int face)
    {
        const std::size_t at = static_cast<std::size_t>(cube.side / 2 * cube.side + cube.side / 2) * 4;
        const std::vector<std::uint8_t>& texels = cube.faces[static_cast<std::size_t>(face)];
        return {static_cast<float>(texels[at]) / 255.0f, static_cast<float>(texels[at + 1]) / 255.0f, static_cast<float>(texels[at + 2]) / 255.0f};
    }
    bool near(float a, float b, float slack) { return std::fabs(a - b) <= slack; }
}

CNA_STUDIO_TEST(APanoramaHasItsFrontInTheMiddleAndTheSkyAbove)
{
    const auto at = [](const Vector3& direction, float x, float y) { const Vector2 found = panoramaAt(direction); return near(found.x, x, 1e-4f) && near(found.y, y, 1e-4f); };
    CNA_STUDIO_EXPECT(at({0, 0, -1}, 0.5f, 0.5f) && at({1, 0, 0}, 0.75f, 0.5f) && at({-1, 0, 0}, 0.25f, 0.5f));
    CNA_STUDIO_EXPECT(near(panoramaAt({0, 1, 0}).y, 0.0f, 1e-4f) && near(panoramaAt({0, -1, 0}).y, 1.0f, 1e-4f));
    const Vector3 axes[] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int face = 0; face < 6; ++face) { CNA_STUDIO_EXPECT(length(cubeDirection(face, 0.5f, 0.5f) - axes[face]) < 1e-5f); }
}

CNA_STUDIO_TEST(AWhiteSkyLightsEverythingWhite)
{
    const Sky sky{[](const Vector3&) { return kWhite; }};
    const EnvironmentLight light = lightOf(sky.width, sky.height, sky.pixels);
    CNA_STUDIO_EXPECT_EQ(light.specular.size(), std::size_t{5});
    CNA_STUDIO_EXPECT(light.irradiance.side == 32 && light.specular[0].side == 128 && light.specular[4].side == 8);
    for (int face = 0; face < 6; ++face)
    {
        CNA_STUDIO_EXPECT(near(middle(light.irradiance, face).x, 1.0f, 0.01f));
        for (const CubePicture& level : light.specular) { CNA_STUDIO_EXPECT(near(middle(level, face).y, 1.0f, 0.01f)); }
    }
    // Seen from the front, what is smooth gives back all of it; what is rough never more than there is.
    const auto table = [&](int column, int row, int channel) { return static_cast<float>(light.table[static_cast<std::size_t>((row * light.tableSide + column) * 4 + channel)]) / 255.0f; };
    CNA_STUDIO_EXPECT(table(127, 1, 0) > 0.97f && table(127, 1, 1) < 0.02f && table(3, 1, 1) > 0.5f);
    // The table is read with wrapping: looked at squarely, a pane lies between the last column and the first.
    for (int row = 0; row < light.tableSide; row += 9) { for (int channel = 0; channel < 2; ++channel) { CNA_STUDIO_EXPECT_EQ(table(0, row, channel), table(127, row, channel)); } }
    for (int row = 0; row < light.tableSide; row += 9) { for (int column = 0; column < light.tableSide; column += 9) { CNA_STUDIO_EXPECT(table(column, row, 0) + table(column, row, 1) <= 1.01f); } }
    // The last row is for what reflects nothing, and is not reached by the roughest of the others: the filter takes the two rows round this place.
    for (int column = 0; column < light.tableSide; column += 9) { CNA_STUDIO_EXPECT(table(column, 127, 0) + table(column, 127, 1) == 0.0f && table(column, 126, 0) + table(column, 126, 1) > 0.0f); }
    const auto rowOf = [&](float roughness) { return roughness * static_cast<float>(light.tableSide) - 0.5f; };
    CNA_STUDIO_EXPECT(rowOf(kSmoothestReflection) == 0.0f && rowOf(kRoughestReflection) <= static_cast<float>(light.tableSide - 2) && rowOf(kNoReflection) == static_cast<float>(light.tableSide - 1));
}

CNA_STUDIO_TEST(LightComesFromWhereTheSkyIsBright)
{
    const Sky sky{[](const Vector3& direction) { return direction.y > 0.0f ? kWhite : kBlack; }};
    const EnvironmentLight light = lightOf(sky.width, sky.height, sky.pixels);
    CNA_STUDIO_EXPECT(near(middle(light.irradiance, 2).x, 1.0f, 0.02f));   // Up.
    CNA_STUDIO_EXPECT(near(middle(light.irradiance, 3).x, 0.0f, 0.02f));   // Down.
    CNA_STUDIO_EXPECT(near(middle(light.irradiance, 5).x, 0.5f, 0.03f));   // Level: half of it.
    // The rougher, the wider the border between light and dark.
    const auto shades = [](const CubePicture& cube) {
        int between = 0;
        for (int y = 0; y < cube.side; ++y) { const int value = cube.faces[5][static_cast<std::size_t>(y * cube.side + cube.side / 2) * 4]; between += value > 25 && value < 230 ? 1 : 0; }
        return static_cast<float>(between) / static_cast<float>(cube.side);
    };
    CNA_STUDIO_EXPECT(shades(light.specular[0]) < 0.05f && shades(light.specular[2]) > shades(light.specular[0]) && shades(light.specular[4]) > 0.6f);
}

CNA_STUDIO_TEST(ATurnedSkyIsTurnedAboutTheVertical)
{
    // Red in front, green at the right.
    const Sky sky{[](const Vector3& direction) { return direction.z < -0.7f ? Color{255, 0, 0, 255} : direction.x > 0.7f ? Color{0, 255, 0, 255} : kBlack; }};
    EnvironmentLightOptions options;
    options.specularLevels = 1;
    const EnvironmentLight still = lightOf(sky.width, sky.height, sky.pixels, options);
    CNA_STUDIO_EXPECT(middle(still.specular[0], 5).x > 0.9f && middle(still.specular[0], 0).y > 0.9f);
    // A quarter to the left, as an entity turned by 90 degrees about +Y: the front goes to -X, the right to the front.
    const CubePicture quarter = turned(still.specular[0], axisAngle({0, 1, 0}, kPi / 2.0f));
    CNA_STUDIO_EXPECT(middle(quarter, 1).x > 0.9f && middle(quarter, 5).y > 0.9f);
    // Not turned at all, every texel is where it was: the way from a direction to a face is the way back.
    const CubePicture same = turned(still.specular[0], {0, 0, 0, 1});
    int moved = 0;
    for (std::size_t face = 0; face < 6; ++face) { for (std::size_t i = 0; i < same.faces[face].size(); ++i) { moved += std::abs(same.faces[face][i] - still.specular[0].faces[face][i]) > 1 ? 1 : 0; } }
    CNA_STUDIO_EXPECT_EQ(moved, 0);
}

CNA_STUDIO_TEST(NoPictureGivesNoLight)
{
    CNA_STUDIO_EXPECT(lightOf(0, 0, {}).table.empty());
    const std::vector<std::uint8_t> few(12);
    CNA_STUDIO_EXPECT(lightOf(4, 2, few).table.empty());
    // One pixel is a sky of one colour.
    const std::vector<std::uint8_t> one{255, 255, 255, 255};
    CNA_STUDIO_EXPECT(near(middle(lightOf(1, 1, one).irradiance, 0).x, 1.0f, 0.01f));
    const Sky large{[](const Vector3&) { return kWhite; }, 2048};
    const auto start = std::chrono::steady_clock::now();
    const EnvironmentLight light = lightOf(large.width, large.height, large.pixels);
    const auto made = std::chrono::steady_clock::now();
    for (const CubePicture& level : light.specular) { (void)turned(level, axisAngle({0, 1, 0}, 0.3f)); }
    std::cout << "    a panorama of 2048 x 1024: " << std::chrono::duration<double, std::milli>(made - start).count() << " ms, turned in "
              << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - made).count() << " ms\n";
}
