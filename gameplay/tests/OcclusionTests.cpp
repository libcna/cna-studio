// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/Occlusion.hpp"

#include <cmath>
#include <cstdint>
#include <vector>

using namespace CNA::Gameplay;

namespace
{
    /** @brief A camera at the origin that looks along -z, a right angle wide and high. */
    Matrix ahead()
    {
        constexpr float kNear = 0.1f, kFar = 1000.0f;
        Matrix m;
        m.m33 = kFar / (kNear - kFar);
        m.m34 = -1.0f;
        m.m43 = kNear * kFar / (kNear - kFar);
        m.m44 = 0.0f;
        return m;
    }

    /** @brief A wall across the view at @p z, seen from where the camera is, or from behind. */
    void wall(Occlusion& to, float x0, float x1, float y0, float y1, float z, float looks = 1.0f)
    {
        const Vector3 a{x0, y0, z}, b{x1, y0, z}, c{x1, y1, z}, d{x0, y1, z}, n{0.0f, 0.0f, looks};
        to.add(a, b, c, n);
        to.add(a, c, d, n);
    }

    bool hides(const Occlusion& by, const Vector3& at, float half) { return by.hides(at - Vector3{half, half, half}, at + Vector3{half, half, half}); }
}

CNA_STUDIO_TEST(WhatIsBehindAWallIsHidden)
{
    Occlusion behind;
    behind.begin(ahead(), {});
    behind.finish();
    CNA_STUDIO_EXPECT(behind.isEmpty() && !hides(behind, {0.0f, 0.0f, -40.0f}, 1.0f));

    behind.begin(ahead(), {});
    wall(behind, -10.0f, 10.0f, -5.0f, 5.0f, -20.0f);
    behind.finish();
    CNA_STUDIO_EXPECT(!behind.isEmpty());
    CNA_STUDIO_EXPECT(hides(behind, {0.0f, 0.0f, -40.0f}, 1.0f));   // Behind the middle of it, where its two triangles meet.
    CNA_STUDIO_EXPECT(hides(behind, {15.0f, 0.0f, -40.0f}, 1.0f));
    CNA_STUDIO_EXPECT(!hides(behind, {0.0f, 0.0f, -10.0f}, 1.0f));  // Before it.
    CNA_STUDIO_EXPECT(!hides(behind, {0.0f, 0.0f, -20.0f}, 1.0f));  // In it.
    CNA_STUDIO_EXPECT(!hides(behind, {20.0f, 0.0f, -40.0f}, 1.0f)); // Looks out at its side,
    CNA_STUDIO_EXPECT(!hides(behind, {0.0f, 10.0f, -40.0f}, 1.0f)); // and over it.
    CNA_STUDIO_EXPECT(!hides(behind, {0.0f, 0.0f, 0.0f}, 1.0f));    // Round the eye.
    CNA_STUDIO_EXPECT(hides(behind, {0.0f, 0.0f, 40.0f}, 1.0f));    // Behind the eye, and beside the picture.
    CNA_STUDIO_EXPECT(hides(behind, {90.0f, 0.0f, -40.0f}, 1.0f));
    // A river behind the wall, that begins behind the eye beside it; and one that also passes before the wall.
    CNA_STUDIO_EXPECT(behind.hides({-300.0f, -1.0f, -60.0f}, {-41.0f, 1.0f, 60.0f}) == false);
    CNA_STUDIO_EXPECT(behind.hides({-17.0f, -1.0f, -60.0f}, {17.0f, 1.0f, -40.0f}));
    CNA_STUDIO_EXPECT(behind.hides({200.0f, -1.0f, -150.0f}, {230.0f, 1.0f, 150.0f}));
    CNA_STUDIO_EXPECT(!behind.hides({-17.0f, -1.0f, -60.0f}, {17.0f, 1.0f, -10.0f}));
}

CNA_STUDIO_TEST(AWallHidesFromOneSideOnlyAndOverItsFloor)
{
    Occlusion behind;
    behind.begin(ahead(), {});
    wall(behind, -10.0f, 10.0f, -5.0f, 5.0f, -20.0f, -1.0f);
    behind.finish();
    CNA_STUDIO_EXPECT(behind.isEmpty() && !hides(behind, {0.0f, 0.0f, -40.0f}, 1.0f));

    // Nothing of the wall that is lower than the floor counts.
    behind.begin(ahead(), {}, 0.0f);
    wall(behind, -10.0f, 10.0f, -5.0f, 5.0f, -20.0f);
    behind.finish();
    CNA_STUDIO_EXPECT(hides(behind, {0.0f, 4.0f, -40.0f}, 1.0f));
    CNA_STUDIO_EXPECT(!hides(behind, {0.0f, -4.0f, -40.0f}, 1.0f));
}

CNA_STUDIO_TEST(AWallAlongTheViewHidesWhatIsBesideIt)
{
    // The side of a street: it begins beside the eye and goes away from it. What stands behind it is hidden, what stands on the pavement is not.
    Occlusion behind;
    behind.begin(ahead(), {});
    const Vector3 a{5.0f, -2.0f, 10.0f}, b{5.0f, -2.0f, -200.0f}, c{5.0f, 12.0f, -200.0f}, d{5.0f, 12.0f, 10.0f}, n{-1.0f, 0.0f, 0.0f};
    behind.add(a, b, c, n);
    behind.add(a, c, d, n);
    behind.finish();
    for (float z = -12.0f; z > -150.0f; z -= 7.0f)
    {
        CNA_STUDIO_EXPECT(hides(behind, {7.0f, 0.0f, z}, 0.8f));
        CNA_STUDIO_EXPECT(!hides(behind, {4.6f, 0.0f, z}, 0.3f));
        CNA_STUDIO_EXPECT(!hides(behind, {5.2f, 0.0f, z}, 0.3f));  // Half through the wall.
    }
}

/** @brief Whatever is called hidden is hidden: boxes at random are looked at along many lines. A gap narrower than a point of the small picture does not count. */
CNA_STUDIO_TEST(NothingThatIsSeenIsCalledHidden)
{
    std::uint32_t row = 7u;
    const auto next = [&row](float low, float high) { row = row * 1664525u + 1013904223u; return low + (high - low) * static_cast<float>(row >> 8) / 16777216.0f; };
    int found = 0, wrong = 0;
    for (int town = 0; town < 40; ++town)
    {
        struct House { float x0, x1, y1, z; };
        std::vector<House> houses;
        Occlusion behind;
        behind.begin(ahead(), {});
        for (int i = 0; i < 12; ++i)
        {
            const float z = next(-60.0f, -8.0f), x = next(-50.0f, 50.0f);
            houses.push_back({x, x + next(2.0f, 25.0f), next(1.0f, 20.0f), z});
            wall(behind, houses.back().x0, houses.back().x1, -30.0f, houses.back().y1, z);
        }
        behind.finish();
        for (int i = 0; i < 120; ++i)
        {
            const Vector3 at{next(-60.0f, 60.0f), next(-3.0f, 10.0f), next(-90.0f, -10.0f)};
            const float half = next(0.2f, 3.0f);
            if (!hides(behind, at, half)) { continue; }
            ++found;
            for (int k = 0; k < 27 * 8; ++k)
            {
                const Vector3 p = at + Vector3{(static_cast<float>(k % 6) / 2.5f - 1.0f) * half, (static_cast<float>(k / 6 % 6) / 2.5f - 1.0f) * half, (static_cast<float>(k / 36) / 2.5f - 1.0f) * half};
                if (std::fabs(p.x) >= -p.z || std::fabs(p.y) >= -p.z) { continue; }
                bool covered = false;
                for (const float aside : {-0.5f, 0.0f, 0.5f})
                {
                    const float x = p.x - p.z * aside * 2.0f / Occlusion::kWide;
                    for (const House& house : houses)
                    {
                        const float t = house.z / p.z;
                        covered = covered || (t < 1.0f && x * t >= house.x0 && x * t <= house.x1 && p.y * t <= house.y1);
                    }
                }
                wrong += covered ? 0 : 1;
            }
        }
    }
    CNA_STUDIO_EXPECT(found > 300);
    CNA_STUDIO_EXPECT(wrong == 0);
}
