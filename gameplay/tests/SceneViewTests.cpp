// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/PrimitiveMesh.hpp"
#include "CNA/Gameplay/SceneView.hpp"
#include "CNA/Studio/Core/MeshData.hpp"

using namespace CNA::Gameplay;
using CNA::Studio::SceneCoordinates;
using Entity = CNA::Gameplay::Entity;

namespace
{
    constexpr Vector2 kSurface{800.0f, 600.0f};
    constexpr float kAspect = 800.0f / 600.0f;

    std::shared_ptr<const ComponentTypes> types() { return std::make_shared<ComponentTypes>(); }

    bool near(float a, float b, float tolerance = 0.01f) { return std::fabs(a - b) <= tolerance; }
    bool near(const Vector3& a, const Vector3& b, float tolerance = 0.001f)
    {
        return near(a.x, b.x, tolerance) && near(a.y, b.y, tolerance) && near(a.z, b.z, tolerance);
    }

    Camera& addCamera(World& world, ProjectionKind kind, Vector3 position)
    {
        Entity& entity = world.createEntity("Camera");
        entity.transform().position = position;
        Camera& camera = entity.add<Camera>();
        camera.projection = kind;
        return camera;
    }

    /** @brief An L: no axis can be mirrored or swapped without it showing. Stored like an import, +Y down. */
    CNA::Studio::MeshData asymmetricImport()
    {
        CNA::Studio::MeshPart part;
        const auto triangle = [&](Vector3 a, Vector3 b, Vector3 c) {
            for (const Vector3& p : {a, b, c})
            {
                part.indices.push_back(static_cast<std::uint32_t>(part.vertices.size()));
                part.vertices.push_back({p, {0, 0, 1}, {}});
            }
        };
        // Upright at x 0..1, y 0..3 (up), foot at x 1..2, y 0..1 (up). Up is -Y in the file.
        triangle({0, 0, 0}, {1, 0, 0}, {1, -3, 0});
        triangle({0, 0, 0}, {1, -3, 0}, {0, -3, 0});
        triangle({1, 0, 0}, {2, 0, 0}, {2, -1, 0});
        triangle({1, 0, 0}, {2, -1, 0}, {1, -1, 0});
        CNA::Studio::MeshData mesh;
        mesh.parts.push_back(part);
        return mesh;
    }

    bool clockwiseFromOutside(const CNA::Studio::MeshPart& part)
    {
        for (std::size_t i = 0; i + 2 < part.indices.size(); i += 3)
        {
            const auto& a = part.vertices[part.indices[i]];
            const auto& b = part.vertices[part.indices[i + 1]];
            const auto& c = part.vertices[part.indices[i + 2]];
            const Vector3 face = cross(b.position - a.position, c.position - a.position);
            if (length(face) > 1e-6f && dot(face, a.normal) >= 0.0f) { return false; }
        }
        return true;
    }
}

CNA_STUDIO_TEST(PrimitivesAreClockwiseAndOneUnitLarge)
{
    for (const PrimitiveShape shape : {PrimitiveShape::Box, PrimitiveShape::Sphere, PrimitiveShape::Cylinder, PrimitiveShape::Plane})
    {
        const CNA::Studio::MeshData& mesh = primitiveMesh(shape);
        CNA_STUDIO_EXPECT(!mesh.isEmpty());
        for (const auto& part : mesh.parts) { CNA_STUDIO_EXPECT(clockwiseFromOutside(part)); }
        CNA_STUDIO_EXPECT(near(mesh.boundsMin.x, -0.5f) && near(mesh.boundsMax.x, 0.5f));
        CNA_STUDIO_EXPECT(near(mesh.boundsMin.z, -0.5f) && near(mesh.boundsMax.z, 0.5f));
    }
}

CNA_STUDIO_TEST(AYUpCameraLooksAlongMinusZWithYUpAndXRight)
{
    World world{types()};
    addCamera(world, ProjectionKind::Perspective, {0, 0, 10});
    const ViewCamera view = gameView(world, kAspect);
    const auto centre = project(view, {0, 0, 0}, kSurface);
    const auto right = project(view, {1, 0, 0}, kSurface);
    const auto up = project(view, {0, 1, 0}, kSurface);
    CNA_STUDIO_EXPECT(centre && near(centre->x, 400) && near(centre->y, 300));
    CNA_STUDIO_EXPECT(right && right->x > 400 && near(right->y, 300));
    CNA_STUDIO_EXPECT(up && up->y < 300 && near(up->x, 400));
    CNA_STUDIO_EXPECT(!project(view, {0, 0, 11}, kSurface));
}

CNA_STUDIO_TEST(AYUpCameraRolls)
{
    World world{types()};
    Camera& camera = addCamera(world, ProjectionKind::Perspective, {0, 0, 10});
    camera.entity().transform().rotation = axisAngle({0, 0, 1}, kPi / 2.0f);
    const auto up = project(gameView(world, kAspect), {0, 1, 0}, kSurface);
    CNA_STUDIO_EXPECT(up && up->x > 400 && near(up->y, 300));  // The camera leans left, the world right.
}

CNA_STUDIO_TEST(AYDownOrthographicViewKeepsStudioOnesPixels)
{
    // Studio 1.0: screen = (world - centre) * zoom + surface / 2, zoom = height / orthographicSize.
    World world{types(), SceneCoordinates::YDown};
    addCamera(world, ProjectionKind::Orthographic, {100, 50, 0}).orthographicSize = 300.0f;
    const ViewCamera view = gameView(world, kAspect);
    const auto at = project(view, toRender(world, Vector3{130, 90, -7}), kSurface);
    CNA_STUDIO_EXPECT(at && near(at->x, 460) && near(at->y, 380));
}

CNA_STUDIO_TEST(AYDownPerspectiveCameraLooksAlongPlusZWithMinusYUp)
{
    World world{types(), SceneCoordinates::YDown};
    addCamera(world, ProjectionKind::Perspective, {0, 0, -10});
    const ViewCamera view = gameView(world, kAspect);
    const auto above = project(view, toRender(world, Vector3{0, -1, 0}), kSurface);
    CNA_STUDIO_EXPECT(above && above->y < 300 && near(above->x, 400));
}

CNA_STUDIO_TEST(ChildTransformsSurviveTheMirror)
{
    World world{types(), SceneCoordinates::YDown};
    Entity& parent = world.createEntity("Parent");
    parent.transform().position = {5, 7, -2};
    parent.transform().rotation = normalizeRotation({0.2f, 0.5f, -0.3f, 0.8f});
    parent.transform().scale = {2, 2, 2};
    Entity& child = world.createEntity("Child", &parent);
    child.transform().position = {1, 2, 3};
    child.transform().rotation = normalizeRotation({-0.4f, 0.1f, 0.6f, 0.7f});
    child.transform().scale = {1, 3, 0.5f};
    // W' = M W M, checked on a point that is on no axis.
    const Vector3 point{0.3f, -0.7f, 1.1f};
    const Vector3 direct = toRender(world, CNA::Studio::transformPosition(CNA::Studio::toWorldMatrix(child.transform().world()), point));
    const Vector3 mirrored = CNA::Studio::transformPosition(renderMatrix(child), toRender(world, point));
    CNA_STUDIO_EXPECT(near(direct, mirrored));
}

CNA_STUDIO_TEST(PointerRaysAndProjectionAreInverse)
{
    World world{types()};
    Camera& camera = addCamera(world, ProjectionKind::Perspective, {3, 4, 10});
    camera.entity().transform().rotation = combine(axisAngle({1, 0, 0}, -0.3f), axisAngle({0, 1, 0}, 0.4f));
    for (const ProjectionKind kind : {ProjectionKind::Perspective, ProjectionKind::Orthographic})
    {
        camera.projection = kind;
        camera.orthographicSize = 12.0f;
        const ViewCamera view = gameView(world, kAspect);
        const Vector2 pointer{123.0f, 456.0f};
        const Ray ray = pointerRay(view, pointer, kSurface);
        const auto back = project(view, ray.origin + ray.direction * 5.0f, kSurface);
        CNA_STUDIO_EXPECT(back && near(back->x, pointer.x, 0.1f) && near(back->y, pointer.y, 0.1f));
    }
}

CNA_STUDIO_TEST(PickingFindsTheNearestMeshAndMissesTheGaps)
{
    World world{types()};
    addCamera(world, ProjectionKind::Perspective, {0, 0, 10});
    Entity& back = world.createEntity("Back");
    back.transform().position = {0, 0, -3};
    back.add<MeshRenderer>();
    Entity& front = world.createEntity("Front");
    front.add<MeshRenderer>().shape = PrimitiveShape::Sphere;
    const ViewCamera view = gameView(world, kAspect);
    const auto at = [&](Vector2 pointer) { return pick(world, view, pointerRay(view, pointer, kSurface), {}, {}); };
    const auto hits = at({400, 300});
    CNA_STUDIO_EXPECT_EQ(hits.size(), std::size_t{2});
    CNA_STUDIO_EXPECT(!hits.empty() && hits[0].entity == &front && near(hits[0].distance, 9.4f, 0.11f));
    CNA_STUDIO_EXPECT(at({10, 10}).empty());
    front.setEnabled(false);
    CNA_STUDIO_EXPECT(at({400, 300}).size() == 1 && at({400, 300})[0].entity == &back);
}

CNA_STUDIO_TEST(ImportedModelsStandUprightInBothKindsOfScene)
{
    const CNA::Studio::MeshData mesh = asymmetricImport();
    const CNA::Studio::MeshProvider meshes = [&](const Uuid&) { return &mesh; };
    for (const SceneCoordinates coordinates : {SceneCoordinates::YUp, SceneCoordinates::YDown})
    {
        const bool up = coordinates == SceneCoordinates::YUp;
        World world{types(), coordinates};
        addCamera(world, ProjectionKind::Perspective, {1, up ? 1.5f : -1.5f, up ? 10.0f : -10.0f});
        Entity& entity = world.createEntity("L");
        entity.add<ModelRenderer>().model.id = Uuid::generate();
        const ViewCamera view = gameView(world, kAspect);
        const auto hitAt = [&](Vector3 render) {
            const auto pixel = project(view, render, kSurface);
            return pixel && !pick(world, view, pointerRay(view, *pixel, kSurface), meshes, {}).empty();
        };
        CNA_STUDIO_EXPECT(hitAt({0.5f, 2.5f, 0}));   // The upright.
        CNA_STUDIO_EXPECT(hitAt({1.5f, 0.5f, 0}));   // The foot.
        CNA_STUDIO_EXPECT(!hitAt({1.5f, 2.5f, 0}));  // The notch.
        CNA_STUDIO_EXPECT(!hitAt({0.5f, -0.5f, 0}));
    }
}

CNA_STUDIO_TEST(SpritesDrawFromBackToFrontAndPickFromTheTop)
{
    World world{types(), SceneCoordinates::YDown};
    addCamera(world, ProjectionKind::Orthographic, {0, 0, 0});
    const Uuid image = Uuid::generate();
    const TextureSizeProvider sizes = [&](const Uuid& id) { return id == image ? Vector2{32, 16} : Vector2{}; };
    const auto sprite = [&](const char* name, float depth, int order) -> Entity& {
        Entity& entity = world.createEntity(name);
        entity.setSortOrder(order);
        SpriteRenderer& renderer = entity.add<SpriteRenderer>();
        renderer.texture.id = image;
        renderer.layerDepth = depth;
        return entity;
    };
    Entity& top = sprite("Top", 0.1f, 0);
    sprite("Bottom", 0.9f, 5);
    sprite("Middle", 0.1f, -1);
    const auto quads = spriteQuads(world, sizes);
    CNA_STUDIO_EXPECT_EQ(quads.size(), std::size_t{3});
    CNA_STUDIO_EXPECT_EQ(quads[0].entity->name(), std::string{"Bottom"});
    CNA_STUDIO_EXPECT_EQ(quads[2].entity->name(), std::string{"Top"});
    // From its origin a sprite reaches right and down, which is -Y in render space.
    CNA_STUDIO_EXPECT(near(quads[2].corners[0], {0, 0, 0}) && near(quads[2].corners[2], {32, -16, 0}));
    const ViewCamera view = gameView(world, kAspect);
    const auto hits = pick(world, view, pointerRay(view, {410, 305}, kSurface), {}, sizes);
    CNA_STUDIO_EXPECT(hits.size() == 3 && hits[0].entity == &top);
    CNA_STUDIO_EXPECT(pick(world, view, pointerRay(view, {390, 305}, kSurface), {}, sizes).empty());
}

CNA_STUDIO_TEST(LightsPointTheWayTheirSceneSays)
{
    World up{types()};
    Entity& sun = up.createEntity("Sun");
    sun.add<Light>().intensity = 2.0f;
    sun.transform().rotation = axisAngle({1, 0, 0}, -kPi / 2.0f);
    const auto lights = collectLights(up);
    CNA_STUDIO_EXPECT(lights.size() == 1 && near(lights[0].direction, {0, -1, 0}) && near(lights[0].color, {2, 2, 2}));

    World down{types(), SceneCoordinates::YDown};
    down.createEntity("Sun").add<Light>();
    CNA_STUDIO_EXPECT(near(collectLights(down)[0].direction, {0, 0, 1}));
}

CNA_STUDIO_TEST(TheGameIsSeenByThePrimaryCameraThatIsOn)
{
    World world{types()};
    const ViewCamera without = gameView(world, kAspect);
    CNA_STUDIO_EXPECT(without.position.z > 0.0f);

    Camera& other = addCamera(world, ProjectionKind::Perspective, {5.0f, 0.0f, 0.0f});
    other.isPrimary = false;
    CNA_STUDIO_EXPECT(near(gameView(world, kAspect).position, {5.0f, 0.0f, 0.0f}));

    // One that is carried by something is where it is carried to.
    Entity& carrier = world.createEntity("Carrier");
    carrier.transform().position = {0.0f, 2.0f, 0.0f};
    Camera& main = addCamera(world, ProjectionKind::Perspective, {0.0f, 1.0f, 7.0f});
    main.clearColor = {1, 2, 3, 255};
    main.entity().setParent(&carrier, false);
    CNA_STUDIO_EXPECT(near(gameView(world, kAspect).position, {0.0f, 3.0f, 7.0f}));
    CNA_STUDIO_EXPECT(gameView(world, kAspect).clearColor == main.clearColor);

    main.entity().setEnabled(false);
    CNA_STUDIO_EXPECT(near(gameView(world, kAspect).position, {5.0f, 0.0f, 0.0f}));
}
