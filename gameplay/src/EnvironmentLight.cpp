// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/EnvironmentLight.hpp"

#include <algorithm>
#include <cmath>

namespace CNA::Gameplay
{
    namespace
    {
        std::uint8_t byte(float value) { return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f)); }

        /** @brief A panorama in linear light, and smaller copies of it. */
        struct Panorama
        {
            struct Level { int width = 0, height = 0; std::vector<Vector3> texels; };
            std::vector<Level> levels;

            Panorama(int width, int height, std::span<const std::uint8_t> pixels)
            {
                std::array<float, 256> linear{};
                for (std::size_t i = 0; i < linear.size(); ++i)
                {
                    const float encoded = static_cast<float>(i) / 255.0f;
                    linear[i] = encoded <= 0.04045f ? encoded / 12.92f : std::pow((encoded + 0.055f) / 1.055f, 2.4f);
                }
                Level first{width, height, {}};
                first.texels.reserve(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
                for (std::size_t i = 0; i + 3 < pixels.size(); i += 4) { first.texels.push_back({linear[pixels[i]], linear[pixels[i + 1]], linear[pixels[i + 2]]}); }
                levels.push_back(std::move(first));
                while (levels.back().width > 4 && levels.back().height > 2) { levels.push_back(halved(levels.back())); }
            }

            static Level halved(const Level& from)
            {
                Level to{std::max(from.width / 2, 1), std::max(from.height / 2, 1), {}};
                to.texels.reserve(static_cast<std::size_t>(to.width) * static_cast<std::size_t>(to.height));
                for (int y = 0; y < to.height; ++y)
                {
                    for (int x = 0; x < to.width; ++x)
                    {
                        // An odd row or column is shared by its neighbours, so that none is lost.
                        const int left = x * from.width / to.width, right = std::max((x + 1) * from.width / to.width, left + 1);
                        const int top = y * from.height / to.height, bottom = std::max((y + 1) * from.height / to.height, top + 1);
                        Vector3 sum;
                        for (int row = top; row < bottom; ++row) { for (int column = left; column < right; ++column) { sum = sum + from.texels[static_cast<std::size_t>(row * from.width + column)]; } }
                        to.texels.push_back(sum * (1.0f / static_cast<float>((right - left) * (bottom - top))));
                    }
                }
                return to;
            }

            static Vector3 smooth(const Level& level, Vector2 at)
            {
                const float x = at.x * static_cast<float>(level.width) - 0.5f, y = std::clamp(at.y * static_cast<float>(level.height) - 0.5f, 0.0f, static_cast<float>(level.height - 1));
                const int left = static_cast<int>(std::floor(x)), top = static_cast<int>(y);
                const float alongX = x - static_cast<float>(left), alongY = y - static_cast<float>(top);
                const auto texel = [&](int column, int row) {
                    // Round the world, but not over the pole.
                    return level.texels[static_cast<std::size_t>(std::min(row, level.height - 1) * level.width + ((column % level.width) + level.width) % level.width)];
                };
                const Vector3 upper = texel(left, top) * (1.0f - alongX) + texel(left + 1, top) * alongX;
                const Vector3 lower = texel(left, top + 1) * (1.0f - alongX) + texel(left + 1, top + 1) * alongX;
                return upper * (1.0f - alongY) + lower * alongY;
            }

            /** @param level 0 is the picture itself; between two they are mixed. */
            [[nodiscard]] Vector3 read(const Vector3& direction, float level) const
            {
                const Vector2 at = panoramaAt(direction);
                level = std::clamp(level, 0.0f, static_cast<float>(levels.size() - 1));
                const auto lower = static_cast<std::size_t>(level);
                const float mixed = level - static_cast<float>(lower);
                const Vector3 near = smooth(levels[lower], at);
                return mixed > 0.0f ? near * (1.0f - mixed) + smooth(levels[lower + 1], at) * mixed : near;
            }
        };

        /** @brief Calls @p colourOf with the direction of every texel. */
        template <typename ColourOf>
        CubePicture cubeOf(int side, const ColourOf& colourOf)
        {
            CubePicture made;
            made.side = side;
            for (int face = 0; face < 6; ++face)
            {
                std::vector<std::uint8_t>& texels = made.faces[static_cast<std::size_t>(face)];
                texels.reserve(static_cast<std::size_t>(side) * static_cast<std::size_t>(side) * 4);
                for (int y = 0; y < side; ++y)
                {
                    for (int x = 0; x < side; ++x)
                    {
                        const Vector3 colour = colourOf(cubeDirection(face, (static_cast<float>(x) + 0.5f) / static_cast<float>(side), (static_cast<float>(y) + 0.5f) / static_cast<float>(side)));
                        for (const float channel : {colour.x, colour.y, colour.z}) { texels.push_back(byte(channel)); }
                        texels.push_back(255);
                    }
                }
            }
            return made;
        }

        /** @brief Spreads @p count points evenly over the unit square (Hammersley). */
        Vector2 spread(std::uint32_t i, std::uint32_t count)
        {
            std::uint32_t bits = i;
            bits = bits << 16 | bits >> 16;
            bits = (bits & 0x55555555u) << 1 | (bits & 0xAAAAAAAAu) >> 1;
            bits = (bits & 0x33333333u) << 2 | (bits & 0xCCCCCCCCu) >> 2;
            bits = (bits & 0x0F0F0F0Fu) << 4 | (bits & 0xF0F0F0F0u) >> 4;
            bits = (bits & 0x00FF00FFu) << 8 | (bits & 0xFF00FF00u) >> 8;
            return {(static_cast<float>(i) + 0.5f) / static_cast<float>(count), static_cast<float>(bits) * 0x1p-32f};
        }

        /** @brief The half vector that GGX of this roughness prefers, about +Z. */
        Vector3 half(Vector2 at, float roughness)
        {
            const float a = roughness * roughness, angle = 2.0f * kPi * at.x;
            const float cosine = std::sqrt((1.0f - at.y) / (1.0f + (a * a - 1.0f) * at.y)), sine = std::sqrt(std::max(1.0f - cosine * cosine, 0.0f));
            return {std::cos(angle) * sine, std::sin(angle) * sine, cosine};
        }

        CubePicture irradianceOf(const Panorama& panorama, const EnvironmentLightOptions& options)
        {
            // Light over a hemisphere has nothing finer in it than this.
            std::size_t level = 0;
            while (level + 1 < panorama.levels.size() && panorama.levels[level].width > 64) { ++level; }
            const Panorama::Level& from = panorama.levels[level];
            constexpr int kAcross = 64, kDown = 32;  // However small the picture, light has to come from everywhere.
            struct Source { Vector3 direction, light; };
            std::vector<Source> sources;
            for (int y = 0; y < kDown; ++y)
            {
                const float upper = std::cos(kPi * static_cast<float>(y) / kDown), lower = std::cos(kPi * static_cast<float>(y + 1) / kDown);
                // Of the whole sphere's 4 pi; irradiance is divided by pi, as the effects expect.
                const float share = (upper - lower) * 2.0f / kAcross;
                const float height = (upper + lower) * 0.5f, reach = std::sqrt(std::max(1.0f - height * height, 0.0f));
                for (int x = 0; x < kAcross; ++x)
                {
                    const Vector2 at{(static_cast<float>(x) + 0.5f) / kAcross, (static_cast<float>(y) + 0.5f) / kDown};
                    const float longitude = (at.x - 0.5f) * 2.0f * kPi;
                    sources.push_back({{std::sin(longitude) * reach, height, -std::cos(longitude) * reach}, Panorama::smooth(from, at) * share});
                }
            }
            return cubeOf(options.irradianceSide, [&](const Vector3& normal) {
                Vector3 sum;
                for (const Source& source : sources)
                {
                    const float facing = dot(normal, source.direction);
                    if (facing > 0.0f) { sum = sum + source.light * facing; }
                }
                return sum;
            });
        }

        CubePicture reflectionOf(const Panorama& panorama, const EnvironmentLightOptions& options, int side, float roughness)
        {
            const float texels = static_cast<float>(panorama.levels.front().width) * static_cast<float>(panorama.levels.front().height);
            if (roughness <= 0.0f)
            {
                // As fine as the cube can hold, and no finer: more would flicker.
                const float level = std::log2(std::max(static_cast<float>(panorama.levels.front().width) / static_cast<float>(side * 4), 1.0f));
                return cubeOf(side, [&](const Vector3& direction) { return panorama.read(direction, level); });
            }
            // The same for every direction, so worked out once, about +Z.
            struct Sample { Vector3 direction; float weight, level; };
            std::vector<Sample> samples;
            float whole = 0.0f;
            const auto count = static_cast<std::uint32_t>(options.specularSamples);
            const float a = roughness * roughness;
            for (std::uint32_t i = 0; i < count; ++i)
            {
                const Vector3 h = half(spread(i, count), roughness);
                const Vector3 light{2.0f * h.z * h.x, 2.0f * h.z * h.y, 2.0f * h.z * h.z - 1.0f};
                if (light.z <= 0.0f) { continue; }
                const float d = (h.z * h.z * (a * a - 1.0f) + 1.0f), density = a * a / (kPi * d * d) * 0.25f;
                // Each sample stands for the sky between it and its neighbours, and reads a copy as coarse as that.
                const float solid = 1.0f / (static_cast<float>(count) * density), texel = 4.0f * kPi / texels;
                samples.push_back({light, light.z, std::max(0.5f * std::log2(solid / texel) + 1.0f, 0.0f)});
                whole += light.z;
            }
            return cubeOf(side, [&](const Vector3& normal) {
                const Vector3 aside = normalize(std::fabs(normal.y) < 0.99f ? cross({0.0f, 1.0f, 0.0f}, normal) : cross({1.0f, 0.0f, 0.0f}, normal)), upwards = cross(normal, aside);
                Vector3 sum;
                for (const Sample& sample : samples)
                {
                    sum = sum + panorama.read(aside * sample.direction.x + upwards * sample.direction.y + normal * sample.direction.z, sample.level) * sample.weight;
                }
                return sum * (1.0f / whole);
            });
        }

        std::vector<std::uint8_t> tableOf(int side)
        {
            constexpr std::uint32_t kSamples = 128;
            std::vector<std::uint8_t> made;
            made.reserve(static_cast<std::size_t>(side) * static_cast<std::size_t>(side) * 4);
            for (int row = 0; row < side; ++row)
            {
                const float roughness = (static_cast<float>(row) + 0.5f) / static_cast<float>(side), k = roughness * roughness * 0.5f;
                std::array<Vector3, kSamples> halves;
                for (std::uint32_t i = 0; i < kSamples; ++i) { halves[i] = half(spread(i, kSamples), roughness); }
                for (int column = 0; column < side; ++column)
                {
                    const float facing = (static_cast<float>(column) + 0.5f) / static_cast<float>(side);
                    const Vector3 view{std::sqrt(1.0f - facing * facing), 0.0f, facing};
                    float scale = 0.0f, bias = 0.0f;
                    for (const Vector3& h : halves)
                    {
                        const float across = dot(view, h), light = 2.0f * across * h.z - view.z;
                        if (light <= 0.0f || across <= 0.0f) { continue; }
                        const float seen = light / (light * (1.0f - k) + k) * facing / (facing * (1.0f - k) + k);
                        const float part = seen * across / (h.z * facing), grazing = std::pow(1.0f - across, 5.0f);
                        scale += (1.0f - grazing) * part;
                        bias += grazing * part;
                    }
                    if (row + 1 == side) { scale = bias = 0.0f; }      // See kNoReflection.
                    for (const std::uint8_t value : {byte(scale / kSamples), byte(bias / kSamples), std::uint8_t{0}, std::uint8_t{255}}) { made.push_back(value); }
                }
                // The shader reads the table with wrapping: what is looked at squarely lies half between the last column
                // and the first. So the first is what the last is, or a pane would show a white disc where one stands
                // before it. What that takes away is half a degree at the very edge of things.
                const std::size_t first = static_cast<std::size_t>(row) * static_cast<std::size_t>(side) * 4;
                for (std::size_t i = 0; i < 4; ++i) { made[first + i] = made[made.size() - 4 + i]; }
            }
            return made;
        }
    }

    Vector3 cubeDirection(int face, float u, float v)
    {
        const float a = u * 2.0f - 1.0f, b = 1.0f - v * 2.0f;
        switch (face)
        {
            case 0: return normalize(Vector3{1.0f, b, -a});
            case 1: return normalize(Vector3{-1.0f, b, a});
            case 2: return normalize(Vector3{a, 1.0f, -b});
            case 3: return normalize(Vector3{a, -1.0f, b});
            case 4: return normalize(Vector3{a, b, 1.0f});
            default: return normalize(Vector3{-a, b, -1.0f});
        }
    }

    Vector2 panoramaAt(const Vector3& direction)
    {
        return {std::atan2(direction.x, -direction.z) / (2.0f * kPi) + 0.5f, 0.5f - std::asin(std::clamp(direction.y, -1.0f, 1.0f)) / kPi};
    }

    EnvironmentLight lightOf(int width, int height, std::span<const std::uint8_t> pixels, const EnvironmentLightOptions& options)
    {
        EnvironmentLight made;
        if (width <= 0 || height <= 0 || pixels.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4) { return made; }
        const Panorama panorama{width, height, pixels};
        made.irradiance = irradianceOf(panorama, options);
        const int levels = std::max(options.specularLevels, 1);
        for (int level = 0; level < levels; ++level)
        {
            const int side = std::max(options.specularSide >> level, 1);
            made.specular.push_back(reflectionOf(panorama, options, side, levels > 1 ? static_cast<float>(level) / static_cast<float>(levels - 1) : 0.0f));
        }
        made.tableSide = options.tableSide;
        made.table = tableOf(options.tableSide);
        return made;
    }

    CubePicture turned(const CubePicture& cube, const Quaternion& turn)
    {
        const Quaternion back{-turn.x, -turn.y, -turn.z, turn.w};
        return cubeOf(cube.side, [&](const Vector3& seen) {
            const Vector3 at = rotate(back, seen);
            const float x = std::fabs(at.x), y = std::fabs(at.y), z = std::fabs(at.z), most = std::max({x, y, z});
            const int face = most == x ? (at.x > 0.0f ? 0 : 1) : most == y ? (at.y > 0.0f ? 2 : 3) : (at.z > 0.0f ? 4 : 5);
            // The inverse of cubeDirection().
            const float a = (face == 0 ? -at.z : face == 1 ? at.z : face == 5 ? -at.x : at.x) / most, b = (face == 2 ? -at.z : face == 3 ? at.z : at.y) / most;
            const float edge = static_cast<float>(cube.side - 1);
            const float column = std::clamp((a + 1.0f) * 0.5f * static_cast<float>(cube.side) - 0.5f, 0.0f, edge), row = std::clamp((1.0f - b) * 0.5f * static_cast<float>(cube.side) - 0.5f, 0.0f, edge);
            const int left = static_cast<int>(column), top = static_cast<int>(row);
            const std::vector<std::uint8_t>& texels = cube.faces[static_cast<std::size_t>(face)];
            const auto texel = [&](int c, int r) {
                const auto index = static_cast<std::size_t>(std::min(r, cube.side - 1) * cube.side + std::min(c, cube.side - 1)) * 4;
                return Vector3{static_cast<float>(texels[index]), static_cast<float>(texels[index + 1]), static_cast<float>(texels[index + 2])} * (1.0f / 255.0f);
            };
            const float right = column - static_cast<float>(left), below = row - static_cast<float>(top);
            return (texel(left, top) * (1.0f - right) + texel(left + 1, top) * right) * (1.0f - below) + (texel(left, top + 1) * (1.0f - right) + texel(left + 1, top + 1) * right) * below;
        });
    }
}
