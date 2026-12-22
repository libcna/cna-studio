// SPDX-License-Identifier: MS-PL
/**
 * @file StudioShellTests.cpp
 * @brief Layout, geometry, batching and golden-image tests for the CNA Studio shell.
 *
 * The whole file runs with no GPU, no window and no CNA. The shell's appearance is tested by
 * rasterising the same geometry the CNA renderer will draw (see `UiSoftwareRasterizer`), which is
 * what lets visual regressions be caught now rather than once graphical CI exists.
 */

#include "TestHarness.hpp"

#include "CNA/Studio/Core/ImageDiff.hpp"
#include "CNA/Studio/Core/StudioMath.hpp"
#include "CNA/Studio/Ui/StudioLog.hpp"
#include "CNA/Studio/Ui/UiDrawData.hpp"
#include "CNA/Studio/Ui/UiInputState.hpp"
#include "CNA/Studio/UiCore/StudioActionRegistry.hpp"
#include "CNA/Studio/UiCore/StudioDockTree.hpp"
#include "CNA/Studio/UiCore/StudioWorkspaceStore.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "CNA/Studio/UiCore/UiRect.hpp"

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <map>
#include <string>

using namespace CNA::Studio;

// ------------------------------------------------------------------------------------------------
// Geometry primitives (STUDIO-03011)
// ------------------------------------------------------------------------------------------------

CNA_STUDIO_TEST(SplittingARectangleConsumesItExactly)
{
    UiRect area{0.0f, 0.0f, 100.0f, 50.0f};
    const UiRect top = area.splitTop(10.0f);

    CNA_STUDIO_EXPECT(top == UiRect(0.0f, 0.0f, 100.0f, 10.0f));
    CNA_STUDIO_EXPECT(area == UiRect(0.0f, 10.0f, 100.0f, 40.0f));
    CNA_STUDIO_EXPECT_EQ(top.height + area.height, 50.0f);
}

CNA_STUDIO_TEST(SplittingMoreThanThereIsLeavesNothingRatherThanANegativeRemainder)
{
    // A window dragged smaller than its own chrome must produce empty panels, not panels drawn at
    // negative sizes -- which rasterise as garbage across the whole window.
    UiRect area{0.0f, 0.0f, 100.0f, 20.0f};
    const UiRect taken = area.splitTop(500.0f);

    CNA_STUDIO_EXPECT_EQ(taken.height, 20.0f);
    CNA_STUDIO_EXPECT_EQ(area.height, 0.0f);
    CNA_STUDIO_EXPECT(area.isEmpty());
}

CNA_STUDIO_TEST(EverySplitDirectionPartitionsWithoutOverlap)
{
    for (int direction = 0; direction < 4; ++direction)
    {
        UiRect area{10.0f, 20.0f, 100.0f, 80.0f};
        const UiRect whole = area;
        UiRect slice;
        switch (direction)
        {
            case 0: slice = area.splitTop(30.0f); break;
            case 1: slice = area.splitBottom(30.0f); break;
            case 2: slice = area.splitLeft(30.0f); break;
            default: slice = area.splitRight(30.0f); break;
        }
        CNA_STUDIO_EXPECT(slice.intersect(area).isEmpty());
        CNA_STUDIO_EXPECT(whole.intersect(slice) == slice);
        CNA_STUDIO_EXPECT(whole.intersect(area) == area);
    }
}

CNA_STUDIO_TEST(InsettingPastTheSizeYieldsAnEmptyRectangleNotAnInvertedOne)
{
    const UiRect small{0.0f, 0.0f, 10.0f, 10.0f};
    const UiRect inset = small.inset(20.0f);
    CNA_STUDIO_EXPECT(inset.isEmpty());
    CNA_STUDIO_EXPECT(inset.width >= 0.0f);
    CNA_STUDIO_EXPECT(inset.height >= 0.0f);
}

CNA_STUDIO_TEST(PixelSnappingPreservesEdgesRatherThanSizes)
{
    // Rounding position and size independently makes a 1px rule two pixels wide at one position
    // and zero at another, which reads as the rule flickering as a panel is dragged.
    const UiRect r{10.4f, 20.6f, 100.3f, 1.2f};
    const UiRect snapped = r.pixelSnapped();
    CNA_STUDIO_EXPECT_EQ(snapped.left(), 10.0f);
    CNA_STUDIO_EXPECT_EQ(snapped.top(), 21.0f);
    CNA_STUDIO_EXPECT_EQ(snapped.right(), 111.0f);
    CNA_STUDIO_EXPECT_EQ(snapped.bottom(), 22.0f);
}

// ------------------------------------------------------------------------------------------------
// Shell layout (STUDIO-06003, STUDIO-06006, STUDIO-06007)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Draw list and batching (STUDIO-04003, STUDIO-04004)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Golden image (STUDIO-33011)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Icons (STUDIO-04008)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// `plan.md` CORE-07 — resizing changes what is on screen and nothing else
// ------------------------------------------------------------------------------------------------

