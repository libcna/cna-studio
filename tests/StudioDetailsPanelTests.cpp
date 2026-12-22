// SPDX-License-Identifier: MS-PL
/**
 * @file StudioDetailsPanelTests.cpp
 * @brief The Details panel: the first ported panel that writes to the document.
 *
 * `plan.md` STUDIO-07007.
 *
 * That is the whole difference between this and the outliner, and it decides what is worth testing.
 * Showing a scene wrong is a bad afternoon; editing one wrong is a lost afternoon's work. So the
 * cases here are about *when* a value reaches the document (on commit, never per keystroke), *how*
 * it gets there (through the command history, so Ctrl+Z reaches it), and what happens to input that
 * is not a value at all.
 */

#include "TestHarness.hpp"

#include <iostream>

#include "CNA/Studio/Assets/AssetCommands.hpp"
#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Assets/AssetDependencies.hpp"
#include "CNA/Studio/Assets/AssetDocumentCache.hpp"
#include "CNA/Studio/Assets/MaterialDocument.hpp"
#include "CNA/Studio/Assets/AssetImporters.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/Core/NumberText.hpp"
#include "CNA/Studio/Scene/SceneTransform.hpp"
#include "CNA/Studio/Assets/AssetShortcuts.hpp"
#include "CNA/Studio/Assets/EnvironmentMapImport.hpp"
#include "CNA/Studio/Assets/TextureImport.hpp"
#include "CNA/Studio/Core/ImageDiff.hpp"
#include "CNA/Studio/Core/PropertyValue.hpp"
#include "CNA/Studio/Core/StudioMath.hpp"
#include "CNA/Studio/Core/Uuid.hpp"
#include "CNA/Studio/Scene/SceneSky.hpp"
#include "CNA/Studio/Scene/SceneValidation.hpp"
#include "CNA/Studio/Scene/SpriteAnimation.hpp"
#include "CNA/Studio/Ui/StudioLog.hpp"
#include "CNA/Studio/Ui/UiDrawData.hpp"
#include "CNA/Studio/Ui/UiInputState.hpp"
#include "CNA/Studio/UiCore/StudioActionRegistry.hpp"
#include "CNA/Studio/UiCore/StudioDockTree.hpp"
#include "CNA/Studio/UiCore/StudioWorkspaceStore.hpp"
#include "CNA/Studio/UiCore/UiRect.hpp"
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include "CNA/Studio/StudioContext.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <cstdint>
#include <set>
#include <cmath>
#include <memory>
#include <string>

using namespace CNA::Studio;

namespace
{

    /** @brief A context with one entity carrying a Transform, selected. */
    struct Fixture
    {
        StudioContext context;
        Uuid entity;

        Fixture()
        {
            StudioEntity subject{Uuid::generate(), "Player"};

            StudioComponent transform{"CNA.Transform"};
            transform.setProperty("position", PropertyValue{StudioVector3{1.0f, 2.0f, 3.0f}});
            subject.getComponents().push_back(std::move(transform));

            entity = subject.getId();
            context.getScene().addEntity(std::move(subject));
            context.select(entity);
        }

        [[nodiscard]] StudioVector3 position() const
        {
            const StudioEntity* found = context.getScene().findEntity(entity);
            if (found == nullptr) { return {}; }
            const StudioComponent* transform = found->findComponent("CNA.Transform");
            if (transform == nullptr) { return {}; }
            return transform->getProperty("position").get<StudioVector3>();
        }

        [[nodiscard]] std::string name() const
        {
            const StudioEntity* found = context.getScene().findEntity(entity);
            return found != nullptr ? found->getName() : std::string{};
        }
    };

}

// ---------------------------------------------------------------------------------------------
// The kinds that used to be read-only (plan.md STUDIO-07018, STUDIO-07019)
// ---------------------------------------------------------------------------------------------

CNA_STUDIO_TEST(TurningAnEntityOffGoesThroughTheHistorySoUndoReachesIt)
{
    // It was the one edit in the panel Ctrl+Z could not reach, and it is the one somebody does by
    // accident: the flag decides whether an entity renders, ticks and answers queries at all.
    Fixture fixture;
    CNA_STUDIO_EXPECT(fixture.context.getScene().findEntity(fixture.entity)->isEnabled());

    auto command = std::make_unique<SetEntityEnabledCommand>(fixture.context.getScene(),
                                                             fixture.entity, false);
    CNA_STUDIO_EXPECT(command->isValid());
    fixture.context.execute(std::move(command));

    CNA_STUDIO_EXPECT(!fixture.context.getScene().findEntity(fixture.entity)->isEnabled());
    CNA_STUDIO_EXPECT_EQ(fixture.context.getHistory().getCount(), std::size_t{1});

    fixture.context.getHistory().undo();
    CNA_STUDIO_EXPECT(fixture.context.getScene().findEntity(fixture.entity)->isEnabled());
}

CNA_STUDIO_TEST(SettingTheEnabledFlagToWhatItAlreadyIsIsRefused)
{
    // An undo stack with no-ops in it makes Ctrl+Z appear to do nothing, which is worse than doing
    // the wrong thing: the user cannot tell how many more to press.
    Fixture fixture;
    const SetEntityEnabledCommand command{fixture.context.getScene(), fixture.entity, true};
    CNA_STUDIO_EXPECT(!command.isValid());

    const SetEntityEnabledCommand missing{fixture.context.getScene(), Uuid::generate(), false};
    CNA_STUDIO_EXPECT(!missing.isValid());
}

CNA_STUDIO_TEST(RepeatedEnabledFlipsMergeIntoOneUndoStep)
{
    Fixture fixture;
    fixture.context.execute(
        std::make_unique<SetEntityEnabledCommand>(fixture.context.getScene(), fixture.entity, false),
        MergePolicy::MergeWithPrevious);
    fixture.context.execute(
        std::make_unique<SetEntityEnabledCommand>(fixture.context.getScene(), fixture.entity, true),
        MergePolicy::MergeWithPrevious);

    CNA_STUDIO_EXPECT_EQ(fixture.context.getHistory().getCount(), std::size_t{1});

    // And undoing that one step returns to where it started, not to the intermediate state.
    fixture.context.getHistory().undo();
    CNA_STUDIO_EXPECT(fixture.context.getScene().findEntity(fixture.entity)->isEnabled());
}

// ------------------------------------------------------------------------------------------------
// Adding and removing components (STUDIO-07040)
//
// The gap that stopped Dear ImGui being deleted. The prototype's Inspector has had an Add Component
// control since it existed and the native Details panel had none -- so an entity created in the
// native shell could never be given anything to do. The migration inventory did not catch it
// because it accounts for panels, menus, toolbars and shortcuts, and this is a button inside a
// panel. These tests are at the level the inventory did not reach.
//
// Both sweep for the control rather than computing a pixel, like every other test in this file: a
// test that computes a coordinate becomes, the first time a metric changes, a test that clicks
// nothing and passes.
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// The asset inspector (STUDIO-07045)
//
// One of the five Inspector sections `STUDIO-07041` found with no native answer, and therefore one
// of the five things that stop Dear ImGui being deleted. The prototype shows a selected asset's
// identity and its importer's settings; the native Details panel showed the scene settings, because
// it could not see that an asset had been selected at all.
// ------------------------------------------------------------------------------------------------


// ------------------------------------------------------------------------------------------------
// Lists and structures (STUDIO-07054)
//
// `studioPropertyEditor` draws *a control in a rect*, which is the right shape for every scalar
// kind and the wrong shape for these two: a list of four frames needs four rows, and a rect cannot
// grow. What that cost was concrete -- a sprite animation's frame list and a model renderer's
// per-part material overrides could not be edited in the native shell at all.
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Angles surviving gimbal lock (STUDIO-07057)
//
// A rotation is stored as a quaternion and edited as Euler angles, and the conversion is not
// injective: at gimbal lock, several triples of angles produce the same rotation, so recomputing
// fresh from the quaternion every frame can show a *different* triple from the one just typed --
// the field a user is looking at changes under them while they are still looking at it. The
// prototype keeps what was typed for as long as the stored value is still exactly the one it
// produced; the native editor converted afresh every frame.
// ------------------------------------------------------------------------------------------------


// ------------------------------------------------------------------------------------------------
// The dependency section (STUDIO-09012)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Finding a missing asset's file again (STUDIO-09013)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Asset metadata and import settings (STUDIO-09014)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// The Details panel stops opening files to draw itself (STUDIO-30016)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Typed asset slots (STUDIO-19009)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Ranged numeric properties (STUDIO-19003)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Conditional properties (STUDIO-20001)
// ------------------------------------------------------------------------------------------------

/** @brief The rule itself, over the values a condition can be written against. */
CNA_STUDIO_TEST(APropertysConditionIsMetByItsSiblingsValueAndFailsOpenWithoutOne)
{
    PropertyDescriptor range;
    range.name = "range";
    range.type = PropertyType::Float;
    range.appliesWhen = PropertyAppliesWhen{"kind", {"Point", "Spot"}};

    const PropertyValue point{PropertyValue::EnumValue{"Point"}};
    const PropertyValue spot{PropertyValue::EnumValue{"Spot"}};
    const PropertyValue directional{PropertyValue::EnumValue{"Directional"}};

    CNA_STUDIO_EXPECT(studioPropertyConditionMet(range, &point));
    CNA_STUDIO_EXPECT(studioPropertyConditionMet(range, &spot));
    CNA_STUDIO_EXPECT(!studioPropertyConditionMet(range, &directional));

    // Fails open, deliberately. A condition naming a property that is not there is a mistake in a
    // descriptor, and greying a field a user needs with no way to find out why is the more
    // expensive way to be wrong. The mistake itself is caught by the guard below.
    CNA_STUDIO_EXPECT(studioPropertyConditionMet(range, nullptr));

    // And a value with no spelling -- a float, a colour, a reference -- is not something a
    // condition can be written against, so it applies rather than silently never matching.
    const PropertyValue number{2.0f};
    CNA_STUDIO_EXPECT(studioPropertyConditionMet(range, &number));

    // A property with no condition is every other property in the editor.
    PropertyDescriptor plain;
    plain.name = "intensity";
    CNA_STUDIO_EXPECT(plain.appliesWhen.isAlways());
    CNA_STUDIO_EXPECT(studioPropertyConditionMet(plain, nullptr));
    CNA_STUDIO_EXPECT(studioPropertyConditionMet(plain, &directional));

    // The two spellings a condition understands, and the silence for everything else.
    CNA_STUDIO_EXPECT_EQ(studioPropertyConditionText(directional), std::string{"Directional"});
    CNA_STUDIO_EXPECT_EQ(studioPropertyConditionText(PropertyValue{true}), std::string{"true"});
    CNA_STUDIO_EXPECT_EQ(studioPropertyConditionText(PropertyValue{false}), std::string{"false"});
    CNA_STUDIO_EXPECT(studioPropertyConditionText(number).empty());
}

/**
 * @brief Every condition names a sibling that exists and can hold the values it asks for.
 *
 * The failure this guards is silent in both directions. A condition naming a property that is not
 * there fails open, so the field stays live and the rule does nothing — it looks exactly like a
 * descriptor with no condition at all. A condition asking for a value the sibling's enumeration
 * does not offer fails *closed* forever: the field is greyed on every kind, and the tooltip
 * explaining why names a value the user cannot select.
 */
CNA_STUDIO_TEST(EveryConditionalPropertyNamesASiblingThatCanSatisfyIt)
{
    ComponentRegistry registry;
    registerBuiltinComponents(registry);

    std::size_t conditionsChecked = 0;

    for (const std::string& typeId : registry.getTypeIds())
    {
        const ComponentDescriptor* found = registry.find(typeId);
        CNA_STUDIO_EXPECT(found != nullptr);
        if (found == nullptr) { continue; }
        const ComponentDescriptor& component = *found;

        for (const PropertyDescriptor& property : component.properties)
        {
            if (property.appliesWhen.isAlways()) { continue; }
            ++conditionsChecked;

            const PropertyDescriptor* sibling =
                component.findProperty(property.appliesWhen.property);
            if (sibling == nullptr)
            {
                CnaStudioTest::reportFailure(__FILE__, __LINE__,
                    component.typeId + "." + property.name + " applies when '"
                    + property.appliesWhen.property + "' is set, and that property does not exist.");
                continue;
            }

            // A condition with no values is one that can never be satisfied.
            CNA_STUDIO_EXPECT(!property.appliesWhen.values.empty());

            // And it must be a kind a condition can be written against at all.
            const bool spellable = sibling->type == PropertyType::Enum
                                   || sibling->type == PropertyType::Boolean;
            if (!spellable)
            {
                CnaStudioTest::reportFailure(__FILE__, __LINE__,
                    component.typeId + "." + property.name + " is conditional on '"
                    + sibling->name + "', which is not an enumeration or a boolean.");
                continue;
            }

            for (const std::string& wanted : property.appliesWhen.values)
            {
                const bool offered =
                    sibling->type == PropertyType::Boolean
                        ? (wanted == "true" || wanted == "false")
                        : std::find(sibling->enumOptions.begin(), sibling->enumOptions.end(),
                                    wanted)
                              != sibling->enumOptions.end();
                if (!offered)
                {
                    CnaStudioTest::reportFailure(__FILE__, __LINE__,
                        component.typeId + "." + property.name + " applies when '" + sibling->name
                        + "' is '" + wanted + "', which is not one of its values.");
                }
            }
        }
    }

    // A scan that found no condition would agree with everything. `CNA.Light`'s Range is the one
    // that exists today; this number goes up as the rule is used.
    CNA_STUDIO_EXPECT(conditionsChecked >= 1);
}

// ------------------------------------------------------------------------------------------------
// `plan.md` CORE-04 — the Details panel reads as a property grid
// ------------------------------------------------------------------------------------------------

