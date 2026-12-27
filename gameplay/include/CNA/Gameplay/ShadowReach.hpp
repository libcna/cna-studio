// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file ShadowReach.hpp
 * @brief Whether the shadow of a thing can fall into the picture at all.
 *
 * A shadow map holds what stands around the camera on all sides, and most of that throws its shadow where nobody looks.
 * A thing and all its shadow lie in the box of the thing, drawn out along the light down to the lowest ground there is.
 */

#include "CNA/Gameplay/Math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace CNA::Gameplay
{
    class ShadowReach
    {
    public:
        /**
         * @param seen The camera's view and projection in one, for a space with +Y up and a depth from 0 to 1.
         * @param light Where the light goes.
         * @param ground The height below which nothing is that a shadow could fall on.
         * @param longest No shadow is taken to be longer.
         */
        ShadowReach(const Matrix& seen, const Vector3& light, float ground, float longest) : ground_(ground), longest_(longest)
        {
            const float size = std::sqrt(light.x * light.x + light.y * light.y + light.z * light.z);
            light_ = size > 1e-6f ? light * (1.0f / size) : Vector3{0.0f, -1.0f, 0.0f};
            const Matrix& m = seen;
            sides_ = {{{m.m14 + m.m11, m.m24 + m.m21, m.m34 + m.m31, m.m44 + m.m41},
                       {m.m14 - m.m11, m.m24 - m.m21, m.m34 - m.m31, m.m44 - m.m41},
                       {m.m14 + m.m12, m.m24 + m.m22, m.m34 + m.m32, m.m44 + m.m42},
                       {m.m14 - m.m12, m.m24 - m.m22, m.m34 - m.m32, m.m44 - m.m42},
                       {m.m13, m.m23, m.m33, m.m43}}};
        }

        /** @brief How far along the light the shadow of a thing goes that is as high as @p top. */
        [[nodiscard]] float lengthFrom(float top) const
        {
            if (light_.y > -1e-3f) { return longest_; }
            return std::clamp((ground_ - top) / light_.y, 0.0f, longest_);
        }

        /** @brief The box around a thing and all its shadow. */
        [[nodiscard]] std::pair<Vector3, Vector3> withShadow(const Vector3& low, const Vector3& high) const
        {
            const Vector3 way = light_ * lengthFrom(high.y);
            return {{low.x + std::min(way.x, 0.0f), low.y + std::min(way.y, 0.0f), low.z + std::min(way.z, 0.0f)},
                    {high.x + std::max(way.x, 0.0f), high.y + std::max(way.y, 0.0f), high.z + std::max(way.z, 0.0f)}};
        }

        /** @brief Whether some of the thing or of its shadow may be in the picture. */
        [[nodiscard]] bool reaches(const Vector3& low, const Vector3& high) const
        {
            const Vector3 way = light_ * lengthFrom(high.y);
            for (const Side& side : sides_)
            {
                const float thing = side.x * (side.x > 0.0f ? high.x : low.x) + side.y * (side.y > 0.0f ? high.y : low.y) + side.z * (side.z > 0.0f ? high.z : low.z) + side.w;
                if (thing + std::max(side.x * way.x + side.y * way.y + side.z * way.z, 0.0f) < 0.0f) { return false; }
            }
            return true;
        }

    private:
        struct Side { float x, y, z, w; };  ///< Not negative for what is on the inner side.
        std::array<Side, 5> sides_{};
        Vector3 light_;
        float ground_;
        float longest_;
    };
}
