// SPDX-License-Identifier: MS-PL
#include "AnimatedModel.hpp"
#include "CNA/Gameplay/Components.hpp"
#include "CNA/Gameplay/World.hpp"
#include "CNA/Studio/Assets/ModelImport.hpp"
#include "CNA/Studio/Core/ModelPose.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <filesystem>

using namespace CNA::Gameplay;
namespace fs = std::filesystem;

namespace
{
    bool near(const Vector3& a, const Vector3& b, float by = 1e-4f) { return length(a - b) <= by; }

    CNA::Studio::MeshData load(float scale = 1.0f)
    {
        const fs::path path = fs::temp_directory_path() / ("cna-animated-" + Uuid::generate().toString() + ".gltf");
        AnimatedModel::write(path);
        CNA::Studio::ModelImportSettings settings;
        settings.scaleFactor = scale;
        CNA::Studio::ModelImportResult result = CNA::Studio::loadModel(path.string(), settings);
        fs::remove(path);
        CNA_STUDIO_EXPECT(result.succeeded && result.warnings.empty());
        return std::move(result.mesh);
    }

    /** @brief Where the vertex bound at @p at is, as the renderer places it, in the file's frame. */
    Vector3 bent(const CNA::Studio::MeshData& model, const std::vector<Matrix>& places, const Vector3& at)
    {
        const CNA::Studio::MeshPart& part = model.parts.front();
        const std::vector<Matrix> palette = skinPalette(model.skins.front(), places);
        for (std::size_t i = 0; i < part.bound.size(); ++i)
        {
            if (!near(part.bound[i].position, at)) { continue; }
            Vector3 sum;
            for (std::size_t k = 0; k < 4; ++k) { sum += CNA::Studio::transformPosition(palette[part.influences[i].joints[k]], at) * part.influences[i].weights[k]; }
            return sum;
        }
        return {999, 999, 999};
    }
}

CNA_STUDIO_TEST(AModelBringsItsSkeletonAndAnimations)
{
    const CNA::Studio::MeshData model = load(2.0f);
    CNA_STUDIO_EXPECT_EQ(model.parts.size(), std::size_t{2});
    CNA_STUDIO_EXPECT(model.nodes.size() == 4 && model.skins.size() == 1 && model.clips.size() == 4 && model.clips[0].name == "Bend" && model.clips[0].duration == 1.0f);
    for (std::size_t i = 0; i < model.nodes.size(); ++i) { CNA_STUDIO_EXPECT(model.nodes[i].parent < static_cast<int>(i)); }
    // At rest it is where the skeleton has it, whatever the mesh's node says: 2 high, twice as large, +Y down.
    CNA_STUDIO_EXPECT(near(model.boundsMin, {-0.4f, -4.0f, -0.4f}) && near(model.boundsMax, {0.4f, 0.0f, 0.4f}));
    const CNA::Studio::MeshPart& column = model.parts.front();
    CNA_STUDIO_EXPECT(column.bound.size() == column.vertices.size() && column.influences.size() == column.vertices.size() && model.parts[1].skin < 0);
    // It has no normals of its own. Those that are made for it look outwards in both frames.
    for (std::size_t i = 0; i < column.bound.size(); ++i)
    {
        const Vector3 normal = column.bound[i].normal, at = column.bound[i].position;
        const Vector3 out = normal.y > 0.5f ? Vector3{0, 1, 0} : normal.y < -0.5f ? Vector3{0, -1, 0} : normalize(Vector3{at.x * std::fabs(normal.x), 0, at.z * std::fabs(normal.z)});
        CNA_STUDIO_EXPECT(near(normal, out, 1e-3f) && (std::fabs(normal.y) < 0.5f || at.y == (normal.y > 0 ? 2.0f : 0.0f)));
        CNA_STUDIO_EXPECT(near(column.vertices[i].normal, {normal.x, -normal.y, normal.z}, 1e-3f));
    }
}

CNA_STUDIO_TEST(APoseIsBetweenItsKeys)
{
    const CNA::Studio::MeshData model = load();
    const auto at = [&](const char* clip, float seconds) { CNA::Studio::ModelPose pose{model}; pose.apply(*findClip(model, clip), seconds); return pose.places(model); };
    CNA_STUDIO_EXPECT(near(bent(model, at("Bend", 0.0f), {0.2f, 2, 0.2f}), {0.2f, 2, 0.2f}));
    CNA_STUDIO_EXPECT(near(bent(model, at("Bend", 1.0f), {0.2f, 2, 0.2f}), {-1, 1.2f, 0.2f}));
    // Half the time is half the angle, and the middle ring is half with each joint.
    const float s = std::sqrt(0.5f);
    CNA_STUDIO_EXPECT(near(bent(model, at("Bend", 0.5f), {0.2f, 2, 0.2f}), {0.2f * s - s, 1 + s + 0.2f * s, 0.2f}));
    CNA_STUDIO_EXPECT(near(bent(model, at("Bend", 1.0f), {0.2f, 1, 0.2f}), {0.1f, 1.1f, 0.2f}));
    CNA_STUDIO_EXPECT(near(bent(model, at("Bend", 1.0f), {0.2f, 0, 0.2f}), {0.2f, 0, 0.2f}));
    CNA_STUDIO_EXPECT(near(bent(model, at("Slide", 0.5f), {0.2f, 2, 0.2f}), {1.7f, 2, 0.2f}) && near(bent(model, at("Jump", 0.9f), {0.2f, 2, 0.2f}), {0.2f, 2, 0.2f}));
    CNA_STUDIO_EXPECT(near(bent(model, at("Jump", 5.0f), {0.2f, 2, 0.2f}), {3.2f, 2, 0.2f}));

    CNA::Studio::ModelTrack curve;
    curve.between = CNA::Studio::ModelTrack::Between::Cubic;
    curve.times = {0, 2};
    curve.values = {0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0, 0};
    CNA::Studio::ModelClip clip;
    clip.tracks.push_back(curve);
    CNA::Studio::ModelPose pose{model};
    pose.apply(clip, 1.0f);
    // 0.5 * 4 for the way, and an eighth of the step times the slope of 1 at its beginning.
    const std::vector<Matrix> places = pose.places(model);
    CNA_STUDIO_EXPECT(std::ranges::any_of(places, [](const Matrix& place) { return std::fabs(place.m41 - 2.25f) < 1e-4f; }));
}

CNA_STUDIO_TEST(ModelAnimationPlaysGoesOverAndHoldsThings)
{
    for (const auto coordinates : {CNA::Studio::SceneCoordinates::YUp, CNA::Studio::SceneCoordinates::YDown})
    {
        const CNA::Studio::MeshData model = load(2.0f);
        World world{std::make_shared<ComponentTypes>(), coordinates};
        std::vector<std::string> said;
        world.setLogSink([&](LogLevel, const std::string& text) { said.push_back(text); });
        world.setModelProvider([&](const Uuid&) { return &model; });
        const float up = world.isYUp() ? 1.0f : -1.0f;
        Entity& column = world.createEntity("Column");
        column.transform().position = {10, 0, 0};
        column.add<ModelRenderer>().model.id = Uuid::generate();
        ModelAnimation& animation = column.add<ModelAnimation>();
        Entity& sword = world.createEntity("Sword", &column);
        sword.add<FollowJoint>().joint = "Block";

        world.advance(0.5f);
        CNA_STUDIO_EXPECT(std::fabs(animation.time() - 0.5f) < 1e-5f && animation.clips().size() == 4 && animation.duration() == 1.0f);
        // "Block" is half a unit above "Tip", which has turned by 45 degrees; all of it twice as large.
        const float s = std::sqrt(0.5f);
        CNA_STUDIO_EXPECT(near(animation.joint("Block")->position, {10 - s, (2 + s) * up, 0}) && near(sword.transform().worldPosition(), animation.joint("Block")->position));
        CNA_STUDIO_EXPECT(near(rotate(sword.transform().world().rotation, {0, up, 0}), {-s, s * up, 0}));
        CNA_STUDIO_EXPECT(!animation.joint("Nose"));
        world.advance(0.75f);
        CNA_STUDIO_EXPECT(std::fabs(animation.time() - 0.25f) < 1e-5f && !animation.isDone());

        // Half of the way over, it is half in each.
        animation.setTime(0.0f);
        animation.speed = 0.0f;
        world.advance(0.0f);
        animation.clip = "Slide";
        animation.blend = 1.0f;
        world.advance(0.0f);
        animation.setTime(1.0f - 1e-6f);
        world.advance(0.5f);
        CNA_STUDIO_EXPECT(near(animation.joint("Root")->position, {13, 0, 0}, 1e-3f));
        world.advance(0.6f);
        CNA_STUDIO_EXPECT(near(animation.joint("Root")->position, {16, 0, 0}, 1e-3f));

        animation.speed = 1.0f;
        animation.play("Bend", false);
        world.advance(0.25f);
        world.advance(0.25f);
        CNA_STUDIO_EXPECT(!animation.isDone());
        for (int i = 0; i < 8; ++i) { world.advance(0.25f); }
        CNA_STUDIO_EXPECT(animation.isDone() && animation.time() == 1.0f && near(animation.joint("Block")->position, {9, 2 * up, 0}));

        CNA_STUDIO_EXPECT(said.empty());
        animation.clip = "Fly";
        world.advance(0.1f);
        world.advance(0.1f);
        CNA_STUDIO_EXPECT(said.size() == 1 && said[0] == "the model of 'Column' has no animation 'Fly'; it has 'Bend', 'Slide', 'Jump', 'Grow'");
    }
}

CNA_STUDIO_TEST(AnArmWavesWhileTheLegsWalkOn)
{
    const CNA::Studio::MeshData model = load();
    World world{std::make_shared<ComponentTypes>()};
    std::vector<std::string> said;
    world.setLogSink([&](LogLevel, const std::string& text) { said.push_back(text); });
    world.setModelProvider([&](const Uuid&) { return &model; });
    Entity& column = world.createEntity("Column");
    column.add<ModelRenderer>().model.id = Uuid::generate();
    ModelAnimation& animation = column.add<ModelAnimation>();
    animation.clip = "Slide";
    animation.blend = 0.0f;
    animation.playOver("Tip", "Bend", false);
    CNA_STUDIO_EXPECT(animation.isPlayingOver("Tip") && !animation.isPlayingOver("Root"));
    world.advance(0.5f);
    // Each does its part: the root is half way, and what is above it has turned by 45 degrees.
    const float s = std::sqrt(0.5f);
    CNA_STUDIO_EXPECT(near(animation.joint("Root")->position, {1.5f, 0, 0}, 1e-3f));
    CNA_STUDIO_EXPECT(near(animation.joint("Block")->position, {1.5f - 0.5f * s, 1 + 0.5f * s, 0}, 1e-3f));
    world.advance(0.6f);  // Over, and the other goes on.
    CNA_STUDIO_EXPECT(!animation.isPlayingOver("Tip"));
    CNA_STUDIO_EXPECT(near(animation.joint("Block")->position, animation.joint("Root")->position + Vector3{0, 1.5f, 0}, 1e-3f));

    // It comes and goes by and by, and a looping one stays until it is told to go.
    animation.blend = 0.2f;
    animation.playOver("Tip", "Bend", true, 0.0f);
    animation.stopOver("Tip");
    CNA_STUDIO_EXPECT(!animation.isPlayingOver("Tip"));
    animation.playOver("Tip", "Bend", true);
    for (int i = 0; i < 160; ++i) { world.advance(0.01f); }
    CNA_STUDIO_EXPECT(animation.isPlayingOver("Tip"));
    const auto lean = [&] { return animation.joint("Root")->position.x - animation.joint("Block")->position.x; };
    float last = lean();
    CNA_STUDIO_EXPECT(near(Vector3{last, 0, 0}, {0.5f * std::sin(0.6f * 1.5707963f), 0, 0}, 1e-2f));
    animation.stopOver("Tip");
    bool jumps = false;
    for (int i = 0; i < 25; ++i)
    {
        world.advance(0.01f);
        jumps = jumps || std::fabs(lean() - last) > 0.05f;
        last = lean();
    }
    CNA_STUDIO_EXPECT(!jumps && std::fabs(last) < 1e-3f);

    // What is above the joint is not touched, and what is not there is said once.
    animation.playOver("Root", "Bend");
    animation.playOver("Nose", "Bend");
    animation.playOver("Tip", "Dance");
    world.advance(0.01f);
    world.advance(0.01f);
    CNA_STUDIO_EXPECT(said.size() == 2 && said[0].find("'Nose'") != std::string::npos && said[1].find("'Dance'") != std::string::npos);
}

CNA_STUDIO_TEST(AModelTakesOnTheShapesOfItsFile)
{
    const CNA::Studio::MeshData model = load(2.0f);
    const CNA::Studio::MeshPart &column = model.parts.at(0), &block = model.parts.at(1);
    CNA_STUDIO_EXPECT(column.shapes.size() == 1 && block.shapes.size() == 1 && block.node >= 0);
    const auto& node = model.nodes[static_cast<std::size_t>(block.node)];
    CNA_STUDIO_EXPECT(node.shapes == std::vector<std::string>{"Tall"} && node.weights == std::vector<float>{0.0f});

    // The block as it is drawn: +Y down and twice as large. Its top goes up by 0.7 of the file's units.
    const auto top = [](const std::vector<CNA::Studio::MeshVertex>& all) { return std::ranges::min(all, {}, [](const auto& vertex) { return vertex.position.y; }).position.y; };
    const auto rest = shapedVertices(block, node.weights), half = shapedVertices(block, std::vector{0.5f}), whole = shapedVertices(block, std::vector{1.0f});
    CNA_STUDIO_EXPECT(std::fabs(top(half) - (top(rest) - 0.7f)) < 1e-4f && std::fabs(top(whole) - (top(rest) - 1.4f)) < 1e-4f);
    CNA_STUDIO_EXPECT(shapedVertices(block, {}).front().position.y == block.vertices.front().position.y);
    // Its faces still look the way they are wound; a box that grows has the normals it had.
    CNA::Studio::MeshPart grown = block;
    grown.vertices = whole;
    CNA_STUDIO_EXPECT(meshWindingMatchesNormals(grown));
    for (std::size_t i = 0; i < whole.size(); ++i) { CNA_STUDIO_EXPECT(near(whole[i].normal, rest[i].normal, 1e-3f)); }
    // The column, which bends, has it in the frame of its skeleton; a side that leans out has another normal.
    const auto wide = shapedVertices(column, std::vector{1.0f});
    bool leans = false;
    for (std::size_t i = 0; i < wide.size(); ++i)
    {
        const Vector3 was = column.bound[i].position;
        CNA_STUDIO_EXPECT(near(wide[i].position, {was.y > 1.5f ? was.x * 2.0f : was.x, was.y, was.z}));
        CNA_STUDIO_EXPECT(dot(wide[i].normal, column.bound[i].normal) > 0.9f);
        leans = leans || (std::fabs(column.bound[i].normal.x) > 0.9f && wide[i].normal.y < -0.1f);
    }
    CNA_STUDIO_EXPECT(leans);

    World world{std::make_shared<ComponentTypes>()};
    std::vector<std::string> said;
    world.setLogSink([&](LogLevel, const std::string& text) { said.push_back(text); });
    world.setModelProvider([&](const Uuid&) { return &model; });
    Entity& entity = world.createEntity("Column");
    entity.add<ModelRenderer>().model.id = Uuid::generate();
    ModelAnimation& animation = entity.add<ModelAnimation>();
    animation.clip = "Grow";
    animation.loop = false;
    animation.blend = 0.0f;
    world.advance(0.0f);
    CNA_STUDIO_EXPECT(animation.shapes().size() == 2 && animation.shape("Tall") == 0.0f);
    world.advance(0.25f);
    CNA_STUDIO_EXPECT(std::fabs(animation.shape("Tall") - 0.25f) < 1e-3f && std::fabs(animation.shape("Wide") - 0.25f) < 1e-3f);
    // What the game says about one of them counts, until it lets go.
    animation.setShape("Tall", 0.8f);
    world.advance(0.25f);
    CNA_STUDIO_EXPECT(animation.shape("Tall") == 0.8f && std::fabs(animation.shape("Wide") - 0.5f) < 1e-3f);
    animation.releaseShape("Tall");
    world.advance(0.25f);
    CNA_STUDIO_EXPECT(std::fabs(animation.shape("Tall") - 0.75f) < 1e-3f);
    CNA_STUDIO_EXPECT(said.empty());
    animation.setShape("Smile", 1.0f);
    world.advance(0.01f);
    world.advance(0.01f);
    CNA_STUDIO_EXPECT(said.size() == 1 && said.front().find("no shape 'Smile'") != std::string::npos && animation.shape("Smile") == 0.0f);
    // From one animation to the next they go over like everything else.
    animation.blend = 1.0f;
    animation.play("Bend");
    world.advance(0.5f);
    CNA_STUDIO_EXPECT(animation.shape("Tall") > 0.4f && animation.shape("Tall") < 0.6f);
    world.advance(0.6f);
    CNA_STUDIO_EXPECT(animation.shape("Tall") == 0.0f);
}

CNA_STUDIO_TEST(AJointIsTurnedOnTopOfWhatPlays)
{
    const CNA::Studio::MeshData model = load();
    World world{std::make_shared<ComponentTypes>()};
    std::vector<std::string> said;
    world.setLogSink([&](LogLevel, const std::string& text) { said.push_back(text); });
    world.setModelProvider([&](const Uuid&) { return &model; });
    Entity& column = world.createEntity("Column");
    column.add<ModelRenderer>().model.id = Uuid::generate();
    ModelAnimation& animation = column.add<ModelAnimation>();
    animation.clip = "Slide";
    animation.blend = 0.0f;
    world.advance(0.5f);
    const Vector3 root = animation.joint("Root")->position, tip = animation.joint("Tip")->position, block = animation.joint("Block")->position;
    CNA_STUDIO_EXPECT(near(root, {1.5f, 0, 0}, 1e-3f) && near(block, {1.5f, 1.5f, 0}, 1e-3f));
    // A quarter about the axis that comes out of the picture, at the joint: what is above it lies to the side. The
    // joint itself, and what is not below it, are where they were, and the slide goes on.
    const Quaternion quarter = axisAngle({0.0f, 0.0f, 1.0f}, 1.5707963f);
    animation.turnJoint("Tip", quarter);
    world.advance(0.0f);
    CNA_STUDIO_EXPECT(near(animation.joint("Root")->position, root, 1e-3f) && near(animation.joint("Tip")->position, tip, 1e-3f));
    const Vector3 aside = animation.joint("Block")->position - tip;
    CNA_STUDIO_EXPECT(std::fabs(std::fabs(aside.x) - 0.5f) < 1e-3f && std::fabs(aside.y) < 1e-3f);
    // The one above it by a quarter back: the two together leave the block as upright as it was, beside.
    animation.turnJoint("Root", axisAngle({0.0f, 0.0f, 1.0f}, -1.5707963f));
    world.advance(0.0f);
    const Vector3 up = animation.joint("Block")->position - animation.joint("Tip")->position;
    CNA_STUDIO_EXPECT(near(up, {0, 0.5f, 0}, 1e-3f) && near(animation.joint("Root")->position, root, 1e-3f) && std::fabs(animation.joint("Tip")->position.y) < 1e-3f);
    // No turn at all lets go; and a joint that is not there is said once.
    animation.turnJoint("Tip", Quaternion{});
    animation.turnJoint("Root", Quaternion{});
    animation.turnJoint("Nose", quarter);
    world.advance(0.0f);
    world.advance(0.0f);
    CNA_STUDIO_EXPECT(near(animation.joint("Block")->position, block, 1e-3f));
    CNA_STUDIO_EXPECT(said.size() == 1 && said[0].find("'Nose'") != std::string::npos);
    // Moved, a joint takes along what is below it and leaves what is above; turned as well, it turns about where it is now.
    animation.moveJoint("Tip", {0.0f, 0.25f, 0.5f});
    world.advance(0.0f);
    CNA_STUDIO_EXPECT(near(animation.joint("Root")->position, root, 1e-3f));
    CNA_STUDIO_EXPECT(near(animation.joint("Tip")->position, tip + Vector3{0.0f, 0.25f, 0.5f}, 1e-3f) && near(animation.joint("Block")->position, block + Vector3{0.0f, 0.25f, 0.5f}, 1e-3f));
    animation.turnJoint("Tip", quarter);
    world.advance(0.0f);
    CNA_STUDIO_EXPECT(near(animation.joint("Tip")->position, tip + Vector3{0.0f, 0.25f, 0.5f}, 1e-3f));
    CNA_STUDIO_EXPECT(near(animation.joint("Block")->position - animation.joint("Tip")->position, aside, 1e-3f));
    animation.turnJoint("Tip", Quaternion{});
    animation.moveJoint("Tip", {});
    animation.moveJoint("Ear", {1.0f, 0.0f, 0.0f});
    world.advance(0.0f);
    world.advance(0.0f);
    CNA_STUDIO_EXPECT(near(animation.joint("Block")->position, block, 1e-3f));
    CNA_STUDIO_EXPECT(said.size() == 2 && said[1].find("no joint 'Ear' to move") != std::string::npos);
}
