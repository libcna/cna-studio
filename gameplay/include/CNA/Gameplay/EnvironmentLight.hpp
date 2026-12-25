// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Math.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

/**
 * @file
 * @brief What a panorama gives a scene to be lit with. Arithmetic only: no graphics device.
 *
 * A panorama is a picture twice as wide as high: longitude across with -Z in its middle and +X to the
 * right of it, latitude down with +Y at its upper edge.
 */
namespace CNA::Gameplay
{
    /** @brief RGBA, 8 bits. Faces are +X, -X, +Y, -Y, +Z, -Z, each with its first row first. */
    struct CubePicture
    {
        int side = 0;
        std::array<std::vector<std::uint8_t>, 6> faces;
    };

    /** @brief The products of the split sum, in linear light. */
    struct EnvironmentLight
    {
        CubePicture irradiance;             ///< What a matt surface receives, by its normal.
        std::vector<CubePicture> specular;  ///< What a surface reflects, from a mirror to chalk; each half as large as the one before.
        int tableSide = 0;
        std::vector<std::uint8_t> table;    ///< How much of it: by the angle of view across, by roughness down. The last row is nothing at all.
    };

    struct EnvironmentLightOptions
    {
        int irradianceSide = 32;
        int specularSide = 128;
        int specularLevels = 5;
        int specularSamples = 64;
        int tableSide = 128;
    };

    /**
     * @brief The roughest a surface may be that still reflects, and the smoothest.
     *
     * The table goes round at its edges when it is read: chalk, at the very end of it, was half a
     * mirror, and lay under a film as grey as the sky. So no surface comes nearer to an edge than the
     * middle of the rows that are its own.
     */
    inline constexpr float kRoughestReflection = 0.985f, kSmoothestReflection = 0.5f / 128.0f;

    /**
     * @brief The roughness of what reflects nothing: the middle of the last row, which is empty.
     *
     * The effect takes a second share of the reflection from the table without asking the material
     * how much it reflects, so that leaves on a card, which say they reflect nothing, would still shine
     * where they are seen nearly edge on.
     */
    inline constexpr float kNoReflection = 127.5f / 128.0f;

    /** @brief From the middle of a cube to a point of a face; @p u and @p v are 0 to 1, @p v downwards. */
    [[nodiscard]] Vector3 cubeDirection(int face, float u, float v);
    /** @brief Where in a panorama a direction is, 0 to 1 both ways. */
    [[nodiscard]] Vector2 panoramaAt(const Vector3& direction);

    /** @param pixels RGBA of 8 bits, encoded as sRGB, `width * height * 4` bytes. @return Empty when that is not so. */
    [[nodiscard]] EnvironmentLight lightOf(int width, int height, std::span<const std::uint8_t> pixels, const EnvironmentLightOptions& options = {});
    /** @brief What @p cube is when all that is around has turned by @p turn. Much cheaper than making the light again. */
    [[nodiscard]] CubePicture turned(const CubePicture& cube, const Quaternion& turn);
}
