// SPDX-License-Identifier: MS-PL
/**
 * @file StudioInteractionTests.cpp
 * @brief Input routing, hover, capture, focus and the command registry.
 *
 * All headless. Whether a click reaches the right widget, whether a drag survives leaving its
 * bounds, and whether a modal blocks the panels beneath it are questions about logic, not about
 * pixels — and they are exactly the questions a screenshot cannot answer.
 */

#include "TestHarness.hpp"

#include "CNA/Studio/UiCore/StudioActionRegistry.hpp"
#include "CNA/Studio/Core/StudioMath.hpp"
#include "CNA/Studio/Ui/StudioLog.hpp"
#include "CNA/Studio/Ui/UiDrawData.hpp"
#include "CNA/Studio/Ui/UiInputState.hpp"
#include "CNA/Studio/UiCore/StudioDockTree.hpp"
#include "CNA/Studio/UiCore/StudioWorkspaceStore.hpp"
#include "CNA/Studio/UiCore/UiRect.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <set>
#include <string>

using namespace CNA::Studio;

namespace
{

    const UiRect kButton{10.0f, 10.0f, 100.0f, 30.0f};
}

// ------------------------------------------------------------------------------------------------
// Hover and clicking (STUDIO-03009)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Clipping (STUDIO-03011)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Capture (STUDIO-03010)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Disabled widgets
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Layers and modals
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Focus (STUDIO-03007, STUDIO-03008)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Command registry (STUDIO-06001, STUDIO-06002)
// ------------------------------------------------------------------------------------------------

CNA_STUDIO_TEST(ACommandRunsThroughTheRegistry)
{
    StudioActionRegistry registry;
    int ran = 0;

    StudioAction save;
    save.id = "test.save";
    save.label = "Save";
    save.run = [&] { ++ran; };
    registry.add(std::move(save));

    CNA_STUDIO_EXPECT(registry.invoke("test.save") == StudioActionResult::Invoked);
    CNA_STUDIO_EXPECT_EQ(ran, 1);
    CNA_STUDIO_EXPECT(registry.invoke("test.missing") == StudioActionResult::NotFound);
}

CNA_STUDIO_TEST(EnablementIsCheckedByTheRegistryNotByEachCaller)
{
    // Every surface would otherwise have to remember, and the one that forgets is the one that
    // runs Save on a project that is not open.
    StudioActionRegistry registry;
    bool allowed = false;
    int ran = 0;

    StudioAction save;
    save.id = "test.save";
    save.isEnabled = [&] { return allowed; };
    save.run = [&] { ++ran; };
    registry.add(std::move(save));

    CNA_STUDIO_EXPECT(registry.invoke("test.save") == StudioActionResult::Disabled);
    CNA_STUDIO_EXPECT_EQ(ran, 0);

    allowed = true;
    CNA_STUDIO_EXPECT(registry.invoke("test.save") == StudioActionResult::Invoked);
    CNA_STUDIO_EXPECT_EQ(ran, 1);
}

CNA_STUDIO_TEST(EnablementIsPulledSoItCannotGoStale)
{
    StudioActionRegistry registry;
    int documents = 0;

    StudioAction close;
    close.id = "test.close";
    close.isEnabled = [&] { return documents > 0; };
    close.run = [] {};
    registry.add(std::move(close));

    CNA_STUDIO_EXPECT(!registry.isEnabled("test.close"));
    documents = 1;
    CNA_STUDIO_EXPECT(registry.isEnabled("test.close"));
    documents = 0;
    CNA_STUDIO_EXPECT(!registry.isEnabled("test.close"));
}

CNA_STUDIO_TEST(ACommandWithNoHandlerSaysSoRatherThanSilentlySucceeding)
{
    // An unimplemented action that reports success is indistinguishable from a broken one.
    StudioActionRegistry registry;
    StudioAction planned;
    planned.id = "test.planned";
    registry.add(std::move(planned));

    CNA_STUDIO_EXPECT(registry.invoke("test.planned") == StudioActionResult::NotImplemented);
}

CNA_STUDIO_TEST(AShortcutInvokesTheSameCommandTheMenuDoes)
{
    StudioActionRegistry registry;
    int ran = 0;

    StudioAction save;
    save.id = "test.save";
    save.shortcut.key = UiKey::S;
    save.shortcut.modifiers.control = true;
    save.run = [&] { ++ran; };
    registry.add(std::move(save));

    StudioShortcut pressed;
    pressed.key = UiKey::S;
    pressed.modifiers.control = true;

    CNA_STUDIO_EXPECT(registry.invokeShortcut(pressed) == StudioActionResult::Invoked);
    CNA_STUDIO_EXPECT_EQ(ran, 1);

    // The same key without the modifier is a different chord and must not fire it.
    StudioShortcut bare;
    bare.key = UiKey::S;
    CNA_STUDIO_EXPECT(registry.invokeShortcut(bare) == StudioActionResult::NotFound);
}

CNA_STUDIO_TEST(RebindingRefusesAChordAlreadyInUse)
{
    // Two commands on one chord means one of them has stopped working, and the user who bound the
    // second has no way to discover which.
    StudioActionRegistry registry;
    registerCoreStudioActions(registry);

    StudioShortcut ctrlS;
    ctrlS.key = UiKey::S;
    ctrlS.modifiers.control = true;

    std::string conflict;
    CNA_STUDIO_EXPECT(!registry.rebind("studio.edit.undo", ctrlS, &conflict));
    CNA_STUDIO_EXPECT_EQ(conflict, std::string{"studio.file.save"});

    // Rebinding a command to the chord it already holds is not a conflict with itself.
    CNA_STUDIO_EXPECT(registry.rebind("studio.file.save", ctrlS));
}

CNA_STUDIO_TEST(RegisteringAnIdTwiceReplacesRatherThanShadows)
{
    StudioActionRegistry registry;
    int first = 0, second = 0;

    StudioAction a;
    a.id = "test.action";
    a.run = [&] { ++first; };
    registry.add(std::move(a));

    StudioAction b;
    b.id = "test.action";
    b.run = [&] { ++second; };
    CNA_STUDIO_EXPECT(registry.add(std::move(b)));

    registry.invoke("test.action");
    CNA_STUDIO_EXPECT_EQ(registry.size(), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(first, 0);
    CNA_STUDIO_EXPECT_EQ(second, 1);
}

CNA_STUDIO_TEST(AHandlerMayRegisterMoreCommandsWithoutCrashing)
{
    // A plugin loading, or a tool installing its own actions. Registering reallocates the command
    // vector, and invoking through a pointer into it would read freed memory -- intermittently,
    // and looking like anything but this.
    StudioActionRegistry registry;

    StudioAction loader;
    loader.id = "test.loadPlugin";
    loader.run = [&] {
        for (int i = 0; i < 64; ++i)
        {
            StudioAction added;
            added.id = "plugin.command." + std::to_string(i);
            added.run = [] {};
            registry.add(std::move(added));
        }
    };
    registry.add(std::move(loader));

    CNA_STUDIO_EXPECT(registry.invoke("test.loadPlugin") == StudioActionResult::Invoked);
    CNA_STUDIO_EXPECT_EQ(registry.size(), std::size_t{65});
}

CNA_STUDIO_TEST(TheCoreCommandSetIsRegisteredAndCoherent)
{
    StudioActionRegistry registry;
    registerCoreStudioActions(registry);

    CNA_STUDIO_EXPECT(registry.size() >= 20);

    std::set<std::string> ids;
    for (const StudioAction& command : registry.commands())
    {
        // Ids are written into preferences and shortcut bindings; a duplicate would make one of
        // them unreachable.
        CNA_STUDIO_EXPECT(ids.insert(command.id).second);
        CNA_STUDIO_EXPECT(!command.label.empty());
        // A command with no description has no tooltip and no entry in the shortcut editor.
        CNA_STUDIO_EXPECT(!command.description.empty());
    }

    for (const char* expected : {"studio.file.save", "studio.edit.undo", "studio.edit.redo",
                                 "studio.view.focusSelected", "studio.play.play",
                                 "studio.build.build"})
    {
        CNA_STUDIO_EXPECT(registry.find(expected) != nullptr);
    }
}

CNA_STUDIO_TEST(NoTwoCoreCommandsShareAShortcut)
{
    StudioActionRegistry registry;
    registerCoreStudioActions(registry);

    std::vector<StudioShortcut> seen;
    for (const StudioAction& command : registry.commands())
    {
        if (!command.shortcut.isBound()) { continue; }
        for (const StudioShortcut& other : seen)
        {
            if (other == command.shortcut)
            {
                CnaStudioTest::reportFailure(__FILE__, __LINE__,
                    "two core commands share " + describeStudioShortcut(command.shortcut)
                    + "; one of them can never be reached from the keyboard");
            }
            CNA_STUDIO_EXPECT(!(other == command.shortcut));
        }
        seen.push_back(command.shortcut);
    }
}

CNA_STUDIO_TEST(EveryCoreCommandLandsInANamedMenu)
{
    StudioActionRegistry registry;
    registerCoreStudioActions(registry);

    // Over the enum rather than a hand-written list of its values, which is what this loop used to
    // be. A list like that agrees with the enum exactly until somebody adds a category -- and then
    // it silently stops counting a whole menu's commands, which is the failure this test exists to
    // catch happening to the test itself. `Help` is last and stays last for that reason.
    std::size_t total = 0;
    for (int value = 0; value <= static_cast<int>(StudioActionCategory::Help); ++value)
    {
        const auto category = static_cast<StudioActionCategory>(value);
        CNA_STUDIO_EXPECT(!studioActionCategoryName(category).empty());
        total += registry.inCategory(category).size();
    }
    // Every command is reachable from some menu. One that is in no category is invocable only by
    // a shortcut nobody can discover.
    CNA_STUDIO_EXPECT_EQ(total, registry.size());
}

CNA_STUDIO_TEST(ShortcutsRenderInTheConventionalOrder)
{
    StudioShortcut shortcut;
    shortcut.key = UiKey::S;
    shortcut.modifiers.control = true;
    shortcut.modifiers.shift = true;
    // Ctrl before Alt before Shift, as every platform's menus write it. Reordering makes a
    // familiar chord read as an unfamiliar one.
    CNA_STUDIO_EXPECT_EQ(describeStudioShortcut(shortcut), std::string{"Ctrl+Shift+S"});

    CNA_STUDIO_EXPECT(describeStudioShortcut(StudioShortcut{}).empty());
}
