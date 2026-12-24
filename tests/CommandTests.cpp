// SPDX-License-Identifier: MS-PL
/**
 * @file CommandTests.cpp
 * @brief Tests for the undo/redo stack and every concrete scene command.
 *
 * Undo is the feature that cannot be retrofitted (ANALYSIS.md decision D-06), so it gets the
 * densest coverage in the suite -- including the cases editors habitually get wrong: the saved
 * marker moving in both directions, merging collapsing a drag into one entry, and restoring a
 * property that was previously *absent* rather than previously zero.
 */

#include "TestHarness.hpp"

#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/Scene/SceneDocument.hpp"
#include "CNA/Studio/Scene/SceneTransform.hpp"

#include <cmath>
#include <stdexcept>

using namespace CNA::Studio;

namespace
{
    ComponentRegistry makeRegistry()
    {
        ComponentRegistry registry;
        registerBuiltinComponents(registry);
        return registry;
    }

    StudioEntity makeEntity(const ComponentRegistry& registry, std::string name)
    {
        StudioEntity entity{Uuid::generate(), std::move(name)};
        StudioComponent transform{BuiltinComponentIds::kTransform};
        transform.applyDefaults(*registry.find(BuiltinComponentIds::kTransform));
        entity.addComponent(std::move(transform));
        return entity;
    }

    /** @brief A command that only counts its own execute/undo calls. */
    class CountingCommand final : public StudioCommand
    {
    public:
        CountingCommand(int& executeCount, int& undoCount)
            : executeCount_(&executeCount), undoCount_(&undoCount) {}

        void execute() override { ++*executeCount_; }
        void undo() override { ++*undoCount_; }
        [[nodiscard]] std::string getDescription() const override { return "Counting"; }

    private:
        int* executeCount_;
        int* undoCount_;
    };
}

CNA_STUDIO_TEST(HistoryExecutesUndoesAndRedoes)
{
    int executeCount = 0;
    int undoCount = 0;
    CommandHistory history;

    history.execute(std::make_unique<CountingCommand>(executeCount, undoCount));
    CNA_STUDIO_EXPECT_EQ(executeCount, 1);
    CNA_STUDIO_EXPECT(history.canUndo());
    CNA_STUDIO_EXPECT(!history.canRedo());

    CNA_STUDIO_EXPECT(history.undo());
    CNA_STUDIO_EXPECT_EQ(undoCount, 1);
    CNA_STUDIO_EXPECT(!history.canUndo());
    CNA_STUDIO_EXPECT(history.canRedo());

    CNA_STUDIO_EXPECT(history.redo());
    CNA_STUDIO_EXPECT_EQ(executeCount, 2);
    CNA_STUDIO_EXPECT(!history.redo());
}

CNA_STUDIO_TEST(HistoryDiscardsRedoTailOnNewCommand)
{
    int executeCount = 0;
    int undoCount = 0;
    CommandHistory history;

    history.execute(std::make_unique<CountingCommand>(executeCount, undoCount));
    history.execute(std::make_unique<CountingCommand>(executeCount, undoCount));
    history.undo();
    CNA_STUDIO_EXPECT(history.canRedo());

    history.execute(std::make_unique<CountingCommand>(executeCount, undoCount));
    CNA_STUDIO_EXPECT(!history.canRedo());
    CNA_STUDIO_EXPECT_EQ(history.getCount(), std::size_t{2});
}

CNA_STUDIO_TEST(HistoryTracksDirtyStateInBothDirections)
{
    int executeCount = 0;
    int undoCount = 0;
    CommandHistory history;

    CNA_STUDIO_EXPECT(!history.isDirty());

    history.execute(std::make_unique<CountingCommand>(executeCount, undoCount));
    CNA_STUDIO_EXPECT(history.isDirty());

    history.markSaved();
    CNA_STUDIO_EXPECT(!history.isDirty());

    // Undoing back past the save point must mark the document dirty again -- the file on disk no
    // longer matches what is in memory, even though the change count went down.
    history.undo();
    CNA_STUDIO_EXPECT(history.isDirty());

    history.redo();
    CNA_STUDIO_EXPECT(!history.isDirty());
}

CNA_STUDIO_TEST(HistoryHonoursItsRetentionLimit)
{
    int executeCount = 0;
    int undoCount = 0;
    CommandHistory history;
    history.setLimit(3);

    for (int index = 0; index < 10; ++index)
    {
        history.execute(std::make_unique<CountingCommand>(executeCount, undoCount));
    }
    CNA_STUDIO_EXPECT_EQ(history.getCount(), std::size_t{3});
    CNA_STUDIO_EXPECT_EQ(history.getCursor(), std::size_t{3});
    CNA_STUDIO_EXPECT(history.canUndo());
}

CNA_STUDIO_TEST(HistoryDescribesEveryEntryAndSaysWhereSavedIs)
{
    int executeCount = 0;
    int undoCount = 0;
    CommandHistory history;

    // What the history panel is a view over: a label per entry, and a position for the file on
    // disk. Both have to survive undo, or the panel would relabel itself as the user navigates.
    history.execute(std::make_unique<CountingCommand>(executeCount, undoCount));
    history.markSaved();
    history.execute(std::make_unique<CountingCommand>(executeCount, undoCount));

    CNA_STUDIO_EXPECT_EQ(history.getDescriptionAt(0), std::string{"Counting"});
    CNA_STUDIO_EXPECT_EQ(history.getDescriptionAt(1), std::string{"Counting"});
    CNA_STUDIO_EXPECT(history.getDescriptionAt(2).empty());
    CNA_STUDIO_EXPECT_EQ(history.getSavedCursor(), std::ptrdiff_t{1});

    history.undo();
    CNA_STUDIO_EXPECT_EQ(history.getSavedCursor(), std::ptrdiff_t{1});
    CNA_STUDIO_EXPECT_EQ(history.getDescriptionAt(1), std::string{"Counting"});

    // A new command discards the redo tail. When the saved state lived in that tail, no sequence
    // of undo and redo can return to it, and the panel must stop claiming any row is the file.
    history.undo();
    history.execute(std::make_unique<CountingCommand>(executeCount, undoCount));
    CNA_STUDIO_EXPECT(history.getSavedCursor() < 0);
    CNA_STUDIO_EXPECT(history.isDirty());
}

CNA_STUDIO_TEST(CreateEntityCommandUndoesCleanly)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;

    auto command = std::make_unique<CreateEntityCommand>(scene, makeEntity(registry, "Player"));
    const Uuid id = command->getEntityId();
    CNA_STUDIO_EXPECT(id.isValid());

    history.execute(std::move(command));
    CNA_STUDIO_EXPECT_EQ(scene.getEntityCount(), std::size_t{1});

    history.undo();
    CNA_STUDIO_EXPECT_EQ(scene.getEntityCount(), std::size_t{0});

    // Redo must restore the same id, or every reference to the entity would break on each redo.
    history.redo();
    CNA_STUDIO_EXPECT(scene.findEntity(id) != nullptr);
}

CNA_STUDIO_TEST(DeleteEntityCommandRestoresTheWholeSubtree)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;

    const Uuid root = scene.addEntity(makeEntity(registry, "Root"));
    const Uuid middle = scene.addEntity(makeEntity(registry, "Middle"));
    const Uuid leaf = scene.addEntity(makeEntity(registry, "Leaf"));
    scene.reparentEntity(middle, root);
    scene.reparentEntity(leaf, middle);

    history.execute(std::make_unique<DeleteEntityCommand>(scene, root));
    CNA_STUDIO_EXPECT_EQ(scene.getEntityCount(), std::size_t{0});

    history.undo();
    CNA_STUDIO_EXPECT_EQ(scene.getEntityCount(), std::size_t{3});
    CNA_STUDIO_EXPECT(scene.findEntity(leaf) != nullptr);
    // The hierarchy has to come back intact, not as three loose roots.
    CNA_STUDIO_EXPECT(scene.findEntity(leaf)->getParentId() == middle);
    CNA_STUDIO_EXPECT(scene.findEntity(middle)->getParentId() == root);
    CNA_STUDIO_EXPECT_EQ(scene.getRootEntities().size(), std::size_t{1});
}

CNA_STUDIO_TEST(RenameAndReparentCommandsUndo)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;

    const Uuid parent = scene.addEntity(makeEntity(registry, "Parent"));
    const Uuid child = scene.addEntity(makeEntity(registry, "Child"));

    history.execute(std::make_unique<RenameEntityCommand>(scene, child, "Renamed"));
    CNA_STUDIO_EXPECT_EQ(scene.findEntity(child)->getName(), std::string{"Renamed"});
    history.undo();
    CNA_STUDIO_EXPECT_EQ(scene.findEntity(child)->getName(), std::string{"Child"});

    history.execute(std::make_unique<ReparentEntityCommand>(scene, child, parent));
    CNA_STUDIO_EXPECT(scene.findEntity(child)->getParentId() == parent);
    history.undo();
    CNA_STUDIO_EXPECT(!scene.findEntity(child)->getParentId().isValid());
}

/**
 * A reparent leaves the entity where it is in the world (`plan.md` STUDIO-12010).
 *
 * An entity's stored position, rotation and scale are relative to its parent, so moving it under a
 * different one and leaving the numbers alone moves the *object* -- across the level, if the new
 * parent is somewhere else. This used to do exactly that, so dropping a prop onto a moved rig in
 * the Outliner teleported it. The numbers are the implementation and the object is what the user is
 * looking at, so the object is what stays still.
 *
 * The parent here is moved, turned and scaled together, because each of the three is a separate
 * chance to get the inverse wrong and a parent that is only moved would catch none of them.
 */
CNA_STUDIO_TEST(AReparentLeavesTheEntityWhereItIsInTheWorld)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;

    const Uuid rig = scene.addEntity(makeEntity(registry, "Rig"));
    StudioComponent* rigTransform =
        scene.findEntityForEdit(rig)->findComponent(BuiltinComponentIds::kTransform);
    rigTransform->setProperty("position", PropertyValue{StudioVector3{100.0f, -40.0f, 25.0f}});
    rigTransform->setProperty("scale", PropertyValue{StudioVector3{2.0f, 2.0f, 2.0f}});

    // A quarter turn about Z, so the parent's rotation is a real one rather than the identity that
    // makes every inverse look correct.
    const float eighth = 0.39269908f;  // pi / 8: half the angle, as a quaternion takes it
    rigTransform->setProperty(
        "rotation", PropertyValue{StudioQuaternion{0.0f, 0.0f, std::sin(eighth), std::cos(eighth)}});

    const Uuid prop = scene.addEntity(makeEntity(registry, "Crate"));
    StudioComponent* propTransform =
        scene.findEntityForEdit(prop)->findComponent(BuiltinComponentIds::kTransform);
    propTransform->setProperty("position", PropertyValue{StudioVector3{10.0f, 20.0f, -5.0f}});
    propTransform->setProperty("scale", PropertyValue{StudioVector3{3.0f, 3.0f, 3.0f}});

    const std::optional<WorldTransform> before = computeWorldTransform(scene, prop);
    CNA_STUDIO_EXPECT(before.has_value());
    if (!before) { return; }

    history.execute(std::make_unique<ReparentEntityCommand>(scene, prop, rig));
    CNA_STUDIO_EXPECT(scene.findEntity(prop)->getParentId() == rig);

    const std::optional<WorldTransform> after = computeWorldTransform(scene, prop);
    CNA_STUDIO_EXPECT(after.has_value());
    if (!after) { return; }

    const auto near = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
    CNA_STUDIO_EXPECT(near(after->position.x, before->position.x));
    CNA_STUDIO_EXPECT(near(after->position.y, before->position.y));
    CNA_STUDIO_EXPECT(near(after->position.z, before->position.z));
    CNA_STUDIO_EXPECT(near(after->scale.x, before->scale.x));
    CNA_STUDIO_EXPECT(near(after->rotation.z, before->rotation.z));
    CNA_STUDIO_EXPECT(near(after->rotation.w, before->rotation.w));

    // The *numbers* did change, which is the other half of the claim: an implementation that left
    // them alone and happened to pass the world check would be one where the parent was identity.
    const StudioVector3 local =
        scene.findEntity(prop)->findComponent(BuiltinComponentIds::kTransform)
            ->getProperty("position").get<StudioVector3>();
    CNA_STUDIO_EXPECT(!near(local.x, 10.0f) || !near(local.y, 20.0f));

    // And undo puts back the parent *and* the numbers, so the entity is where it was and stored the
    // way it was -- a file saved after an undo has to match one saved before the command.
    history.undo();
    CNA_STUDIO_EXPECT(!scene.findEntity(prop)->getParentId().isValid());

    const StudioVector3 restored =
        scene.findEntity(prop)->findComponent(BuiltinComponentIds::kTransform)
            ->getProperty("position").get<StudioVector3>();
    CNA_STUDIO_EXPECT(near(restored.x, 10.0f));
    CNA_STUDIO_EXPECT(near(restored.y, 20.0f));
    CNA_STUDIO_EXPECT(near(restored.z, -5.0f));

    const StudioVector3 restoredScale =
        scene.findEntity(prop)->findComponent(BuiltinComponentIds::kTransform)
            ->getProperty("scale").get<StudioVector3>();
    CNA_STUDIO_EXPECT(near(restoredScale.x, 3.0f));
}

/**
 * A parent with a zero scale flattens the space its child lives in (`plan.md` STUDIO-12010).
 *
 * There is then no local number that puts the child back where it was, because every local number
 * multiplies to the same place. Keeping the world value is the closest thing to "where it was" that
 * exists -- and it is what the child gets back the moment the parent is given a size again, which a
 * division that produced an infinity or a NaN would not be.
 */
CNA_STUDIO_TEST(AReparentUnderAFlattenedParentStaysFinite)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;

    const Uuid flat = scene.addEntity(makeEntity(registry, "Flattened"));
    scene.findEntityForEdit(flat)->findComponent(BuiltinComponentIds::kTransform)
        ->setProperty("scale", PropertyValue{StudioVector3{1.0f, 0.0f, 1.0f}});

    const Uuid prop = scene.addEntity(makeEntity(registry, "Crate"));
    scene.findEntityForEdit(prop)->findComponent(BuiltinComponentIds::kTransform)
        ->setProperty("position", PropertyValue{StudioVector3{4.0f, 7.0f, 0.0f}});

    history.execute(std::make_unique<ReparentEntityCommand>(scene, prop, flat));

    const StudioVector3 local =
        scene.findEntity(prop)->findComponent(BuiltinComponentIds::kTransform)
            ->getProperty("position").get<StudioVector3>();
    CNA_STUDIO_EXPECT(std::isfinite(local.x));
    CNA_STUDIO_EXPECT(std::isfinite(local.y));
    CNA_STUDIO_EXPECT(std::isfinite(local.z));

    // The axis that survived is exact; the flattened one keeps its world value, which is what the
    // child comes back to when the parent is given a size again.
    CNA_STUDIO_EXPECT(std::fabs(local.x - 4.0f) < 0.01f);
    CNA_STUDIO_EXPECT(std::fabs(local.y - 7.0f) < 0.01f);
}

CNA_STUDIO_TEST(SetPropertyCommandUndoesToTheOriginalValue)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;

    const Uuid id = scene.addEntity(makeEntity(registry, "Player"));

    history.execute(std::make_unique<SetPropertyCommand>(
        scene, id, BuiltinComponentIds::kTransform, "position",
        PropertyValue{StudioVector3{10.0f, 20.0f, 0.0f}}));

    const StudioComponent* transform = scene.findEntity(id)->findComponent(BuiltinComponentIds::kTransform);
    CNA_STUDIO_EXPECT_EQ(transform->getProperty("position").get<StudioVector3>().x, 10.0f);

    history.undo();
    CNA_STUDIO_EXPECT_EQ(transform->getProperty("position").get<StudioVector3>().x, 0.0f);
}

CNA_STUDIO_TEST(SetPropertyCommandRestoresAbsenceNotJustValue)
{
    // A scene file that omitted an optional field must be able to go back to omitting it, or an
    // undone edit would silently start writing a field the file never had.
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;

    StudioEntity entity{Uuid::generate(), "Sparse"};
    entity.addComponent(StudioComponent{BuiltinComponentIds::kTransform});
    const Uuid id = scene.addEntity(std::move(entity));

    const StudioComponent* transform = scene.findEntity(id)->findComponent(BuiltinComponentIds::kTransform);
    CNA_STUDIO_EXPECT(!transform->hasProperty("position"));

    history.execute(std::make_unique<SetPropertyCommand>(
        scene, id, BuiltinComponentIds::kTransform, "position", PropertyValue{StudioVector3{1.0f, 0.0f, 0.0f}}));
    CNA_STUDIO_EXPECT(transform->hasProperty("position"));

    history.undo();
    CNA_STUDIO_EXPECT(!transform->hasProperty("position"));
}

CNA_STUDIO_TEST(SetPropertyCommandMergesAcrossADrag)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;

    const Uuid id = scene.addEntity(makeEntity(registry, "Player"));

    // Simulates a gizmo drag: many small property changes in one interaction.
    for (int step = 1; step <= 50; ++step)
    {
        history.execute(std::make_unique<SetPropertyCommand>(
                            scene, id, BuiltinComponentIds::kTransform, "position",
                            PropertyValue{StudioVector3{static_cast<float>(step), 0.0f, 0.0f}}),
                        MergePolicy::MergeWithPrevious);
    }

    // One drag must be one undo step, not fifty.
    CNA_STUDIO_EXPECT_EQ(history.getCount(), std::size_t{1});

    const StudioComponent* transform = scene.findEntity(id)->findComponent(BuiltinComponentIds::kTransform);
    CNA_STUDIO_EXPECT_EQ(transform->getProperty("position").get<StudioVector3>().x, 50.0f);

    // ...and undoing it must return to where the drag started, not to step 49.
    history.undo();
    CNA_STUDIO_EXPECT_EQ(transform->getProperty("position").get<StudioVector3>().x, 0.0f);
}

CNA_STUDIO_TEST(SetPropertyCommandDoesNotMergeAcrossDifferentTargets)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;

    const Uuid first = scene.addEntity(makeEntity(registry, "First"));
    const Uuid second = scene.addEntity(makeEntity(registry, "Second"));

    history.execute(std::make_unique<SetPropertyCommand>(
                        scene, first, BuiltinComponentIds::kTransform, "position",
                        PropertyValue{StudioVector3{1.0f, 0.0f, 0.0f}}),
                    MergePolicy::MergeWithPrevious);
    history.execute(std::make_unique<SetPropertyCommand>(
                        scene, second, BuiltinComponentIds::kTransform, "position",
                        PropertyValue{StudioVector3{2.0f, 0.0f, 0.0f}}),
                    MergePolicy::MergeWithPrevious);

    // Different entities: alternating between two objects must stay two undo steps.
    CNA_STUDIO_EXPECT_EQ(history.getCount(), std::size_t{2});

    history.execute(std::make_unique<SetPropertyCommand>(
                        scene, second, BuiltinComponentIds::kTransform, "scale",
                        PropertyValue{StudioVector3{2.0f, 2.0f, 2.0f}}),
                    MergePolicy::MergeWithPrevious);

    // Same entity, different property: still a separate step.
    CNA_STUDIO_EXPECT_EQ(history.getCount(), std::size_t{3});
}

CNA_STUDIO_TEST(AddAndRemoveComponentCommandsUndo)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;

    const Uuid id = scene.addEntity(makeEntity(registry, "Player"));

    auto add = std::make_unique<AddComponentCommand>(scene, registry, id, BuiltinComponentIds::kSpriteRenderer);
    CNA_STUDIO_EXPECT(add->isValid());
    history.execute(std::move(add));

    const StudioEntity* entity = scene.findEntity(id);
    CNA_STUDIO_EXPECT(entity->findComponent(BuiltinComponentIds::kSpriteRenderer) != nullptr);
    // The new component must arrive populated with its declared defaults, not empty.
    CNA_STUDIO_EXPECT(entity->findComponent(BuiltinComponentIds::kSpriteRenderer)->hasProperty("tint"));

    history.undo();
    CNA_STUDIO_EXPECT(scene.findEntity(id)->findComponent(BuiltinComponentIds::kSpriteRenderer) == nullptr);

    history.redo();
    auto remove = std::make_unique<RemoveComponentCommand>(scene, registry, id, BuiltinComponentIds::kSpriteRenderer);
    CNA_STUDIO_EXPECT(remove->isValid());
    history.execute(std::move(remove));
    CNA_STUDIO_EXPECT(scene.findEntity(id)->findComponent(BuiltinComponentIds::kSpriteRenderer) == nullptr);

    history.undo();
    CNA_STUDIO_EXPECT(scene.findEntity(id)->findComponent(BuiltinComponentIds::kSpriteRenderer) != nullptr);
}

CNA_STUDIO_TEST(AddComponentCommandRefusesADuplicateUniqueComponent)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;

    const Uuid id = scene.addEntity(makeEntity(registry, "Player"));

    const AddComponentCommand duplicate{scene, registry, id, BuiltinComponentIds::kTransform};
    CNA_STUDIO_EXPECT(!duplicate.isValid());

    const AddComponentCommand unknown{scene, registry, id, "Nope.NotRegistered"};
    CNA_STUDIO_EXPECT(!unknown.isValid());
}

CNA_STUDIO_TEST(RemoveComponentCommandRefusesARequiredComponent)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;

    const Uuid id = scene.addEntity(makeEntity(registry, "Player"));

    // Transform is marked required: an entity without one has no position at all.
    const RemoveComponentCommand removeTransform{scene, registry, id, BuiltinComponentIds::kTransform};
    CNA_STUDIO_EXPECT(!removeTransform.isValid());

    const RemoveComponentCommand removeAbsent{scene, registry, id, BuiltinComponentIds::kCamera};
    CNA_STUDIO_EXPECT(!removeAbsent.isValid());
}

CNA_STUDIO_TEST(AudioSourceIsRepeatableUnlikeTransform)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;

    const Uuid id = scene.addEntity(makeEntity(registry, "Noisy"));

    auto first = std::make_unique<AddComponentCommand>(scene, registry, id, BuiltinComponentIds::kAudioSource);
    CNA_STUDIO_EXPECT(first->isValid());
    history.execute(std::move(first));

    auto second = std::make_unique<AddComponentCommand>(scene, registry, id, BuiltinComponentIds::kAudioSource);
    CNA_STUDIO_EXPECT(second->isValid());
    history.execute(std::move(second));

    CNA_STUDIO_EXPECT_EQ(scene.findEntity(id)->getComponents().size(), std::size_t{3});

    // Undo must remove exactly the one this command added, leaving the first in place.
    history.undo();
    CNA_STUDIO_EXPECT_EQ(scene.findEntity(id)->getComponents().size(), std::size_t{2});
    CNA_STUDIO_EXPECT(scene.findEntity(id)->findComponent(BuiltinComponentIds::kAudioSource) != nullptr);
}

CNA_STUDIO_TEST(RemovingByIndexTakesTheInstanceThatWasAskedFor)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;

    const Uuid id = scene.addEntity(makeEntity(registry, "Noisy"));

    for (int instance = 0; instance < 2; ++instance)
    {
        auto add = std::make_unique<AddComponentCommand>(scene, registry, id,
                                                         BuiltinComponentIds::kAudioSource);
        CNA_STUDIO_EXPECT(add->isValid());
        history.execute(std::move(add));
    }

    // Tell the two apart, so "the wrong one was removed" is visible rather than merely plausible.
    scene.findEntityForEdit(id)->getComponents()[1].setProperty("volume", PropertyValue{0.25f});
    scene.findEntityForEdit(id)->getComponents()[2].setProperty("volume", PropertyValue{0.75f});

    // A type-based remove takes the first instance. The inspector needs the one the user clicked,
    // and the two look identical afterwards, so getting this wrong is silent.
    auto remove = std::make_unique<RemoveComponentCommand>(scene, registry, id, std::size_t{2});
    CNA_STUDIO_EXPECT(remove->isValid());
    history.execute(std::move(remove));

    const StudioEntity* entity = scene.findEntity(id);
    CNA_STUDIO_EXPECT_EQ(entity->getComponents().size(), std::size_t{2});
    CNA_STUDIO_EXPECT_EQ(entity->getComponents()[1].getProperty("volume").get<float>(), 0.25f);

    // Undo puts it back where it was, so the inspector's ordering survives.
    history.undo();
    CNA_STUDIO_EXPECT_EQ(scene.findEntity(id)->getComponents().size(), std::size_t{3});
    CNA_STUDIO_EXPECT_EQ(scene.findEntity(id)->getComponents()[2].getProperty("volume").get<float>(),
                         0.75f);
}

CNA_STUDIO_TEST(RemovingByIndexRefusesARequiredComponentAndAPastTheEndIndex)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;

    const Uuid id = scene.addEntity(makeEntity(registry, "Solid"));

    // Index 0 is the transform, which is required: an entity with no position is not an entity.
    RemoveComponentCommand removeTransform{scene, registry, id, std::size_t{0}};
    CNA_STUDIO_EXPECT(!removeTransform.isValid());

    RemoveComponentCommand removePastEnd{scene, registry, id, std::size_t{99}};
    CNA_STUDIO_EXPECT(!removePastEnd.isValid());

    CNA_STUDIO_EXPECT_EQ(scene.findEntity(id)->getComponents().size(), std::size_t{1});
}

// --- what fails ----------------------------------------------------------------------------------

namespace
{
    /** @brief A document of five things that are done in order, and a plan of which calls fail. */
    struct Fragile
    {
        int done = 0;            ///< So many of them, from the first on.
        unsigned failures = 0;   ///< Bit n: the call number n fails.
        unsigned calls = 0;
        bool ordered = true;     ///< Nothing was done twice, undone twice or out of its turn.

        bool fails() { return calls < 32 && ((failures >> calls++) & 1U) != 0; }
    };

    class FragileCommand final : public StudioCommand
    {
    public:
        FragileCommand(Fragile& document, int place, bool throws) : document_(&document), place_(place), throws_(throws) {}

        void execute() override
        {
            if (document_->done != place_) { document_->ordered = false; }
            if (refuse("no room")) { return; }
            ++document_->done;
        }
        void undo() override
        {
            if (document_->done != place_ + 1) { document_->ordered = false; }
            if (refuse("still no room")) { return; }
            --document_->done;
        }
        [[nodiscard]] std::string getDescription() const override { return "Fragile"; }

    private:
        bool refuse(const char* why)
        {
            if (!document_->fails()) { return false; }
            if (throws_) { throw std::runtime_error{why}; }
            fail(why);
            return true;
        }

        Fragile* document_;
        int place_;
        bool throws_;
    };

    std::unique_ptr<StudioCommand> fiveThings(Fragile& document)
    {
        auto inner = std::make_unique<CompositeCommand>("inner");
        inner->add(std::make_unique<FragileCommand>(document, 2, false));
        inner->add(std::make_unique<FragileCommand>(document, 3, true));
        auto all = std::make_unique<CompositeCommand>("all");
        all->add(std::make_unique<FragileCommand>(document, 0, true));
        all->add(std::make_unique<FragileCommand>(document, 1, false));
        all->add(std::move(inner));
        all->add(std::make_unique<FragileCommand>(document, 4, false));
        return all;
    }
}

CNA_STUDIO_TEST(WhateverFailsTheHistoryKnowsWhatIsDone)
{
    // Every way in which the first thirteen calls can fail or not: doing, undoing, doing again, and
    // the calls that take back what one of those had begun.
    std::size_t wrong = 0, partly = 0;
    for (unsigned failures = 0; failures < (1U << 13U); ++failures)
    {
        Fragile document;
        document.failures = failures;
        CommandHistory history;
        const auto consistent = [&] {
            if (history.getCursor() == 0) { return document.done == 0; }
            const bool part = history.getCommandAt(0)->isPartlyDone();
            partly += part ? 1 : 0;
            // A part of a step is a step that is done, and no state in which the document was saved.
            return part ? document.done > 0 && document.done < 5 && history.isDirty() : document.done == 5;
        };
        const auto check = [&](bool went) {
            if (went != history.takeFailure().empty() || !consistent() || !document.ordered) { ++wrong; }
        };
        const bool done = history.execute(fiveThings(document));
        check(done);
        if (done) { history.markSaved(); }
        for (int round = 0; round < 3; ++round)
        {
            if (history.canUndo()) { check(history.undo()); }
            if (history.canRedo()) { check(history.redo()); }
        }
        // With room again everything can be taken back, and done again.
        document.failures = 0;
        while (history.canUndo()) { check(history.undo()); }
        if (document.done != 0) { ++wrong; }
        if (history.canRedo()) { check(history.redo()); if (document.done != 5) { ++wrong; } }
    }
    CNA_STUDIO_EXPECT_EQ(wrong, std::size_t{0});
    CNA_STUDIO_EXPECT(partly > 1000);
}

CNA_STUDIO_TEST(AStepThatCouldNotBeTakenBackSaysSo)
{
    Fragile document;
    document.failures = 0b1100;  // The third thing cannot be done, and the second not undone.
    CommandHistory history;
    CNA_STUDIO_EXPECT(!history.execute(fiveThings(document)));
    const std::string why = history.takeFailure();
    CNA_STUDIO_EXPECT(why.find("no room") == 0);
    CNA_STUDIO_EXPECT(why.find("could not be taken back: still no room") != std::string::npos);
    CNA_STUDIO_EXPECT_EQ(document.done, 2);
    CNA_STUDIO_EXPECT(history.isDirty());
    CNA_STUDIO_EXPECT(history.undo());
    CNA_STUDIO_EXPECT_EQ(document.done, 0);
    CNA_STUDIO_EXPECT(!history.isDirty());
}

CNA_STUDIO_TEST(AnEditAfterSavingIsNeverFoldedIntoWhatWasSaved)
{
    const ComponentRegistry registry = makeRegistry();
    SceneDocument scene;
    CommandHistory history;
    const Uuid id = scene.addEntity(makeEntity(registry, "Dragged"));
    const auto drag = [&](float x) {
        history.execute(std::make_unique<SetPropertyCommand>(scene, id, BuiltinComponentIds::kTransform, "position", PropertyValue{StudioVector3{x, 0.0f, 0.0f}}),
                        MergePolicy::MergeWithPrevious);
    };
    drag(1.0f);
    history.markSaved();  // Saved while the pointer is still held.
    drag(2.0f);
    CNA_STUDIO_EXPECT(history.isDirty());
    history.undo();
    CNA_STUDIO_EXPECT(!history.isDirty());
    CNA_STUDIO_EXPECT_EQ(scene.findEntity(id)->findComponent(BuiltinComponentIds::kTransform)->getProperty("position").get<StudioVector3>().x, 1.0f);
}
