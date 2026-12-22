// SPDX-License-Identifier: MS-PL
/**
 * @file StudioFloatingPanelTests.cpp
 * @brief Undocking a panel into a window of its own (plan.md STUDIO-05006).
 *
 * A float is the one part of the workspace that is *not* laid out by the tree, so the things that
 * can go wrong are different from everything else in the dock model: a window off the edge of a
 * smaller screen, two windows claiming the same panel, a window left holding nothing, and the one
 * that is invisible from a screenshot — a button under a float lighting up through it.
 */

#include "TestHarness.hpp"

#include "CNA/Studio/Core/StudioMath.hpp"
#include "CNA/Studio/Ui/StudioLog.hpp"
#include "CNA/Studio/Ui/UiDrawData.hpp"
#include "CNA/Studio/Ui/UiInputState.hpp"
#include "CNA/Studio/UiCore/StudioActionRegistry.hpp"
#include "CNA/Studio/UiCore/StudioDockTree.hpp"
#include "CNA/Studio/UiCore/StudioWorkspaceStore.hpp"
#include "CNA/Studio/UiCore/UiRect.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <unordered_map>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace CNA::Studio;

namespace
{
    constexpr float kWidth = 1280.0f;
    constexpr float kHeight = 720.0f;

    /** @brief A tree with two leaves, one holding two panels. */
    StudioDockTree twoLeaves()
    {
        StudioDockTree tree;
        const StudioDockNodeId right = tree.split(tree.root(), StudioDockSide::Right, 0.4f);
        const StudioDockNodeId left = tree.sibling(right);
        tree.addPanel(left, "outliner");
        tree.addPanel(right, "details");
        tree.addPanel(right, "history");
        tree.layout(UiRect{0.0f, 0.0f, kWidth, kHeight}, 4.0f, 24.0f);
        return tree;
    }

}

// --- The model ---------------------------------------------------------------------------------

CNA_STUDIO_TEST(FloatingAPanelTakesItOutOfTheTreeAndLeavesTheRestWhereItWas)
{
    StudioDockTree tree = twoLeaves();
    const std::size_t leavesBefore = tree.leaves().size();

    const std::size_t window = tree.floatPanel("details", 40.0f, 40.0f);
    CNA_STUDIO_EXPECT(window != kInvalidFloatingDock);

    CNA_STUDIO_EXPECT(tree.findPanel("details") == kInvalidDockNode);
    CNA_STUDIO_EXPECT_EQ(tree.findFloatingPanel("details"), std::size_t{0});
    CNA_STUDIO_EXPECT(tree.findPanel("history") != kInvalidDockNode);
    CNA_STUDIO_EXPECT_EQ(tree.leaves().size(), leavesBefore);
    CNA_STUDIO_EXPECT(tree.isWellFormed());
}

CNA_STUDIO_TEST(FloatingTheLastPanelOfALeafCollapsesItLikeClosingItWould)
{
    // Undocking is the one operation that empties a leaf without the panel being closed, and a
    // leaf nobody can see still takes its share of the split.
    StudioDockTree tree = twoLeaves();
    const std::size_t leavesBefore = tree.leaves().size();

    CNA_STUDIO_EXPECT(tree.floatPanel("outliner", 40.0f, 40.0f) != kInvalidFloatingDock);

    CNA_STUDIO_EXPECT_EQ(tree.leaves().size(), leavesBefore - 1);
    CNA_STUDIO_EXPECT(tree.isWellFormed());
}

CNA_STUDIO_TEST(AFloatLeftHoldingNothingGoesRatherThanStayingAnEmptyWindow)
{
    StudioDockTree tree = twoLeaves();
    CNA_STUDIO_EXPECT(tree.floatPanel("details", 40.0f, 40.0f) != kInvalidFloatingDock);
    CNA_STUDIO_EXPECT_EQ(tree.floating().size(), std::size_t{1});

    CNA_STUDIO_EXPECT(tree.removePanel("details"));
    CNA_STUDIO_EXPECT(tree.floating().empty());
    CNA_STUDIO_EXPECT(tree.isWellFormed());
}

CNA_STUDIO_TEST(APanelIsOpenInExactlyOnePlaceAcrossDocksAndFloats)
{
    // The rule that keeps two tabs from both claiming to be the Details panel. Checked across both
    // because a layout file somebody edited by hand is exactly where the violation arrives from.
    StudioDockTree tree = twoLeaves();
    CNA_STUDIO_EXPECT(tree.floatPanel("details", 40.0f, 40.0f) != kInvalidFloatingDock);

    // Adding it back to a leaf moves it rather than copying it.
    CNA_STUDIO_EXPECT(tree.addPanel(tree.findPanel("outliner"), "details"));
    CNA_STUDIO_EXPECT(tree.floating().empty());
    CNA_STUDIO_EXPECT(tree.isWellFormed());

    std::size_t seen = 0;
    for (const std::string& panel : tree.panels())
    {
        if (panel == "details") { ++seen; }
    }
    CNA_STUDIO_EXPECT_EQ(seen, std::size_t{1});
}

CNA_STUDIO_TEST(RaisingAFloatIsARotationSoOnlyOneIsEverOnTop)
{
    StudioDockTree tree = twoLeaves();
    tree.floatPanel("details", 10.0f, 10.0f);
    tree.floatPanel("history", 20.0f, 20.0f);
    tree.floatPanel("outliner", 30.0f, 30.0f);

    CNA_STUDIO_EXPECT_EQ(tree.floating().size(), std::size_t{3});
    CNA_STUDIO_EXPECT_EQ(tree.floating().back().panels.front(), std::string{"outliner"});

    CNA_STUDIO_EXPECT_EQ(tree.raiseFloating(0), std::size_t{2});
    CNA_STUDIO_EXPECT_EQ(tree.floating().back().panels.front(), std::string{"details"});

    // The others keep their order beneath it rather than being reshuffled.
    CNA_STUDIO_EXPECT_EQ(tree.floating()[0].panels.front(), std::string{"history"});
    CNA_STUDIO_EXPECT_EQ(tree.floating()[1].panels.front(), std::string{"outliner"});

    // Raising the one already on top is a no-op rather than a rotation that changes nothing
    // twice.
    CNA_STUDIO_EXPECT_EQ(tree.raiseFloating(2), std::size_t{2});
    CNA_STUDIO_EXPECT_EQ(tree.floating().back().panels.front(), std::string{"details"});
}

CNA_STUDIO_TEST(TheFrontMostFloatIsTheOneUnderThePointer)
{
    // Overlapping floats are ordinary, and the one the user can see is the one they mean.
    StudioDockTree tree = twoLeaves();
    tree.floatPanel("details", 100.0f, 100.0f, 200.0f, 200.0f);
    tree.floatPanel("history", 150.0f, 150.0f, 200.0f, 200.0f);
    tree.layout(UiRect{0.0f, 0.0f, kWidth, kHeight}, 4.0f, 24.0f);

    // Where they overlap, the later one wins.
    CNA_STUDIO_EXPECT_EQ(tree.floatingAt(200.0f, 200.0f), std::size_t{1});
    // And where only the first one is, it is still found.
    CNA_STUDIO_EXPECT_EQ(tree.floatingAt(110.0f, 110.0f), std::size_t{0});
    CNA_STUDIO_EXPECT(tree.floatingAt(600.0f, 600.0f) == kInvalidFloatingDock);
}

CNA_STUDIO_TEST(AFloatSavedOffTheEdgeIsClampedBackIntoView)
{
    // A window placed on a large display must not be unreachable on a laptop. A title bar that
    // cannot be grabbed is a window that cannot be moved.
    StudioDockTree tree = twoLeaves();
    tree.floatPanel("details", 3000.0f, 1800.0f, 360.0f, 280.0f);

    tree.layout(UiRect{0.0f, 0.0f, 800.0f, 600.0f}, 4.0f, 24.0f);
    const UiRect bounds = tree.floating().front().bounds;

    CNA_STUDIO_EXPECT(bounds.right() <= 800.0f);
    CNA_STUDIO_EXPECT(bounds.bottom() <= 600.0f);
    CNA_STUDIO_EXPECT(bounds.left() >= 0.0f);
    CNA_STUDIO_EXPECT(bounds.top() >= 0.0f);
}

CNA_STUDIO_TEST(AFloatKeepsItsSizeWhenTheWindowGrowsAndADockDoesNot)
{
    // The difference in kind between the two, and the reason a float stores units rather than
    // fractions: a docked inspector that is a fifth of the width stays a fifth of the width, while
    // a palette the user sized to 360 wide would become a quarter of a 4K screen.
    StudioDockTree tree = twoLeaves();
    tree.floatPanel("details", 20.0f, 20.0f, 360.0f, 280.0f);

    tree.layout(UiRect{0.0f, 0.0f, 1280.0f, 720.0f}, 4.0f, 24.0f);
    const UiRect small = tree.floating().front().bounds;

    tree.layout(UiRect{0.0f, 0.0f, 2560.0f, 1440.0f}, 4.0f, 24.0f);
    const UiRect large = tree.floating().front().bounds;

    CNA_STUDIO_EXPECT_EQ(small.width, large.width);
    CNA_STUDIO_EXPECT_EQ(small.height, large.height);
}

CNA_STUDIO_TEST(MovingIntoAFloatThatTheRemovalDeletesStillLandsInTheRightWindow)
{
    // The index arithmetic that is easy to get wrong and silent when it is: taking the last panel
    // out of float 0 deletes it, and every index above shifts down by one.
    StudioDockTree tree = twoLeaves();
    tree.floatPanel("outliner", 10.0f, 10.0f);   // float 0, one panel
    tree.floatPanel("details", 20.0f, 20.0f);    // float 1
    tree.floatPanel("history", 30.0f, 30.0f);    // float 2

    CNA_STUDIO_EXPECT(tree.movePanelToFloating("outliner", 2));

    CNA_STUDIO_EXPECT_EQ(tree.floating().size(), std::size_t{2});
    const std::size_t landed = tree.findFloatingPanel("outliner");
    CNA_STUDIO_EXPECT(landed != kInvalidFloatingDock);
    CNA_STUDIO_EXPECT(tree.findFloatingPanel("history") == landed);
    CNA_STUDIO_EXPECT(tree.isWellFormed());
}

CNA_STUDIO_TEST(MovingAPanelIntoTheFloatItIsAlreadyAloneInIsNotADisappearance)
{
    StudioDockTree tree = twoLeaves();
    tree.floatPanel("details", 20.0f, 20.0f);

    CNA_STUDIO_EXPECT(tree.movePanelToFloating("details", 0));
    CNA_STUDIO_EXPECT_EQ(tree.floating().size(), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(tree.findFloatingPanel("details"), std::size_t{0});
    CNA_STUDIO_EXPECT(tree.isWellFormed());
}

CNA_STUDIO_TEST(DockingAFloatingPanelIsTheSameOperationAsMovingADockedOne)
{
    StudioDockTree tree = twoLeaves();
    tree.floatPanel("details", 20.0f, 20.0f);

    const StudioDockNodeId leaf = tree.findPanel("outliner");
    CNA_STUDIO_EXPECT(tree.movePanel("details", leaf, 0));

    CNA_STUDIO_EXPECT(tree.floating().empty());
    CNA_STUDIO_EXPECT_EQ(tree.node(leaf).panels.front(), std::string{"details"});
    CNA_STUDIO_EXPECT(tree.isWellFormed());
}

CNA_STUDIO_TEST(TheWorkspaceRoundTripsThroughJsonWithItsFloats)
{
    StudioDockTree tree = twoLeaves();
    tree.floatPanel("details", 120.0f, 90.0f, 400.0f, 300.0f);
    tree.floatPanel("history", 200.0f, 160.0f, 240.0f, 180.0f);

    // Moved rather than pushed onto the vector: a panel written into a float while it is still
    // docked is open in two places, which fromJson refuses -- as another case below checks.
    CNA_STUDIO_EXPECT(tree.movePanelToFloating("outliner", 0));
    tree.floatingAt(0).activePanel = 1;

    std::string problem;
    const StudioDockTree restored = StudioDockTree::fromJson(tree.toJson(), &problem);
    CNA_STUDIO_EXPECT(problem.empty());
    CNA_STUDIO_EXPECT_EQ(restored.floating().size(), std::size_t{2});
    if (restored.floating().size() != 2) { return; }

    CNA_STUDIO_EXPECT_EQ(restored.floating()[0].panels.size(), std::size_t{2});
    CNA_STUDIO_EXPECT_EQ(restored.floating()[0].activePanel, std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(restored.floating()[0].x, 120.0f);
    CNA_STUDIO_EXPECT_EQ(restored.floating()[0].y, 90.0f);
    CNA_STUDIO_EXPECT_EQ(restored.floating()[1].width, 240.0f);
    CNA_STUDIO_EXPECT_EQ(restored.floating()[1].height, 180.0f);
    CNA_STUDIO_EXPECT(restored.isWellFormed());
}

CNA_STUDIO_TEST(ALayoutWrittenBeforeFloatsExistedStillLoadsAndWritesNoneBack)
{
    // The compatibility that matters in both directions: an old file has no "floating" key, and a
    // workspace with no floats must not start writing one -- a diff of a layout file should show
    // what the user changed and nothing else.
    StudioDockTree tree = twoLeaves();
    const JsonValue document = tree.toJson();
    CNA_STUDIO_EXPECT(!document["floating"].isArray());

    std::string problem;
    const StudioDockTree restored = StudioDockTree::fromJson(document, &problem);
    CNA_STUDIO_EXPECT(problem.empty());
    CNA_STUDIO_EXPECT(restored.floating().empty());
}

CNA_STUDIO_TEST(ALayoutFileWithAnEmptyFloatingWindowLoadsWithoutIt)
{
    StudioDockTree tree = twoLeaves();
    JsonValue document = tree.toJson();

    JsonValue windows = JsonValue::makeArray();
    JsonValue empty = JsonValue::makeObject();
    empty.set("panels", JsonValue::makeArray());
    windows.append(std::move(empty));

    JsonValue real = JsonValue::makeObject();
    JsonValue panels = JsonValue::makeArray();
    // A panel this tree has not docked, so the only thing under test is the empty window beside it.
    panels.append(JsonValue{std::string{"content"}});
    real.set("panels", std::move(panels));
    windows.append(std::move(real));
    document.set("floating", std::move(windows));

    std::string problem;
    const StudioDockTree restored = StudioDockTree::fromJson(document, &problem);

    // The empty one is dropped rather than making the whole document a rejection: losing one
    // window the user cannot see is better than losing the workspace they built.
    CNA_STUDIO_EXPECT(problem.empty());
    CNA_STUDIO_EXPECT_EQ(restored.floating().size(), std::size_t{1});
    CNA_STUDIO_EXPECT(restored.isWellFormed());
}

CNA_STUDIO_TEST(ALayoutFileClaimingAPanelInTwoPlacesIsRefusedRatherThanLoaded)
{
    StudioDockTree tree = twoLeaves();
    JsonValue document = tree.toJson();

    JsonValue windows = JsonValue::makeArray();
    JsonValue duplicate = JsonValue::makeObject();
    JsonValue panels = JsonValue::makeArray();
    panels.append(JsonValue{std::string{"outliner"}});  // already docked
    duplicate.set("panels", std::move(panels));
    windows.append(std::move(duplicate));
    document.set("floating", std::move(windows));

    std::string problem;
    const StudioDockTree restored = StudioDockTree::fromJson(document, &problem);

    CNA_STUDIO_EXPECT(!problem.empty());
    CNA_STUDIO_EXPECT(restored.isWellFormed());
}

// --- The shell ---------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Resizing the window is not an edit to the arrangement (STUDIO-04011)
// ------------------------------------------------------------------------------------------------

