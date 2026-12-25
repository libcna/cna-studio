// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file CNA/Studio/Scene/SceneEnvironment.hpp
 * @brief A scene's ambient light and fog (plan.md ED-407).
 *
 * Two settings that belong to a *level* rather than to anything in it. A cave is dark and a moor is
 * foggy, and neither fact is a property of any entity standing in one -- which is why this is a
 * field on the scene document rather than a component on some designated entity. The alternative,
 * an "Environment" entity the scene is expected to contain, is how a scene comes to have a
 * mandatory entity that must not be deleted, and how a scene missing it comes to render in a way
 * nobody can explain from what is in the hierarchy.
 *
 * **It is an additive field and stays one.** A `.cnascene` written before ED-407 has no
 * `environment` object; it reads as the defaults below and is written back out *without* one. That
 * second half matters as much as the first: a loader that read a default and then serialised it
 * would turn every existing scene into a modified file the first time it was opened.
 *
 * What fog can do here is bounded by what XNA's `IEffectFog` can be told -- a colour, a start
 * distance and an end distance, linear between them. There is no exponential fog and no height
 * fog, because both effects this editor draws through implement that one interface and nothing
 * else. A richer fog model would have to arrive as a shader, which is ED-504 territory.
 */

#include "CNA/Studio/Core/StudioMath.hpp"
#include "CNA/Studio/Core/Uuid.hpp"

namespace CNA::Studio
{
    /** @brief A scene's ambient light and distance fog. */
    struct SceneEnvironment
    {
        /**
         * @brief The light everything gets regardless of where the lamps are.
         *
         * Dark rather than black by default, and deliberately the same value `EffectLighting`
         * carries: an ambient of pure black means a surface facing away from every light is
         * rendered as an unlit silhouette, which reads as a hole in the model rather than as a
         * shadowed side.
         */
        StudioColor ambientColor{13, 13, 15, 255};

        bool fogEnabled = false;

        StudioColor fogColor{120, 130, 145, 255};

        /**
         * @brief Where fog starts and where it is total, in world units.
         *
         * Linear between the two, which is the whole of what `IEffectFog` offers. `fogStart` equal
         * to `fogEnd` is degenerate and the effects treat it as "no fog at all" rather than as a
         * hard cut, so the editor does not have to guard against it -- but the Validation panel
         * says so, because a fog that is switched on and does nothing is a setting a user will
         * otherwise keep re-checking.
         */
        float fogStart = 400.0f;
        float fogEnd = 1600.0f;

        /**
         * @brief How much of the fog's colour is the sky's, from 0 to 1.
         *
         * A sky is not of one colour all round: at dusk it is red on one side and blue on the other, and far
         * hills of one colour stand out against it. With 1, whatever fades fades into the sky behind it.
         */
        float fogFromSky = 0.0f;

        /**
         * @brief How far round the camera shadows are drawn, for a scene too large for one shadow map.
         *
         * 0 puts all of the scene on the map, up to 200 units from its middle.
         */
        float shadowDistance = 0.0f;

        /**
         * @brief How many lamps, at most, light one and the same surface.
         *
         * Each beyond the first draws the surface once more, so one is the default. A street at night,
         * whose pavement runs past many lamps, needs four to eight.
         */
        std::int64_t lightsPerSurface = 1;

        /** @brief Multiplies the light that materials give off themselves: 0 switches the windows of a city off by day. */
        float glow = 1.0f;

        /**
         * @brief How wet the ground is: 0 is dry, 1 is after an hour of rain.
         *
         * What lies flat under the sky gets darker and smoother with it, so that lamps and the sky are
         * reflected in it. Walls stay as they are, and so does a model whose `getsWet` is off.
         */
        float wetness = 0.0f;

        /**
         * @brief The `.cnaenv` this scene's sky comes from, or nil for no sky (STUDIO-20005).
         *
         * A reference by id rather than a panorama by path, for the reason every other asset
         * reference in the editor is one (D-08) -- and to the *environment map* rather than to the
         * panorama directly, because the sizes and sample counts a panorama is processed with
         * belong to the sky rather than to the image, and two scenes may want one image at two
         * qualities.
         */
        Uuid environmentMap;

        /**
         * @brief Multiplies both the sky's brightness and the light it casts.
         *
         * One number for both, because they are one thing: a sky twice as bright lights the scene
         * twice as much, and a pair of sliders that could disagree would let a user author a room
         * lit by a sky that is not there.
         */
        float environmentIntensity = 1.0f;

        /**
         * @brief How far the sky is turned about the world's Y axis, **in degrees**.
         *
         * Degrees here and radians in `SceneSkyPlan`, which is the split `CNA.Light`'s cone angles
         * use: a person types degrees, every trigonometric consumer wants radians, and the
         * conversion happens once where the document is read.
         */
        float environmentYaw = 0.0f;

        /** @brief Whether the sky is drawn behind the scene. */
        bool showSky = true;

        /**
         * @brief Whether the environment lights the scene.
         *
         * Separate from @ref showSky because CNA separates them -- `Skybox::draw` puts the cube on
         * screen and `setImageBasedLightEXT` makes it light things -- and because each is worth
         * wanting alone: a backdrop that must not tint the scene, or image-based lighting in a room
         * whose windows show no sky.
         */
        bool lightFromEnvironment = true;

        /** @brief Of the gravity a scene has by itself: 9.81 units/s², or 981 where units are pixels. */
        float gravityScale = 1.0f;

        /** @brief True when this is exactly the default, so a scene need not write it. */
        [[nodiscard]] bool isDefault() const
        {
            const SceneEnvironment fresh;
            return ambientColor == fresh.ambientColor && fogEnabled == fresh.fogEnabled
                   && fogColor == fresh.fogColor && fogStart == fresh.fogStart
                   && fogEnd == fresh.fogEnd && fogFromSky == fresh.fogFromSky && shadowDistance == fresh.shadowDistance && lightsPerSurface == fresh.lightsPerSurface && glow == fresh.glow && wetness == fresh.wetness && environmentMap == fresh.environmentMap
                   && environmentIntensity == fresh.environmentIntensity
                   && environmentYaw == fresh.environmentYaw && showSky == fresh.showSky
                   && lightFromEnvironment == fresh.lightFromEnvironment && gravityScale == fresh.gravityScale;
        }
    };
}
