// SPDX-License-Identifier: MS-PL
/**
 * @file EditorSessionTests.cpp
 * @brief The editor's work without its window: the scene view's cameras, picking, gizmos and undo.
 */
#include "TestHarness.hpp"

#include <cmath>
#include <filesystem>

#include "CNA/Studio/Editor/SceneViewport.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/SceneTransform.hpp"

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
    CNA_STUDIO_EXPECT(edit.session.save(path));
    CNA_STUDIO_EXPECT(!edit.session.isModified());

    EditorSession again;
    CNA_STUDIO_EXPECT(again.openScene(path));
    const StudioEntity* found = again.scene().findEntity(box);
    CNA_STUDIO_EXPECT(found != nullptr && found->getName() == "Player");
    CNA_STUDIO_EXPECT(again.scene().getCoordinates() == SceneCoordinates::YUp);
    CNA_STUDIO_EXPECT(!again.openScene((root / "Missing.cnascene").string()));
    std::filesystem::remove_all(root);
}
