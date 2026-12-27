// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/PictureSize.hpp"

#include <algorithm>
#include <cmath>

using namespace CNA::Gameplay;

namespace
{
    /** @brief Plays @p seconds on a machine whose card takes @p card seconds for a whole picture and whose processor takes @p work. @return How long the last picture took. */
    double play(PictureSize& size, double seconds, double card, double work, double beat = 0.0)
    {
        double each = 0.0;
        for (double at = 0.0; at < seconds; at += each)
        {
            each = std::max(card * size.scale() * size.scale(), work);
            // A screen with a beat of its own shows a picture at the next one.
            if (beat > 0.0) { each = std::ceil(each / beat - 1.0e-6) * beat; }
            size.took(each, work);
        }
        return each;
    }
}

CNA_STUDIO_TEST(ACardThatIsBehindDrawsASmallerPictureUntilItKeepsUp)
{
    PictureSize size;
    CNA_STUDIO_EXPECT(play(size, 10.0, 0.025, 0.008) < 1.0 / 55.0);
    CNA_STUDIO_EXPECT(size.scale() < 0.85f && size.scale() > 0.7f);
    // With less to draw it is whole again.
    CNA_STUDIO_EXPECT(play(size, 60.0, 0.008, 0.004) < 0.009);
    CNA_STUDIO_EXPECT_EQ(size.scale(), 1.0f);
}

CNA_STUDIO_TEST(APictureIsNeverSmallerThanHalfAndNeverSmallerForTheProcessorsSake)
{
    PictureSize weak, busy;
    (void)play(weak, 30.0, 0.2, 0.01);
    CNA_STUDIO_EXPECT_EQ(weak.scale(), PictureSize::kLeast);
    (void)play(busy, 30.0, 0.01, 0.04);
    CNA_STUDIO_EXPECT_EQ(busy.scale(), 1.0f);
}

CNA_STUDIO_TEST(OnAScreenWithABeatThePictureSettlesAndIsSeldomTriedLarger)
{
    PictureSize size;
    (void)play(size, 10.0, 0.022, 0.006, 1.0 / 60.0);
    int late = 0, all = 0;
    for (int i = 0; i < 6000; ++i, ++all) { late += play(size, 0.001, 0.022, 0.006, 1.0 / 60.0) > 0.02 ? 1 : 0; }
    CNA_STUDIO_EXPECT(size.scale() >= 0.7f && size.scale() < 0.9f);
    CNA_STUDIO_EXPECT(late * 20 < all);
}

CNA_STUDIO_TEST(APictureIsNotLeftSmallWhereThatDidNotHelp)
{
    // The time goes by elsewhere than on the points: neither this processor nor the card says so.
    PictureSize size;
    double small = 0.0, all = 0.0;
    for (int i = 0; i < 20000; ++i)
    {
        const double each = 0.05;
        size.took(each, 0.01);
        all += each;
        small += size.scale() < 1.0f ? each : 0.0;
    }
    CNA_STUDIO_EXPECT(small < all * 0.05);
    // And where it does help, however little is left of the way, it stays.
    PictureSize slow;
    (void)play(slow, 60.0, 0.09, 0.01, 1.0 / 60.0);
    CNA_STUDIO_EXPECT_EQ(slow.scale(), PictureSize::kLeast);
}
