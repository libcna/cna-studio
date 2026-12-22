// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/SceneInstance.hpp"
#include "CNA/Gameplay/SceneView.hpp"
#include "CNA/Studio/Core/Json.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/SceneCoordinates.hpp"

using namespace CNA::Gameplay;
using CNA::Studio::ConvertSceneCoordinatesCommand;
using CNA::Studio::SceneCoordinates;
using CNA::Studio::SceneDocument;
using Entity = CNA::Gameplay::Entity;

namespace
{
    // Nothing here is symmetric: a turned parent, an uneven scale, things that hang on the camera and
    // on the lamp, and a camera that rolls, which a +Y down camera ignores.
    constexpr const char* kScene = R"({"formatVersion": 1, "name": "Old", "sceneId": "11111111-1111-4111-8111-111111111100", "entities": [
      {"id": "11111111-1111-4111-8111-111111111101", "name": "Body", "components": {
        "CNA.Transform": {"position": [1, -2, 6], "rotation": [0.1825742, 0.3651484, 0.5477226, 0.7302967], "scale": [1, 2, 1]},
        "CNA.MeshRenderer": {"shape": "Box"}}},
      {"id": "11111111-1111-4111-8111-111111111102", "name": "Hand", "parent": "11111111-1111-4111-8111-111111111101", "components": {
        "CNA.Transform": {"position": [0.5, 1.5, -0.25], "rotation": [0.5, 0.5, 0.5, 0.5], "scale": [1, 1, 1]},
        "Game.Swing": {"axis": [0, 1, 0]}}},
      {"id": "11111111-1111-4111-8111-111111111103", "name": "Camera", "components": {
        "CNA.Transform": {"position": [0.5, -3, -4], "rotation": [-0.2, 0.1, 0.3, 0.9273618], "scale": [1, 1, 1]},
        "CNA.Camera": {"projection": "@KIND@", "fieldOfView": 50, "nearPlane": 0.1, "farPlane": 100, "orthographicSize": 20, "isPrimary": true}}},
      {"id": "11111111-1111-4111-8111-111111111104", "name": "Torch", "parent": "11111111-1111-4111-8111-111111111103", "components": {
        "CNA.Transform": {"position": [0.3, 0.2, 1], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]},
        "CNA.Light": {"kind": "Spot"}}},
      {"id": "11111111-1111-4111-8111-111111111105", "name": "Sun", "components": {
        "CNA.Transform": {"position": [0, 0, 0], "rotation": [0.4, 0.2, 0, 0.8944272], "scale": [1, 1, 1]},
        "CNA.Light": {"kind": "Directional"}}}]})";

    SceneDocument oldScene(const std::string& kind)
    {
        std::string text = kScene;
        text.replace(text.find("@KIND@"), 6, kind);
        CNA::Studio::ComponentRegistry registry;
        CNA::Studio::registerBuiltinComponents(registry);
        SceneDocument document;
        const CNA::Studio::JsonParseResult parsed = CNA::Studio::Json::parse(text);
        CNA_STUDIO_EXPECT(parsed.succeeded && document.loadFromJson(parsed.value, registry).succeeded);
        return document;
    }

    struct Seen
    {
        std::vector<Vector2> points;  ///< On screen: the corners of a unit cube in every entity.
        std::vector<ViewLight> lights;
    };

    Seen look(const SceneDocument& document)
    {
        World world{std::make_shared<ComponentTypes>(), document.getCoordinates()};
        (void)instantiateScene(world, document);
        const ViewCamera camera = gameView(world, 1.5f);
        Seen seen;
        for (const char* name : {"Body", "Hand", "Torch"})
        {
            const Entity* entity = world.find(name);
            CNA_STUDIO_EXPECT(entity != nullptr);
            const bool light = std::string{name} == "Torch";
            for (const Vector3& corner : {Vector3{0, 0, 0}, Vector3{1, 0, 0}, Vector3{0, 1, 0}, Vector3{0, 0, 1}})
            {
                // A light is turned to its new forward, so only where it stands has to be the same.
                const Vector3 point = CNA::Studio::transformPosition(renderMatrix(*entity), light ? Vector3{} : corner);
                seen.points.push_back(project(camera, point, {900, 600}).value_or(Vector2{-1, -1}));
            }
        }
        seen.lights = collectLights(world);
        return seen;
    }

    bool same(const Seen& a, const Seen& b)
    {
        if (a.points.size() != b.points.size() || a.lights.size() != b.lights.size()) { return false; }
        for (std::size_t i = 0; i < a.points.size(); ++i)
        {
            if (std::fabs(a.points[i].x - b.points[i].x) > 0.05f || std::fabs(a.points[i].y - b.points[i].y) > 0.05f) { return false; }
        }
        for (std::size_t i = 0; i < a.lights.size(); ++i)
        {
            if (length(a.lights[i].direction - b.lights[i].direction) > 0.001f || length(a.lights[i].position - b.lights[i].position) > 0.001f) { return false; }
        }
        return true;
    }
}

CNA_STUDIO_TEST(ConvertingASceneToYUpShowsTheSamePicture)
{
    for (const char* kind : {"Perspective", "Orthographic"})
    {
        SceneDocument document = oldScene(kind);
        const std::string before = CNA::Studio::Json::write(document.toJson());
        const Seen old = look(document);

        ConvertSceneCoordinatesCommand command{document};
        command.execute();
        CNA_STUDIO_EXPECT(document.getCoordinates() == SceneCoordinates::YUp);
        CNA_STUDIO_EXPECT(same(old, look(document)));
        // The game's own vector was not guessed at, and the user hears of it.
        CNA_STUDIO_EXPECT(command.getWarnings().size() == 1 && command.getWarnings().front().find("Game.Swing") != std::string::npos);

        command.undo();
        CNA_STUDIO_EXPECT(CNA::Studio::Json::write(document.toJson()) == before);
        command.execute();
        CNA_STUDIO_EXPECT(same(old, look(document)));
    }
}

CNA_STUDIO_TEST(ConvertingAYUpSceneChangesNothing)
{
    SceneDocument document = oldScene("Perspective");
    ConvertSceneCoordinatesCommand first{document};
    first.execute();
    const std::string converted = CNA::Studio::Json::write(document.toJson());
    ConvertSceneCoordinatesCommand second{document};
    second.execute();
    CNA_STUDIO_EXPECT(CNA::Studio::Json::write(document.toJson()) == converted);
}
