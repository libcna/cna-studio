// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/ShadowReach.hpp"

using namespace CNA::Gameplay;

namespace
{
    /** @brief At the origin, looking along -Z, 90 degrees wide and high, from 1 to 1000. */
    Matrix lookingAhead()
    {
        Matrix seen{};
        seen.m11 = 1.0f; seen.m22 = 1.0f; seen.m33 = -1000.0f / 999.0f; seen.m34 = -1.0f; seen.m43 = -1000.0f / 999.0f; seen.m44 = 0.0f;
        return seen;
    }
    bool reaches(const ShadowReach& reach, const Vector3& middle) { return reach.reaches(middle - Vector3{1.0f, 1.0f, 1.0f}, middle + Vector3{1.0f, 1.0f, 1.0f}); }
}

CNA_STUDIO_TEST(AShadowCountsWhereItCanFallIntoThePicture)
{
    // The light comes from behind on the right and goes down to the left and ahead.
    const ShadowReach reach{lookingAhead(), {-1.0f, -1.0f, -1.0f}, -10.0f, 100.0f};
    CNA_STUDIO_EXPECT(reaches(reach, {0.0f, 0.0f, -20.0f}));    // Seen itself.
    CNA_STUDIO_EXPECT(reaches(reach, {25.0f, 0.0f, -20.0f}));   // Beside the picture; its shadow goes into it.
    CNA_STUDIO_EXPECT(reaches(reach, {8.0f, 5.0f, 4.0f}));      // Behind the camera; its shadow falls before it.
    CNA_STUDIO_EXPECT(!reaches(reach, {-25.0f, 0.0f, -20.0f})); // Beside it on the side the light goes to.
    CNA_STUDIO_EXPECT(!reaches(reach, {0.0f, 0.0f, 30.0f}));    // Too far behind.
    CNA_STUDIO_EXPECT(!reaches(reach, {60.0f, 0.0f, -20.0f}));  // The ground is there before its shadow is.
}

CNA_STUDIO_TEST(AShadowEndsAtTheGround)
{
    const ShadowReach reach{lookingAhead(), {0.0f, -2.0f, 0.0f}, -10.0f, 100.0f};
    CNA_STUDIO_EXPECT_EQ(reach.lengthFrom(5.0f), 15.0f);
    CNA_STUDIO_EXPECT_EQ(reach.lengthFrom(-20.0f), 0.0f);
    const auto [low, high] = reach.withShadow({0.0f, 1.0f, 0.0f}, {1.0f, 5.0f, 1.0f});
    CNA_STUDIO_EXPECT_EQ(low.y, -14.0f);
    CNA_STUDIO_EXPECT_EQ(high.y, 5.0f);
    // A light that does not go down never meets it.
    const ShadowReach level{lookingAhead(), {1.0f, 0.0f, 0.0f}, -10.0f, 100.0f};
    CNA_STUDIO_EXPECT_EQ(level.lengthFrom(5.0f), 100.0f);
}
