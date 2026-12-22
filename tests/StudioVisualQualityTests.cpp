// SPDX-License-Identifier: MS-PL
/**
 * @file StudioVisualQualityTests.cpp
 * @brief The properties that make the Studio shell read as a professional tool rather than a
 *        debug window.
 *
 * `plan.md` Phase 35, the CNA Studio Visual Quality 1.0 workstream.
 *
 * ### Why these are tests and not screenshots
 *
 * A screenshot catches a frame that changed and says nothing about *why* it changed or whether the
 * change was the intended one. The properties below are the ones a reviewer would otherwise have to
 * check by eye on every theme, every scale and every panel: that a layered UI actually has layers,
 * that a colour coding is consistent with the gizmo it teaches, that an icon distinguishes the
 * thing it names. Each is cheap, deterministic, and fails with a sentence rather than with a diff.
 *
 * The golden images stay, and they catch what these cannot: that the pixels are where the layout
 * says they are.
 */

#include "TestHarness.hpp"

#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/SceneDocument.hpp"
#include "CNA/Studio/Core/StudioMath.hpp"
#include "CNA/Studio/Core/Uuid.hpp"
#include "CNA/Studio/Scene/SceneValidation.hpp"
#include "CNA/Studio/Ui/StudioLog.hpp"
#include "CNA/Studio/Ui/UiDrawData.hpp"
#include "CNA/Studio/Ui/UiInputState.hpp"
#include "CNA/Studio/UiCore/StudioDockTree.hpp"
#include "CNA/Studio/UiCore/StudioWorkspaceStore.hpp"
#include "CNA/Studio/UiCore/UiRect.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include "CNA/Studio/Scene/SceneWireframe.hpp"
#include "CNA/Studio/UiCore/StudioActionRegistry.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace CNA::Studio;


// ------------------------------------------------------------------------------------------------
// Layering (STUDIO-35020, STUDIO-35021)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Axis colour coding (STUDIO-35032)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Iconography (STUDIO-35030)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Every primitive has to reach the GPU (STUDIO-35033)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Paint order used to be guarded one widget at a time (STUDIO-35063)
//
// `ARowsTrailingToggleIsDrawnOverTheRowFillRatherThanUnderIt` stood here. It pressed nothing and
// named one widget: it read the vertices in the rightmost strip of a tree row and required the last
// thing drawn there not to be the row's own selection fill. It was right, and it was the third
// individual fix for one shape -- so the next widget on a row started from the same trap.
//
// `NothingInteractiveIsPaintedOverByASurfaceDescribedAfterIt`, at the end of this file, is that
// claim made structural (`plan.md` CORE-06). It knows no widget names: it asks the frame for every
// rectangle it routed input to and fails on any that a later, larger interactive surface paints
// over. Reverting the toggle to the old in-place drawing makes it name all three toggles in the
// fixture, by rectangle, which is how this deletion was checked rather than assumed.
// ------------------------------------------------------------------------------------------------


// ------------------------------------------------------------------------------------------------
// `plan.md` CORE-03 — the selection marks are visible, and are not each other
// ------------------------------------------------------------------------------------------------

CNA_STUDIO_TEST(TheSelectionMarksAreTellableApartFromEachOtherAndFromTheSceneAroundThem)
{
    // The marks are a colour coding, and a colour coding whose colours are close is a picture with
    // no information in it. Three roles, which a user reads at a glance and never studies: an
    // entity's own box, the box round a whole selection, and the point it turns about.
    //
    // Asserted in perceived brightness rather than in channel distance, because two colours can
    // differ by a hundred in blue and still read as the same grey at a glance -- which is exactly
    // the failure this guards, one screen away from being invisible.
    const auto luminance = [](const StudioColor& colour) {
        return 0.2126f * static_cast<float>(colour.r) + 0.7152f * static_cast<float>(colour.g)
             + 0.0722f * static_cast<float>(colour.b);
    };

    const float entity = luminance(WireColors::kEntity);
    const float selected = luminance(WireColors::kSelected);
    const float extent = luminance(WireColors::kSelectionExtent);
    const float pivot = luminance(WireColors::kSelectionPivot);

    // The order is the point. A selected entity is brighter than an unselected one; the box round
    // the whole selection is dimmer than the entities in it, so eight selected crates read as
    // eight crates with an extent rather than as nine selected things; and the pivot is the
    // brightest, because it is the smallest mark on screen and the one that has to be found.
    CNA_STUDIO_EXPECT(selected > entity);
    CNA_STUDIO_EXPECT(extent < selected);
    CNA_STUDIO_EXPECT(pivot > selected);

    // And each is far enough from its neighbour to be a different colour rather than a shade.
    CNA_STUDIO_EXPECT(std::abs(selected - entity) > 20.0f);
    CNA_STUDIO_EXPECT(std::abs(selected - extent) > 20.0f);
    CNA_STUDIO_EXPECT(std::abs(pivot - selected) > 20.0f);
}

// ------------------------------------------------------------------------------------------------
// The viewport is part of the theme, not an exception to it.
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// `plan.md` CORE-10 — no unfinished text anywhere in the Core workflow (`STUDIO-35010`)
// ------------------------------------------------------------------------------------------------

