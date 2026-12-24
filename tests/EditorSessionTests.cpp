// SPDX-License-Identifier: MS-PL
/**
 * @file EditorSessionTests.cpp
 * @brief The editor's work without its window: the scene view's cameras, picking, gizmos and undo.
 */
#include "TestHarness.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>

#include "CNA/Studio/Editor/SceneViewport.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/SceneTransform.hpp"
#include "CNA/Studio/Scene/Tilemap.hpp"

using namespace CNA::Studio;
using namespace CNA::Studio::Editor;
using CNA::Gameplay::project;
using CNA::Gameplay::toRender;

namespace
{
    constexpr StudioVector2 kSize{800.0f, 600.0f};

    bool near(float a, float b, float slack = 0.02f) { return std::fabs(a - b) <= slack; }
    bool near(const StudioVector3& a, const StudioVector3& b, float slack = 0.02f) { return near(a.x, b.x, slack) && near(a.y, b.y, slack) && near(a.z, b.z, slack); }

    struct Editing
    {
        explicit Editing(SceneCoordinates coordinates)
        {
            session.newScene("Test", coordinates);
            view.setSize(kSize);
            view.refresh();
        }

        Uuid add(const char* archetype, StudioVector3 at, const Uuid& parent = {})
        {
            const Uuid id = session.create(archetype, parent, at);
            view.refresh();
            return id;
        }

        [[nodiscard]] StudioVector3 position(const Uuid& id) const
        {
            return session.scene().findEntity(id)->findComponent(BuiltinComponentIds::kTransform)->getProperty("position").get<StudioVector3>();
        }
        [[nodiscard]] StudioVector3 size(const Uuid& id) const
        {
            return session.scene().findEntity(id)->findComponent(BuiltinComponentIds::kTransform)->getProperty("scale").get<StudioVector3>();
        }

        /** @brief Where a point of the scene, in its own coordinates, is seen. */
        [[nodiscard]] StudioVector2 pixel(const StudioVector3& at) const { return project(view.camera(), toRender(view.world(), at), kSize).value(); }

        void dragFrom(StudioVector2 from, StudioVector2 to, Modifiers modifiers = {})
        {
            view.press(PointerButton::Left, from, modifiers);
            for (int i = 1; i <= 4; ++i) { view.drag(from + (to - from) * (static_cast<float>(i) / 4.0f), modifiers); }
            view.release(PointerButton::Left, to, modifiers);
            view.refresh();
        }

        EditorSession session;
        SceneViewport view{session};
    };
}

CNA_STUDIO_TEST(TheViewOpensInTheDimensionOfTheScene)
{
    Editing solid{SceneCoordinates::YUp};
    CNA_STUDIO_EXPECT(solid.view.mode() == ViewMode::ThreeD);
    CNA_STUDIO_EXPECT(!solid.view.camera().orthographic);
    Editing flat{SceneCoordinates::YDown};
    CNA_STUDIO_EXPECT(flat.view.mode() == ViewMode::TwoD);
    CNA_STUDIO_EXPECT(flat.view.camera().orthographic);
    // Down in the scene is down on the screen.
    CNA_STUDIO_EXPECT(flat.pixel({0, 100, 0}).y > flat.pixel({0, 0, 0}).y);
    CNA_STUDIO_EXPECT(flat.pixel({100, 0, 0}).x > flat.pixel({0, 0, 0}).x);
}

CNA_STUDIO_TEST(AClickSelectsWhatIsSeenAndADragDoesNot)
{
    Editing edit{SceneCoordinates::YUp};
    const Uuid left = edit.add("mesh.box", {-2, 0, 0});
    const Uuid right = edit.add("mesh.box", {2, 0, 0});
    edit.view.setTool(Tool::Select);
    const auto click = [&](StudioVector2 at, Modifiers modifiers = {}) {
        edit.view.press(PointerButton::Left, at, modifiers);
        edit.view.release(PointerButton::Left, at, modifiers);
    };
    click(edit.pixel({-2, 0, 0}));
    CNA_STUDIO_EXPECT(edit.session.studio().getPrimarySelection() == left);
    click(edit.pixel({2, 0, 0}), {.control = true});
    CNA_STUDIO_EXPECT_EQ(edit.session.studio().getSelection().size(), std::size_t{2});
    edit.dragFrom({5, 5}, {60, 60});
    CNA_STUDIO_EXPECT_EQ(edit.session.studio().getSelection().size(), std::size_t{2});
    click({5, 5});
    CNA_STUDIO_EXPECT(edit.session.studio().getSelection().empty());
    CNA_STUDIO_EXPECT(edit.view.pick(edit.pixel({2, 0, 0})) == right);
}

CNA_STUDIO_TEST(ALightIsPickedByItsIcon)
{
    Editing edit{SceneCoordinates::YUp};
    const Uuid light = edit.add("light.point", {1, 3, 0});
    CNA_STUDIO_EXPECT(edit.view.pick(edit.pixel({1, 3, 0})) == light);
}

CNA_STUDIO_TEST(TheMoveGizmoFollowsThePointerAlongItsAxisInOneStep)
{
    for (const SceneCoordinates coordinates : {SceneCoordinates::YUp, SceneCoordinates::YDown})
    {
        Editing edit{coordinates};
        const bool flat = coordinates == SceneCoordinates::YDown;
        const float unit = flat ? 100.0f : 1.0f;
        const Uuid box = edit.add(flat ? "sprite" : "mesh.box", {0, 0, 0});
        if (!box.isValid()) { continue; }
        const std::size_t steps = edit.session.studio().getHistory().getCount();
        // The shaft of the X arrow: 50 of its 90 pixels from the centre.
        const StudioVector2 centre = edit.pixel({0, 0, 0});
        StudioVector2 way = edit.pixel({unit, 0, 0}) - centre;
        const StudioVector2 grip = centre + way * (50.0f / length(way));
        const StudioVector2 wanted = edit.pixel({2 * unit, 0, 0}) + (grip - centre);
        edit.dragFrom(grip, wanted);
        const StudioVector3 moved = edit.position(box);
        CNA_STUDIO_EXPECT(moved.x > unit && near(moved.y, 0.0f, 0.001f) && near(moved.z, 0.0f, 0.001f));
        // The gripped point stays under the pointer.
        if (flat) { CNA_STUDIO_EXPECT(near(moved.x, 2 * unit, 0.5f)); }
        CNA_STUDIO_EXPECT_EQ(edit.session.studio().getHistory().getCount(), steps + 1);
        CNA_STUDIO_EXPECT(edit.session.undo());
        CNA_STUDIO_EXPECT(near(edit.position(box), {0, 0, 0}, 1e-6f));
        CNA_STUDIO_EXPECT(edit.session.redo());
        CNA_STUDIO_EXPECT(near(edit.position(box), moved, 1e-6f));
    }
}

CNA_STUDIO_TEST(SnappingMovesInWholeStepsAndEscapeRestores)
{
    Editing edit{SceneCoordinates::YUp};
    const Uuid box = edit.add("mesh.box", {0, 0, 0});
    const std::size_t steps = edit.session.studio().getHistory().getCursor();
    const StudioVector2 centre = edit.pixel({0, 0, 0});
    const StudioVector2 way = edit.pixel({0, 1, 0}) - centre;
    const StudioVector2 grip = centre + way * (50.0f / length(way));
    edit.dragFrom(grip, grip + way * 1.7f, {.control = true});
    const float height = edit.position(box).y;
    CNA_STUDIO_EXPECT(height > 0.9f && near(std::round(height * 2.0f), height * 2.0f, 1e-4f));
    CNA_STUDIO_EXPECT(edit.session.undo());

    edit.view.press(PointerButton::Left, grip, {});
    edit.view.drag(grip + way, {});
    CNA_STUDIO_EXPECT(edit.position(box).y > 0.5f);
    CNA_STUDIO_EXPECT(edit.view.cancelDrag());
    CNA_STUDIO_EXPECT(near(edit.position(box), {0, 0, 0}, 1e-6f));
    CNA_STUDIO_EXPECT_EQ(edit.session.studio().getHistory().getCursor(), steps);
    // The rest of the gesture does nothing more.
    edit.view.drag(grip + way * 2.0f, {});
    edit.view.release(PointerButton::Left, grip + way * 2.0f, {});
    CNA_STUDIO_EXPECT(near(edit.position(box), {0, 0, 0}, 1e-6f));
}

CNA_STUDIO_TEST(AChildOfATurnedParentMovesAlongTheAxisThatIsDrawn)
{
    Editing edit{SceneCoordinates::YUp};
    const Uuid parent = edit.add("mesh.box", {0, 0, 0});
    edit.session.setProperty(parent, BuiltinComponentIds::kTransform, "rotation", PropertyValue{quaternionFromEulerDegrees({0, 90, 0})});
    edit.session.setProperty(parent, BuiltinComponentIds::kTransform, "scale", PropertyValue{StudioVector3{2, 2, 2}});
    const Uuid child = edit.add("mesh.box", {0, 1, 0}, parent);
    const StudioVector3 before = computeWorldTransform(edit.session.scene(), child)->position;
    const StudioVector2 centre = edit.pixel(before);
    const StudioVector2 way = edit.pixel(before + StudioVector3{1, 0, 0}) - centre;
    const StudioVector2 grip = centre + way * (50.0f / length(way));
    edit.dragFrom(grip, grip + way);
    const StudioVector3 after = computeWorldTransform(edit.session.scene(), child)->position;
    CNA_STUDIO_EXPECT(after.x > before.x + 0.5f);
    CNA_STUDIO_EXPECT(near(after.y, before.y) && near(after.z, before.z));
}

CNA_STUDIO_TEST(TurningAndScalingWorkWhicheverWayTheSceneIsUp)
{
    Editing flat{SceneCoordinates::YDown};
    const Uuid sprite = flat.add("sprite", {0, 0, 0});
    flat.view.setTool(Tool::Rotate);
    const StudioVector2 centre = flat.pixel({0, 0, 0});
    // A quarter turn clockwise on the screen, from the right of the ring to its bottom.
    flat.view.press(PointerButton::Left, centre + StudioVector2{90, 0}, {});
    for (const float angle : {0.4f, 0.8f, 1.2f, 1.5707963f}) { flat.view.drag(centre + StudioVector2{90.0f * std::cos(angle), 90.0f * std::sin(angle)}, {}); }
    flat.view.release(PointerButton::Left, centre + StudioVector2{0, 90}, {});
    // In a +Y down scene a positive angle turns clockwise.
    const auto rotation = flat.session.scene().findEntity(sprite)->findComponent(BuiltinComponentIds::kTransform)->getProperty("rotation").get<StudioQuaternion>();
    CNA_STUDIO_EXPECT(near(zRotationOf(rotation), 1.5707963f, 0.02f));

    Editing solid{SceneCoordinates::YUp};
    const Uuid box = solid.add("mesh.box", {0, 0, 0});
    solid.view.setTool(Tool::Scale);
    const StudioVector2 middle = solid.pixel({0, 0, 0});
    const StudioVector2 way = solid.pixel({0, 1, 0}) - middle;
    const StudioVector2 grip = middle + way * (60.0f / length(way));
    solid.dragFrom(grip, middle + (grip - middle) * 1.5f);
    CNA_STUDIO_EXPECT(near(solid.size(box).y, 1.5f, 0.1f));
    CNA_STUDIO_EXPECT(near(solid.size(box).x, 1.0f, 1e-6f) && near(solid.size(box).z, 1.0f, 1e-6f));
}

CNA_STUDIO_TEST(TheCameraLooksRoundZoomsAndFindsTheSelection)
{
    Editing edit{SceneCoordinates::YUp};
    const Uuid far = edit.add("mesh.box", {40, 5, -30});
    edit.view.focus();
    const StudioVector2 middle{400, 300};
    CNA_STUDIO_EXPECT(length(edit.pixel({40, 5, -30}) - middle) < 1.0f);
    CNA_STUDIO_EXPECT(edit.view.pick(middle) == far);

    // Looking round leaves the eye in its place; flying moves it.
    const StudioVector3 eye = edit.view.camera().position;
    edit.view.press(PointerButton::Right, middle, {});
    edit.view.drag(middle + StudioVector2{30, 10}, {});
    CNA_STUDIO_EXPECT(near(edit.view.camera().position, eye, 1e-3f));
    edit.view.fly(0.5f, {'W'}, false);
    CNA_STUDIO_EXPECT(!near(edit.view.camera().position, eye, 0.1f));
    edit.view.release(PointerButton::Right, middle, {});
    CNA_STUDIO_EXPECT(edit.session.studio().getPrimarySelection() == far);

    // Zooming a 2D view keeps what is under the pointer.
    Editing flat{SceneCoordinates::YDown};
    const StudioVector2 at = flat.pixel({120, -40, 0});
    flat.view.wheel(at, 3.0f);
    CNA_STUDIO_EXPECT(length(flat.pixel({120, -40, 0}) - at) < 0.1f);
    CNA_STUDIO_EXPECT(length(flat.pixel({220, -40, 0}) - at) > 100.0f);
}

CNA_STUDIO_TEST(SeveralEntitiesAreEditedAsOneStep)
{
    Editing edit{SceneCoordinates::YUp};
    const std::size_t before = edit.session.scene().getEntities().size();
    const Uuid parent = edit.add("mesh.box", {0, 0, 0});
    const Uuid child = edit.add("mesh.box", {0, 1, 0}, parent);
    const Uuid other = edit.add("mesh.box", {3, 0, 0});
    edit.session.studio().setSelection({parent, child, other});
    CNA_STUDIO_EXPECT_EQ(edit.session.selectedRoots().size(), std::size_t{2});
    edit.session.duplicateSelection();
    CNA_STUDIO_EXPECT_EQ(edit.session.scene().getEntities().size(), before + 6);
    CNA_STUDIO_EXPECT_EQ(edit.session.studio().getSelection().size(), std::size_t{2});
    edit.session.deleteSelection();
    CNA_STUDIO_EXPECT_EQ(edit.session.scene().getEntities().size(), before + 3);
    CNA_STUDIO_EXPECT(edit.session.studio().getSelection().empty());
    CNA_STUDIO_EXPECT(edit.session.undo());
    CNA_STUDIO_EXPECT(edit.session.undo());
    CNA_STUDIO_EXPECT_EQ(edit.session.scene().getEntities().size(), before + 3);
    CNA_STUDIO_EXPECT(!edit.session.reparent(parent, child));
    CNA_STUDIO_EXPECT(edit.session.reparent(other, parent));
    CNA_STUDIO_EXPECT(near(computeWorldTransform(edit.session.scene(), other)->position, {3, 0, 0}, 1e-4f));
}

namespace
{
    /** @brief A 2D view with an 8 by 6 map of 20 by 10 pixels a tile, ready to be painted on. */
    struct Painting : Editing
    {
        explicit Painting(SceneCoordinates coordinates) : Editing(coordinates), map(add("empty", {-60, coordinates == SceneCoordinates::YDown ? -20.0f : 20.0f, 0}))
        {
            (void)session.addComponent(map, BuiltinComponentIds::kTilemap);
            for (const auto& [name, value] : {std::pair{TilemapKeys::kColumns, 8}, std::pair{TilemapKeys::kRows, 6}, std::pair{TilemapKeys::kTileWidth, 20}, std::pair{TilemapKeys::kTileHeight, 10}})
            {
                session.setProperty(map, BuiltinComponentIds::kTilemap, name, PropertyValue{static_cast<std::int64_t>(value)});
            }
            session.select(map);
            view.setMode(ViewMode::TwoD);
            view.focus();
            view.refresh();
            view.setTool(Tool::Tiles);
            view.tile = 5;
        }

        [[nodiscard]] TilemapGrid grid() const { return readTilemapGrid(*session.scene().findEntity(map)->findComponent(BuiltinComponentIds::kTilemap), session.studio().getComponentRegistry().find(BuiltinComponentIds::kTilemap)); }
        [[nodiscard]] std::size_t painted(std::int64_t tile) const
        {
            std::size_t count = 0;
            const TilemapGrid now = grid();
            for (int y = 0; y < now.rows; ++y) { for (int x = 0; x < now.columns; ++x) { count += now.at(x, y) == tile ? 1 : 0; } }
            return count;
        }
        /** @brief The middle of a cell on the screen: rows go down, whichever way the scene's Y points. */
        [[nodiscard]] StudioVector2 cell(int x, int y) const
        {
            const StudioVector3 origin = position(map);
            const float down = session.scene().getCoordinates() == SceneCoordinates::YDown ? 1.0f : -1.0f;
            return pixel({origin.x + (static_cast<float>(x) + 0.5f) * 20.0f, origin.y + down * (static_cast<float>(y) + 0.5f) * 10.0f, 0.0f});
        }

        Uuid map;
    };
}

CNA_STUDIO_TEST(AStrokeOfTilesHasNoGapsAndIsOneStep)
{
    for (const SceneCoordinates way : {SceneCoordinates::YDown, SceneCoordinates::YUp})
    {
        Painting edit{way};
        CNA_STUDIO_EXPECT(edit.view.canPaint());
        // From end to end in one movement: faster than the pointer is asked for.
        edit.view.press(PointerButton::Left, edit.cell(0, 1), {});
        edit.view.drag(edit.cell(7, 1), {});
        edit.view.release(PointerButton::Left, edit.cell(7, 1), {});
        for (int x = 0; x < 8; ++x) { CNA_STUDIO_EXPECT_EQ(edit.grid().at(x, 1), std::int64_t{5}); }
        CNA_STUDIO_EXPECT_EQ(edit.painted(5), std::size_t{8});

        edit.view.tile = 2;
        edit.dragFrom(edit.cell(0, 3), edit.cell(3, 3));
        CNA_STUDIO_EXPECT_EQ(edit.painted(2), std::size_t{4});
        CNA_STUDIO_EXPECT(edit.session.undo());
        CNA_STUDIO_EXPECT_EQ(edit.painted(2), std::size_t{0});
        CNA_STUDIO_EXPECT_EQ(edit.painted(5), std::size_t{8});
        CNA_STUDIO_EXPECT(edit.session.undo());
        CNA_STUDIO_EXPECT_EQ(edit.painted(5), std::size_t{0});
        // Painting is no selecting and no moving.
        CNA_STUDIO_EXPECT(edit.session.studio().getPrimarySelection() == edit.map);
        CNA_STUDIO_EXPECT(near(edit.position(edit.map).x, -60.0f));
    }
}

CNA_STUDIO_TEST(TilesAreFilledErasedAndTaken)
{
    Painting edit{SceneCoordinates::YDown};
    // Up and to the left, and beyond the edge: only what the map has is filled, in one step.
    edit.dragFrom(edit.cell(2, 2), edit.cell(-3, -3), {.shift = true});
    CNA_STUDIO_EXPECT_EQ(edit.painted(5), std::size_t{9});
    edit.dragFrom(edit.cell(1, 1), edit.cell(1, 1), {.control = true});
    CNA_STUDIO_EXPECT_EQ(edit.grid().at(1, 1), kEmptyTile);
    CNA_STUDIO_EXPECT_EQ(edit.painted(5), std::size_t{8});

    edit.view.tile = 1;
    edit.dragFrom(edit.cell(1, 1), edit.cell(1, 1), {.alt = true});
    CNA_STUDIO_EXPECT_EQ(edit.view.tile, std::int64_t{1});  // Nothing there to take.
    edit.dragFrom(edit.cell(0, 0), edit.cell(0, 0), {.alt = true});
    CNA_STUDIO_EXPECT_EQ(edit.view.tile, std::int64_t{5});
    CNA_STUDIO_EXPECT_EQ(edit.painted(5), std::size_t{8});

    CNA_STUDIO_EXPECT(edit.session.undo());
    CNA_STUDIO_EXPECT(edit.session.undo());
    CNA_STUDIO_EXPECT_EQ(edit.painted(5), std::size_t{0});
}

CNA_STUDIO_TEST(EscapeTakesAnUnfinishedStrokeBack)
{
    Painting edit{SceneCoordinates::YDown};
    edit.dragFrom(edit.cell(0, 0), edit.cell(2, 0));
    edit.view.press(PointerButton::Left, edit.cell(0, 4), {});
    edit.view.drag(edit.cell(5, 4), {});
    CNA_STUDIO_EXPECT_EQ(edit.painted(5), std::size_t{9});
    edit.view.cancelDrag();
    CNA_STUDIO_EXPECT_EQ(edit.painted(5), std::size_t{3});
}

CNA_STUDIO_TEST(AMapThatIsTurnedAndScaledIsPaintedWhereItIsSeen)
{
    Painting edit{SceneCoordinates::YDown};
    edit.session.setProperty(edit.map, BuiltinComponentIds::kTransform, "scale", PropertyValue{StudioVector3{2, 3, 1}});
    edit.view.refresh();
    const StudioVector3 origin = edit.position(edit.map);
    const StudioVector2 at = edit.pixel({origin.x + 2.5f * 20.0f * 2.0f, origin.y + 4.5f * 10.0f * 3.0f, 0.0f});
    edit.dragFrom(at, at);
    CNA_STUDIO_EXPECT_EQ(edit.painted(5), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(edit.grid().at(2, 4), std::int64_t{5});
}

CNA_STUDIO_TEST(AnotherSizeOfAMapKeepsEveryTileInItsPlace)
{
    Painting edit{SceneCoordinates::YDown};
    edit.dragFrom(edit.cell(6, 2), edit.cell(6, 2));
    const auto columns = [&](int count, bool interaction) { edit.session.setProperty(edit.map, BuiltinComponentIds::kTilemap, TilemapKeys::kColumns, PropertyValue{static_cast<std::int64_t>(count)}, interaction); };
    columns(12, false);
    CNA_STUDIO_EXPECT_EQ(edit.grid().at(6, 2), std::int64_t{5});
    CNA_STUDIO_EXPECT_EQ(edit.painted(5), std::size_t{1});
    // A number that is dragged past a smaller one and back loses nothing on the way.
    columns(9, false);
    for (const int count : {5, 3, 10}) { columns(count, true); }
    edit.session.endInteraction();
    CNA_STUDIO_EXPECT_EQ(edit.grid().columns, 10);
    CNA_STUDIO_EXPECT_EQ(edit.grid().at(6, 2), std::int64_t{5});
    CNA_STUDIO_EXPECT(edit.session.undo());
    CNA_STUDIO_EXPECT_EQ(edit.grid().columns, 12);
    CNA_STUDIO_EXPECT_EQ(edit.grid().at(6, 2), std::int64_t{5});
}

CNA_STUDIO_TEST(TilesArePaintedOnlyWhereThereIsAMapToPaintOn)
{
    Painting edit{SceneCoordinates::YDown};
    edit.view.setMode(ViewMode::ThreeD);
    CNA_STUDIO_EXPECT(!edit.view.canPaint());
    edit.view.setMode(ViewMode::TwoD);
    CNA_STUDIO_EXPECT(edit.view.canPaint());
    edit.session.select(edit.add("sprite", {0, 0, 0}));
    CNA_STUDIO_EXPECT(!edit.view.canPaint());
}

CNA_STUDIO_TEST(GroupedEntitiesStayWhereTheyAreAndComeOutAgain)
{
    Editing edit{SceneCoordinates::YUp};
    const Uuid rig = edit.add("empty", {10, 0, 0});
    const float half = std::sqrt(0.5f);
    edit.session.setProperty(rig, BuiltinComponentIds::kTransform, "rotation", PropertyValue{StudioQuaternion{0, half, 0, half}});
    edit.session.setProperty(rig, BuiltinComponentIds::kTransform, "scale", PropertyValue{StudioVector3{2, 2, 2}});
    const Uuid a = edit.add("mesh.box", {1, 0, 0}, rig), b = edit.add("mesh.box", {0, 0, 3}, rig);
    const auto place = [&](const Uuid& id) { return computeWorldTransform(edit.session.scene(), id)->position; };
    const StudioVector3 atA = place(a), atB = place(b);
    const std::size_t before = edit.session.scene().getEntities().size();

    CNA_STUDIO_EXPECT(!edit.session.canUngroup() || edit.session.studio().getPrimarySelection() == rig);
    edit.session.studio().setSelection({a, b});
    const Uuid group = edit.session.groupSelection();
    CNA_STUDIO_EXPECT(edit.session.studio().getPrimarySelection() == group);
    CNA_STUDIO_EXPECT(edit.session.scene().findEntity(group)->getParentId() == rig);
    CNA_STUDIO_EXPECT(edit.session.scene().findEntity(a)->getParentId() == group);
    CNA_STUDIO_EXPECT(near(place(group), (atA + atB) * 0.5f, 1e-3f));
    CNA_STUDIO_EXPECT(near(place(a), atA, 1e-3f) && near(place(b), atB, 1e-3f));

    CNA_STUDIO_EXPECT(edit.session.ungroupSelection());
    CNA_STUDIO_EXPECT(edit.session.scene().findEntity(group) == nullptr);
    CNA_STUDIO_EXPECT(edit.session.scene().findEntity(b)->getParentId() == rig);
    CNA_STUDIO_EXPECT(near(place(a), atA, 1e-3f) && near(place(b), atB, 1e-3f));
    CNA_STUDIO_EXPECT_EQ(edit.session.studio().getSelection().size(), std::size_t{2});

    // Each is one step.
    CNA_STUDIO_EXPECT(edit.session.undo());
    CNA_STUDIO_EXPECT(edit.session.scene().findEntity(a)->getParentId() == group);
    CNA_STUDIO_EXPECT(edit.session.undo());
    CNA_STUDIO_EXPECT_EQ(edit.session.scene().getEntities().size(), before);
    CNA_STUDIO_EXPECT(near(place(a), atA, 1e-3f) && near(place(b), atB, 1e-3f));

    // What is more than a group loses its children and stays.
    const Uuid part = edit.add("mesh.box", {0, 1, 0}, a);
    edit.session.select(a);
    CNA_STUDIO_EXPECT(edit.session.ungroupSelection());
    CNA_STUDIO_EXPECT(edit.session.scene().findEntity(a) != nullptr);
    CNA_STUDIO_EXPECT(edit.session.scene().findEntity(part)->getParentId() == rig);
}

CNA_STUDIO_TEST(TheStandardViewsShowTheSidesTheyAreNamedAfter)
{
    Editing edit{SceneCoordinates::YUp};
    const Uuid box = edit.add("mesh.box", {0, 0, 0});
    const StudioVector2 middle{400, 300};
    for (const bool parallel : {false, true})
    {
        edit.session.select(box);
        edit.view.focus();
        edit.view.setParallel(parallel);
        CNA_STUDIO_EXPECT(edit.view.camera().orthographic == parallel);
        // For each side: what lies to the right and what lies above.
        for (const auto& [side, right, up] : {std::tuple{StandardView::Front, StudioVector3{1, 0, 0}, StudioVector3{0, 1, 0}}, std::tuple{StandardView::Back, StudioVector3{-1, 0, 0}, StudioVector3{0, 1, 0}},
                                              std::tuple{StandardView::Left, StudioVector3{0, 0, 1}, StudioVector3{0, 1, 0}}, std::tuple{StandardView::Right, StudioVector3{0, 0, -1}, StudioVector3{0, 1, 0}},
                                              std::tuple{StandardView::Top, StudioVector3{1, 0, 0}, StudioVector3{0, 0, -1}}, std::tuple{StandardView::Bottom, StudioVector3{1, 0, 0}, StudioVector3{0, 0, 1}}})
        {
            edit.view.lookFrom(side);
            const StudioVector2 toRight = edit.pixel(right) - middle, toTop = edit.pixel(up) - middle;
            CNA_STUDIO_EXPECT(toRight.x > 50.0f && near(toRight.y, 0.0f, 0.1f));
            CNA_STUDIO_EXPECT(toTop.y < -50.0f && near(toTop.x, 0.0f, 0.1f));
            CNA_STUDIO_EXPECT(edit.view.pick(middle) == box);
        }
    }
    // Without perspective, as large behind as in front; and the gizmo moves by what the pointer does.
    edit.view.lookFrom(StandardView::Front);
    CNA_STUDIO_EXPECT(near((edit.pixel({1, 0, -5}) - edit.pixel({0, 0, -5})).x, (edit.pixel({1, 0, 5}) - edit.pixel({0, 0, 5})).x, 0.01f));
    edit.view.setTool(Tool::Move);
    edit.view.refresh();
    const StudioVector2 unit = edit.pixel({1, 0, 0}) - middle;
    const StudioVector2 grip = middle + StudioVector2{60, 0};
    edit.dragFrom(grip, grip + unit);
    CNA_STUDIO_EXPECT(near(edit.position(box), {1, 0, 0}, 0.05f));
}

CNA_STUDIO_TEST(TheHistoryIsWalkedInBothDirections)
{
    Editing edit{SceneCoordinates::YUp};
    const std::size_t before = edit.session.scene().getEntities().size();
    for (int i = 0; i < 4; ++i) { (void)edit.add("mesh.box", {static_cast<float>(i), 0, 0}); }
    edit.session.goToStep(1);
    CNA_STUDIO_EXPECT_EQ(edit.session.scene().getEntities().size(), before + 1);
    edit.session.goToStep(3);
    CNA_STUDIO_EXPECT_EQ(edit.session.scene().getEntities().size(), before + 3);
    edit.session.goToStep(0);
    CNA_STUDIO_EXPECT_EQ(edit.session.scene().getEntities().size(), before);
    edit.session.goToStep(99);  // As far as there is any.
    CNA_STUDIO_EXPECT_EQ(edit.session.scene().getEntities().size(), before + 4);
}

CNA_STUDIO_TEST(SeveralEntitiesTakeOnlyThePartOfAValueThatWasChanged)
{
    Editing edit{SceneCoordinates::YUp};
    const Uuid a = edit.add("mesh.box", {0, 1, 0}), b = edit.add("mesh.box", {2, 5, 0}), light = edit.add("light.point", {9, 9, 9});
    const auto steps = [&] { return edit.session.studio().getHistory().getCursor(); };
    edit.session.studio().setSelection({b, light, a});
    const Uuid first = edit.session.studio().getPrimarySelection();
    CNA_STUDIO_EXPECT(edit.session.selectedWith(BuiltinComponentIds::kTransform).front() == first);
    CNA_STUDIO_EXPECT_EQ(edit.session.selectedWith(BuiltinComponentIds::kMeshRenderer).size(), std::size_t{2});

    // As the field does while it is dragged: only X is another one, several times, in one step.
    const std::size_t before = steps();
    StudioVector3 at = edit.position(first);
    for (const float x : {3.0f, 4.0f, 7.0f})
    {
        at.x = x;
        edit.session.setPropertyOfSelected(BuiltinComponentIds::kTransform, "position", PropertyValue{at}, true);
    }
    edit.session.endInteraction();
    CNA_STUDIO_EXPECT(near(edit.position(a), {7, 1, 0}) && near(edit.position(b), {7, 5, 0}) && near(edit.position(light), {7, 9, 9}));
    CNA_STUDIO_EXPECT_EQ(steps(), before + 1);
    CNA_STUDIO_EXPECT(edit.session.undo());
    CNA_STUDIO_EXPECT(near(edit.position(a), {0, 1, 0}) && near(edit.position(b), {2, 5, 0}));

    // Back to the default is the whole value, for all.
    edit.session.setPropertyOfSelected(BuiltinComponentIds::kTransform, "position", PropertyValue{StudioVector3{}}, false, true);
    CNA_STUDIO_EXPECT(near(edit.position(b), {0, 0, 0}) && near(edit.position(light), {0, 0, 0}));

    // One angle.
    edit.session.setProperty(b, BuiltinComponentIds::kTransform, "rotation", PropertyValue{quaternionFromEulerDegrees({0, 30, 0})});
    edit.session.studio().setSelection({b, a});
    const auto turn = [&](const Uuid& id) { return eulerDegreesOf(edit.session.scene().findEntity(id)->findComponent(BuiltinComponentIds::kTransform)->getProperty("rotation").get<StudioQuaternion>()); };
    const StudioVector3 shown = turn(edit.session.studio().getPrimarySelection());
    edit.session.setPropertyOfSelected(BuiltinComponentIds::kTransform, "rotation", PropertyValue{quaternionFromEulerDegrees({20, shown.y, 0})});
    CNA_STUDIO_EXPECT(near(turn(a), {20, 0, 0}, 0.05f) && near(turn(b), {20, 30, 0}, 0.05f));

    CNA_STUDIO_EXPECT(edit.session.addComponentToSelected(BuiltinComponentIds::kTags));
    CNA_STUDIO_EXPECT_EQ(edit.session.selectedWith(BuiltinComponentIds::kTags).size(), std::size_t{2});
    CNA_STUDIO_EXPECT(edit.session.undo());
    CNA_STUDIO_EXPECT(edit.session.selectedWith(BuiltinComponentIds::kTags).empty());
    CNA_STUDIO_EXPECT(edit.session.removeComponentFromSelected(BuiltinComponentIds::kMeshRenderer));
    CNA_STUDIO_EXPECT(edit.session.selectedWith(BuiltinComponentIds::kMeshRenderer).empty());
    edit.session.setSelectedEnabled(false);
    CNA_STUDIO_EXPECT(!edit.session.scene().findEntity(a)->isEnabled() && !edit.session.scene().findEntity(b)->isEnabled());
}

CNA_STUDIO_TEST(LayersAreChangedAndTheirEntitiesFound)
{
    Editing edit{SceneCoordinates::YUp};
    const std::size_t all = edit.session.scene().getEntities().size() + 2;
    const Uuid a = edit.add("mesh.box", {0, 0, 0});
    (void)edit.add("mesh.box", {1, 0, 0});
    CNA_STUDIO_EXPECT_EQ(edit.session.entitiesOnLayer("Default").size(), all);
    CNA_STUDIO_EXPECT(!edit.session.setLayers({}));
    CNA_STUDIO_EXPECT(edit.session.setLayers({"Default", "Front"}));
    CNA_STUDIO_EXPECT(edit.session.setLayers({"Default", "Front"}, Project::LayerPairs{{"Front", "Default"}}));
    CNA_STUDIO_EXPECT(!edit.session.setLayers({"Default", "Front"}));  // Nothing said about pairs, so they stay.
    {
        Project again;
        CNA_STUDIO_EXPECT(again.loadFromJson(edit.session.studio().getProject().toJson()).succeeded);
        CNA_STUDIO_EXPECT(again.getSeparateLayers() == (Project::LayerPairs{{"Front", "Default"}}));
    }
    edit.session.undo();
    CNA_STUDIO_EXPECT(edit.session.studio().getProject().getSeparateLayers().empty());
    CNA_STUDIO_EXPECT(edit.session.addComponent(a, BuiltinComponentIds::kLayer));
    edit.session.setProperty(a, BuiltinComponentIds::kLayer, "layer", PropertyValue{PropertyValue::EnumValue{"Front"}});
    CNA_STUDIO_EXPECT_EQ(edit.session.entitiesOnLayer("Front").size(), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(edit.session.entitiesOnLayer("Default").size(), all - 1);
    const auto options = [&] { return edit.session.studio().getComponentRegistry().find(BuiltinComponentIds::kLayer)->findProperty("layer")->enumOptions.size(); };
    CNA_STUDIO_EXPECT_EQ(options(), std::size_t{2});
    for (int i = 0; i < 3; ++i) { CNA_STUDIO_EXPECT(edit.session.undo()); }
    CNA_STUDIO_EXPECT_EQ(options(), std::size_t{1});
}

CNA_STUDIO_TEST(TheViewShowsEdgesNormalsAndBoxesOfTheMeshes)
{
    Editing edit{SceneCoordinates::YUp};
    (void)edit.add("mesh.box", {2, 0, 0});
    edit.session.select({});
    edit.view.refresh();
    const std::size_t plain = edit.view.guides().size();
    edit.view.edges = SceneViewport::Edges::Over;
    // Twelve edges and six diagonals; every face has corners of its own, so each edge is there twice.
    CNA_STUDIO_EXPECT_EQ(edit.view.guides().size(), plain + 30);
    edit.view.edges = SceneViewport::Edges::None;
    edit.view.showNormals = true;
    CNA_STUDIO_EXPECT_EQ(edit.view.guides().size(), plain + 24);
    edit.view.showNormals = false;
    edit.view.showBoxes = true;
    CNA_STUDIO_EXPECT_EQ(edit.view.guides().size(), plain + 12);
}

CNA_STUDIO_TEST(TheGizmoOfSeveralStandsInTheMiddleWhenAsked)
{
    Editing edit{SceneCoordinates::YUp};
    const Uuid a = edit.add("mesh.box", {-2, 0, 0}), b = edit.add("mesh.box", {2, 0, 0});
    edit.session.studio().setSelection({a, b});
    edit.view.gizmoInMiddle = true;
    edit.view.setTool(Tool::Rotate);
    edit.view.lookFrom(StandardView::Top);
    edit.view.refresh();
    // Half round the middle, on the ring round Y: the two change places.
    const StudioVector2 middle = edit.pixel({0, 0, 0});
    const auto on = [&](float degrees) { const float r = degrees * 3.14159265f / 180.0f; return middle + StudioVector2{std::cos(r), std::sin(r)} * 90.0f; };
    edit.view.press(PointerButton::Left, on(45), {});
    for (int i = 1; i <= 9; ++i) { edit.view.drag(on(45 + 20.0f * static_cast<float>(i)), {}); }
    edit.view.release(PointerButton::Left, on(225), {});
    CNA_STUDIO_EXPECT(near(edit.position(a), {2, 0, 0}, 0.1f) && near(edit.position(b), {-2, 0, 0}, 0.1f));
}

CNA_STUDIO_TEST(MovingGoesAlongTheEntitysOwnAxesWhenAsked)
{
    Editing edit{SceneCoordinates::YUp};
    const Uuid box = edit.add("mesh.box", {0, 0, 0});
    // A quarter turn round Y takes X to -Z.
    edit.session.setProperty(box, BuiltinComponentIds::kTransform, "rotation", PropertyValue{StudioQuaternion{0.0f, 0.70710678f, 0.0f, 0.70710678f}});
    edit.view.setTool(Tool::Move);
    edit.view.lookFrom(StandardView::Top);
    edit.view.refresh();
    const auto pull = [&](const StudioVector3& way) {
        const StudioVector2 middle = edit.pixel({0, 0, 0}), there = edit.pixel(way);
        const StudioVector2 step = (there - middle) * (1.0f / std::hypot(there.x - middle.x, there.y - middle.y));
        edit.view.press(PointerButton::Left, middle + step * 60.0f, {});
        edit.view.drag(middle + step * 120.0f, {});
        edit.view.release(PointerButton::Left, middle + step * 120.0f, {});
        const StudioVector3 at = edit.position(box);
        (void)edit.session.undo();
        edit.view.refresh();
        return at;
    };
    const StudioVector3 along = pull({1, 0, 0});
    CNA_STUDIO_EXPECT(along.x > 0.1f && std::fabs(along.z) < 0.01f);
    edit.view.ownAxes = true;
    // The blue handle of its own Z lies along the world's X now, and what is moved goes the same way.
    const StudioVector3 own = pull({1, 0, 0});
    CNA_STUDIO_EXPECT(own.x > 0.1f && std::fabs(own.z) < 0.01f);
    // Turned by an eighth, no handle is there any more.
    edit.session.setProperty(box, BuiltinComponentIds::kTransform, "rotation", PropertyValue{StudioQuaternion{0.0f, 0.38268343f, 0.0f, 0.92387953f}});
    edit.view.refresh();
    const StudioVector3 slanted = pull({1, 0, -1});
    CNA_STUDIO_EXPECT(slanted.x > 0.1f && near(slanted, {slanted.x, 0.0f, -slanted.x}, 0.01f));
}

CNA_STUDIO_TEST(TheCameraIsMovedInTheWayTheUserIsUsedTo)
{
    Editing edit{SceneCoordinates::YUp};
    const auto look = [&](StudioNavigationStyle style, bool invert, PointerButton button, Modifiers modifiers) {
        StudioPreferences preferences = edit.session.preferences();
        preferences.navigation = style;
        preferences.invertZoom = invert;
        (void)edit.session.setPreferences(preferences);
        const StudioVector3 before = edit.view.camera().position;
        const StudioMatrix turned = edit.view.camera().view;
        edit.view.press(button, {300, 200}, modifiers);
        edit.view.drag({300, 240}, modifiers);
        edit.view.release(button, {300, 240}, modifiers);
        const StudioMatrix now = edit.view.camera().view;
        const bool turns = std::fabs(now.m22 - turned.m22) > 1e-4f || std::fabs(now.m23 - turned.m23) > 1e-4f;
        const bool moves = !near(edit.view.camera().position, before, 1e-4f);
        const StudioVector3 gone = subtract(edit.view.camera().position, before);
        const float deep = gone.x * turned.m13 + gone.y * turned.m23 + gone.z * turned.m33;
        return turns ? "turns" : !moves ? "stays" : std::fabs(deep) > 0.9f * length(gone) ? "nears" : "slides";
    };
    using Style = StudioNavigationStyle;
    const Modifiers none, shift{true, false, false}, control{false, true, false}, alt{false, false, true};
    CNA_STUDIO_EXPECT_EQ(std::string{look(Style::Studio, false, PointerButton::Middle, none)}, "slides");
    CNA_STUDIO_EXPECT_EQ(std::string{look(Style::Studio, false, PointerButton::Left, alt)}, "turns");
    CNA_STUDIO_EXPECT_EQ(std::string{look(Style::Blender, false, PointerButton::Middle, none)}, "turns");
    CNA_STUDIO_EXPECT_EQ(std::string{look(Style::Blender, false, PointerButton::Middle, shift)}, "slides");
    CNA_STUDIO_EXPECT_EQ(std::string{look(Style::Blender, false, PointerButton::Middle, control)}, "nears");
    CNA_STUDIO_EXPECT_EQ(std::string{look(Style::Maya, false, PointerButton::Right, alt)}, "nears");
    CNA_STUDIO_EXPECT_EQ(std::string{look(Style::Maya, false, PointerButton::Middle, alt)}, "slides");
    CNA_STUDIO_EXPECT_EQ(std::string{look(Style::Maya, false, PointerButton::Left, alt)}, "turns");

    const auto reach = [&] { return length(edit.view.camera().position); };
    const float before = reach();
    edit.view.wheel({300, 200}, 1.0f);
    const float nearer = reach();
    StudioPreferences preferences = edit.session.preferences();
    preferences.invertZoom = true;
    (void)edit.session.setPreferences(preferences);
    edit.view.wheel({300, 200}, 1.0f);
    CNA_STUDIO_EXPECT(nearer < before && reach() > nearer);
    (void)edit.session.setPreferences({});
}

CNA_STUDIO_TEST(ASceneMadeInTheEditorIsTheSameAfterReopening)
{
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "cna-studio-editor-session";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const std::string path = (root / "Made.cnascene").string();

    Editing edit{SceneCoordinates::YUp};
    CNA_STUDIO_EXPECT(!edit.session.save());
    const Uuid box = edit.add("mesh.box", {1, 2, 3});
    CNA_STUDIO_EXPECT(edit.session.rename(box, "Player"));
    CNA_STUDIO_EXPECT(edit.session.isModified());
    const std::string before = edit.session.scene().getName();
    std::ofstream{root / "file"} << "not a directory";
    CNA_STUDIO_EXPECT(!edit.session.save((root / "file" / "Elsewhere.cnascene").string()));
    CNA_STUDIO_EXPECT(edit.session.isModified());
    CNA_STUDIO_EXPECT_EQ(edit.session.scene().getName(), before);
    CNA_STUDIO_EXPECT(edit.session.save(path));
    CNA_STUDIO_EXPECT(!edit.session.isModified());
    CNA_STUDIO_EXPECT_EQ(edit.session.scene().getName(), std::string{"Made"});

    EditorSession again;
    CNA_STUDIO_EXPECT(again.openScene(path));
    const StudioEntity* found = again.scene().findEntity(box);
    CNA_STUDIO_EXPECT(found != nullptr && found->getName() == "Player");
    CNA_STUDIO_EXPECT(again.scene().getCoordinates() == SceneCoordinates::YUp);
    CNA_STUDIO_EXPECT(!again.openScene((root / "Missing.cnascene").string()));
    std::filesystem::remove_all(root);
}

CNA_STUDIO_TEST(ALockedEntityIsLeftAloneUntilItIsUnlocked)
{
    Editing edit{SceneCoordinates::YUp};
    const Uuid box = edit.add("mesh.box", {0, 0, 0});
    edit.session.select(box);
    edit.session.setSelectedLocked(true);
    CNA_STUDIO_EXPECT(edit.session.selectedRoots().empty());
    edit.session.deleteSelection();
    CNA_STUDIO_EXPECT(edit.session.scene().findEntity(box) != nullptr);
    CNA_STUDIO_EXPECT(edit.session.undo());
    CNA_STUDIO_EXPECT_EQ(edit.session.selectedRoots().size(), std::size_t{1});
    CNA_STUDIO_EXPECT(edit.session.redo());
    edit.session.setSelectedLocked(false);
    edit.session.deleteSelection();
    CNA_STUDIO_EXPECT(edit.session.scene().findEntity(box) == nullptr);
}

CNA_STUDIO_TEST(AViewShowsSpriteAnimationsAndLeavesTheSceneAlone)
{
    Editing edit{SceneCoordinates::YDown};
    const Uuid sprite = edit.add("sprite", {0, 0, 0});
    CNA_STUDIO_EXPECT(edit.session.addComponent(sprite, "CNA.SpriteAnimation"));
    PropertyValue::ListValue frames;
    for (const std::int64_t frame : {0, 1, 2}) { frames.items.emplace_back(frame); }
    edit.session.setProperty(sprite, "CNA.SpriteAnimation", "frames", PropertyValue{frames});
    edit.session.setProperty(sprite, "CNA.SpriteAnimation", "framesPerSecond", PropertyValue{10.0f});
    edit.view.refresh();
    const std::uint64_t before = edit.session.revision();
    CNA_STUDIO_EXPECT(!edit.view.animate(0.15f));
    edit.view.setAnimated(true);
    edit.view.refresh();
    CNA_STUDIO_EXPECT(edit.view.animate(0.15f));
    std::size_t frame = 0;
    edit.view.world().each<CNA::Gameplay::SpriteAnimation>([&](const CNA::Gameplay::SpriteAnimation& animation) { frame = animation.position(); });
    CNA_STUDIO_EXPECT_EQ(frame, std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(edit.session.revision(), before);
}

CNA_STUDIO_TEST(ACharacterComesWithACapsuleInOneStep)
{
    for (const SceneCoordinates coordinates : {SceneCoordinates::YUp, SceneCoordinates::YDown})
    {
        const bool flat = coordinates == SceneCoordinates::YDown;
        Editing edit{coordinates};
        const Uuid figure = edit.add("mesh.box", {0, 0, 0});
        const auto part = [&](const char* type) { return edit.session.scene().findEntity(figure)->findComponent(type); };
        const auto step = [&] { return part(BuiltinComponentIds::kCharacter)->getPropertyOrDefault("stepHeight", edit.session.studio().getComponentRegistry().find(BuiltinComponentIds::kCharacter)).get<float>(); };
        CNA_STUDIO_EXPECT(edit.session.addComponent(figure, BuiltinComponentIds::kCharacter));
        CNA_STUDIO_EXPECT(part(BuiltinComponentIds::kCapsuleCollider) != nullptr && step() == (flat ? 12.0f : 0.4f));
        edit.session.undo();
        CNA_STUDIO_EXPECT(part(BuiltinComponentIds::kCapsuleCollider) == nullptr && part(BuiltinComponentIds::kCharacter) == nullptr);
        // What has a shape keeps it.
        CNA_STUDIO_EXPECT(edit.session.addComponent(figure, BuiltinComponentIds::kSphereCollider) && edit.session.addComponent(figure, BuiltinComponentIds::kCharacter));
        CNA_STUDIO_EXPECT(part(BuiltinComponentIds::kCapsuleCollider) == nullptr);
    }
}

CNA_STUDIO_TEST(AVehicleComesWithABodyAndItsWheelsAreAsLargeAsTheyLook)
{
    for (const SceneCoordinates coordinates : {SceneCoordinates::YUp, SceneCoordinates::YDown})
    {
        const bool flat = coordinates == SceneCoordinates::YDown;
        Editing edit{coordinates};
        edit.session.extentOf = [&](const Uuid& entity) { return edit.view.extentOf(entity); };
        const auto value = [&](const Uuid& id, const char* type, const char* property) {
            const StudioComponent* found = edit.session.scene().findEntity(id)->findComponent(type);
            return found != nullptr ? found->getPropertyOrDefault(property, edit.session.studio().getComponentRegistry().find(type)).get<float>() : -1.0f;
        };
        const Uuid cart = edit.add("mesh.box", {0, 0, 0}), front = edit.add("mesh.cylinder", {1, 0, -2}), back = edit.add("mesh.cylinder", {1, 0, 2});
        for (const Uuid& wheel : {front, back}) { CNA_STUDIO_EXPECT(edit.session.reparent(wheel, cart)); }
        edit.view.refresh();
        CNA_STUDIO_EXPECT(edit.session.addComponent(cart, BuiltinComponentIds::kVehicle));
        CNA_STUDIO_EXPECT(edit.session.scene().findEntity(cart)->findComponent(BuiltinComponentIds::kBoxCollider) != nullptr);
        CNA_STUDIO_EXPECT(near(value(cart, BuiltinComponentIds::kRigidBody, "mass"), 1000.0f, 0.1f) && near(value(cart, BuiltinComponentIds::kVehicle, "topSpeed"), flat ? 1200.0f : 30.0f, 0.1f));
        edit.session.undo();
        CNA_STUDIO_EXPECT(edit.session.scene().findEntity(cart)->findComponent(BuiltinComponentIds::kRigidBody) == nullptr);
        edit.session.redo();
        for (const Uuid& wheel : {front, back})
        {
            CNA_STUDIO_EXPECT(edit.session.addComponent(wheel, BuiltinComponentIds::kWheel));
            CNA_STUDIO_EXPECT(near(value(wheel, BuiltinComponentIds::kWheel, "radius"), 0.5f, 0.01f) && near(value(wheel, BuiltinComponentIds::kWheel, "width"), 1.0f, 0.01f));
        }
        CNA_STUDIO_EXPECT(near(value(front, BuiltinComponentIds::kWheel, "steer"), flat ? 0.0f : 30.0f, 0.01f) && near(value(back, BuiltinComponentIds::kWheel, "steer"), 0.0f, 0.01f));
        // It is drawn where it is selected.
        edit.session.select(back);
        edit.view.refresh();
        const std::size_t with = edit.view.guides().size();
        CNA_STUDIO_EXPECT(edit.session.removeComponent(back, BuiltinComponentIds::kWheel));
        edit.view.refresh();
        CNA_STUDIO_EXPECT(edit.view.guides().size() < with);
    }
}

CNA_STUDIO_TEST(ACollidersSizeIsThatOfWhatIsSeen)
{
    Editing edit{SceneCoordinates::YUp};
    edit.session.extentOf = [&](const Uuid& entity) { return edit.view.extentOf(entity); };
    const auto value = [&](const Uuid& id, const char* type, const char* property) {
        return edit.session.scene().findEntity(id)->findComponent(type)->getPropertyOrDefault(property, edit.session.studio().getComponentRegistry().find(type));
    };
    const Uuid box = edit.add("mesh.box", {2, 3, 0});
    edit.session.setProperty(box, BuiltinComponentIds::kTransform, "scale", PropertyValue{StudioVector3{4, 1, 1}});
    edit.view.refresh();
    // A body without a shape would fall through everything, so it gets one, in the same step of the history.
    CNA_STUDIO_EXPECT(edit.session.addComponent(box, BuiltinComponentIds::kRigidBody));
    CNA_STUDIO_EXPECT(near(value(box, BuiltinComponentIds::kBoxCollider, "size").get<StudioVector3>(), {1, 1, 1}, 1e-4f));
    edit.view.refresh();
    const std::size_t with = edit.view.guides().size();
    edit.session.undo();
    edit.view.refresh();
    CNA_STUDIO_EXPECT(edit.session.scene().findEntity(box)->findComponent(BuiltinComponentIds::kBoxCollider) == nullptr);
    CNA_STUDIO_EXPECT(edit.session.scene().findEntity(box)->findComponent(BuiltinComponentIds::kRigidBody) == nullptr);
    CNA_STUDIO_EXPECT_EQ(edit.view.guides().size() + 12, with);  // The edges of the collider.

    const Uuid ball = edit.add("mesh.sphere", {0, 0, 0});
    CNA_STUDIO_EXPECT(edit.session.addComponent(ball, BuiltinComponentIds::kRigidBody));
    CNA_STUDIO_EXPECT(near(value(ball, BuiltinComponentIds::kSphereCollider, "radius").get<float>(), 0.5f, 0.01f));

    const Uuid floor = edit.add("mesh.plane", {0, 0, 0});  // It has one from the beginning.
    CNA_STUDIO_EXPECT(edit.session.removeComponent(floor, BuiltinComponentIds::kBoxCollider));
    CNA_STUDIO_EXPECT(edit.session.addComponent(floor, BuiltinComponentIds::kBoxCollider));
    CNA_STUDIO_EXPECT(near(value(floor, BuiltinComponentIds::kBoxCollider, "size").get<StudioVector3>(), {1, 0.1f, 1}, 1e-4f));
    CNA_STUDIO_EXPECT(near(value(floor, BuiltinComponentIds::kBoxCollider, "center").get<StudioVector3>(), {0, -0.05f, 0}, 1e-4f));
}

CNA_STUDIO_TEST(ElementsOfTheInterfaceAreMovedAndResizedOnTheWindow)
{
    for (const SceneCoordinates coordinates : {SceneCoordinates::YUp, SceneCoordinates::YDown})
    {
        Editing edit{coordinates};
        const float up = coordinates == SceneCoordinates::YUp ? -1.0f : 1.0f, unit = kSize.y / 720.0f;
        const auto place = [&](float x, float y) { return StudioVector2{kSize.x * 0.5f + x * unit, kSize.y * 0.5f + y * unit}; };  // From the middle, down.
        const auto extent = [&](const Uuid& id) { return edit.session.scene().findEntity(id)->findComponent(BuiltinComponentIds::kUiElement)->getProperty("size").get<StudioVector2>(); };
        const Uuid panel = edit.add("ui.panel", {500, 500, 0});
        CNA_STUDIO_EXPECT(edit.position(panel) == StudioVector3{});  // On the middle of the window, wherever the view looks.
        CNA_STUDIO_EXPECT(edit.view.pick(place(15, 3)) == panel);

        edit.view.setTool(Tool::Move);
        const std::size_t steps = edit.session.studio().getHistory().getCount();
        edit.dragFrom(place(20, 20), place(50, 60));
        CNA_STUDIO_EXPECT(edit.position(panel) == (StudioVector3{30.0f, 40.0f * up, 0.0f}));
        // The edge that is dragged follows, the others stay.
        edit.dragFrom(place(230, 40), place(290, 40));
        CNA_STUDIO_EXPECT(extent(panel) == (StudioVector2{460.0f, 300.0f}) && edit.position(panel) == (StudioVector3{60.0f, 40.0f * up, 0.0f}));
        CNA_STUDIO_EXPECT_EQ(edit.session.studio().getHistory().getCount(), steps + 2);
        (void)edit.session.undo();
        CNA_STUDIO_EXPECT(extent(panel) == (StudioVector2{400.0f, 300.0f}) && edit.position(panel) == (StudioVector3{30.0f, 40.0f * up, 0.0f}));
        edit.view.refresh();
        edit.view.press(PointerButton::Left, place(50, 60), {});
        edit.view.drag(place(150, 160), {});
        CNA_STUDIO_EXPECT(edit.view.cancelDrag() && edit.position(panel) == (StudioVector3{30.0f, 40.0f * up, 0.0f}));

        // What is made while a menu is selected goes into it; what is made beside a button does not go into the button.
        const Uuid menu = edit.add("ui.menu", {});
        CNA_STUDIO_EXPECT(edit.session.scene().findEntity(menu)->getParentId() == panel);
        const Uuid one = edit.add("ui.button", {}), two = edit.add("ui.button", {});
        CNA_STUDIO_EXPECT(edit.session.scene().findEntity(one)->getParentId() == menu && edit.session.scene().findEntity(two)->getParentId() == menu);
        // There the layout says where they are, and a drag leaves them alone.
        const StudioVector3 before = edit.position(two);
        edit.dragFrom(place(30, 40 + 30), place(80, 90));
        CNA_STUDIO_EXPECT(edit.position(two) == before);
    }
}

CNA_STUDIO_TEST(APartOfTheInterfaceBringsItsBoxAlong)
{
    Editing edit{SceneCoordinates::YUp};
    const Uuid id = edit.add("empty", {});
    CNA_STUDIO_EXPECT(edit.session.addComponentToSelected(BuiltinComponentIds::kUiSlider));
    CNA_STUDIO_EXPECT(edit.session.scene().findEntity(id)->findComponent(BuiltinComponentIds::kUiElement) != nullptr);
    (void)edit.session.undo();
    CNA_STUDIO_EXPECT(edit.session.scene().findEntity(id)->findComponent(BuiltinComponentIds::kUiElement) == nullptr);
}
