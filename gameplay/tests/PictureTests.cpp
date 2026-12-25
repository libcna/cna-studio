// SPDX-License-Identifier: MS-PL
/**
 * @file PictureTests.cpp
 * @brief Whether what a scene says is what is seen: small scenes, drawn by a real renderer.
 *
 *     cna-gameplay-picture-tests <renderer> <HelloSprites directory> <work directory>
 *
 * Every picture is drawn by a process of its own, this same program with `--project` first, because
 * a game has its process to itself. Colours are compared with each other wherever possible; exact
 * ones would test the driver.
 */
#include "CNA/Gameplay/Game.hpp"
#include "CNA/Studio/Assets/ImageDecode.hpp"
#include "CNA/Studio/Core/Json.hpp"

#include "AnimatedModel.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <string_view>

namespace fs = std::filesystem;
using CNA::Studio::StudioDecodedImage;

namespace
{
    constexpr int kWidth = 160;
    constexpr int kHeight = 120;
    constexpr const char* kCrate = "3eaac087-d4b1-4f13-9b05-0fcc79ea4956";
    constexpr const char* kBall = "8d9fb62c-7447-4c22-a190-036691308c8a";

    fs::path work;
    std::string self;
    std::string renderer;
    int failures = 0;
    int entities = 0;

    void expect(bool held, const std::string& what)
    {
        std::cout << (held ? "  ok    " : "  FAIL  ") << what << "\n";
        if (!held) { ++failures; }
    }

    std::string triple(double x, double y, double z)
    {
        return "[" + std::to_string(x) + "," + std::to_string(y) + "," + std::to_string(z) + "]";
    }

    std::string entity(const std::string& position, const std::string& rotation, const std::string& scale, const std::string& component)
    {
        char id[40];
        std::snprintf(id, sizeof id, "00000000-0000-4000-8000-%012d", ++entities);
        return std::string{",{\"id\":\""} + id + "\",\"name\":\"e\",\"components\":{\"CNA.Transform\":{\"position\":" + position + ",\"rotation\":" + rotation
               + ",\"scale\":" + scale + "}," + component + "}}";
    }

    constexpr const char* kUpright = "[0,0,0,1]";

    std::string camera(const std::string& position, double height)
    {
        return entity(position, kUpright, "[1,1,1]",
                      "\"CNA.Camera\":{\"projection\":\"Orthographic\",\"isPrimary\":true,\"clearColor\":[0,0,255,255],\"farPlane\":1000,\"orthographicSize\":"
                          + std::to_string(height) + "}");
    }

    std::string light(const std::string& kind, const std::string& position, const std::string& rotation, double intensity, double range)
    {
        return entity(position, rotation, "[1,1,1]",
                      "\"CNA.Light\":{\"kind\":\"" + kind + "\",\"color\":[255,255,255,255],\"innerAngle\":10,\"outerAngle\":15,\"intensity\":"
                          + std::to_string(intensity) + ",\"range\":" + std::to_string(range) + "}");
    }

    std::string box(const std::string& position, const std::string& scale)
    {
        return entity(position, kUpright, scale, "\"CNA.MeshRenderer\":{\"shape\":\"Box\",\"color\":[255,255,255,255]}");
    }

    void asset(const std::string& file, const std::string& id, const std::string& type, const std::string& importer, const std::string& settings = {})
    {
        std::ofstream{work / "Assets" / (file + ".cnaasset")} << "{\"formatVersion\":1,\"id\":\"" << id << "\",\"type\":\"" << type << "\",\"importer\":\"" << importer << "\",\"settings\":{" << settings << "}}";
    }

    std::string newId()
    {
        char id[40];
        std::snprintf(id, sizeof id, "00000000-0000-4000-b000-%012d", ++entities);
        return id;
    }

    struct Rgb { int r, g, b; };

    /** @brief A picture of 32 x 16 pixels, every column in its colour. @return Its asset id. */
    std::string columns(const std::function<Rgb(int)>& colourOf, const std::string& settings = {}, int wide = 32)
    {
        const std::string id = newId(), file = "Textures/" + id + ".bmp";
        std::string data(54, '\0');
        const auto put = [&data](std::size_t at, unsigned value) { for (int i = 0; i < 4; ++i) { data[at + static_cast<std::size_t>(i)] = static_cast<char>(value >> (8 * i)); } };
        data[0] = 'B';
        data[1] = 'M';
        put(2, static_cast<unsigned>(54 + wide * 16 * 3));
        put(10, 54);
        put(14, 40);
        put(18, static_cast<unsigned>(wide));
        put(22, 16);
        put(26, 1 | 24 << 16);
        for (int i = 0; i < wide * 16; ++i)
        {
            const Rgb colour = colourOf(i % wide);
            for (const int channel : {colour.b, colour.g, colour.r}) { data += static_cast<char>(channel); }
        }
        std::ofstream{work / "Assets" / file, std::ios::binary} << data;
        asset(file, id, "Texture2D", "CNA.TextureImporter", settings);
        return id;
    }
    /** @brief One in two halves. */
    std::string picture(const Rgb& left, const Rgb& right, const std::string& settings = {})
    {
        return columns([&](int column) { return column < 16 ? left : right; }, settings);
    }

    std::string material(const std::string& fields)
    {
        const std::string id = newId(), file = "Materials/" + id + ".cnamaterial";
        std::ofstream{work / "Assets" / file} << "{\"formatVersion\":1,\"name\":\"m\"," << fields << "}";
        asset(file, id, "Material", "CNA.MaterialImporter");
        return id;
    }

    /** @brief A wall that fills the picture, and beyond. */
    std::string wall(const std::string& fields)
    {
        return entity(triple(0, 0, 0), kUpright, triple(160, 160, 2), "\"CNA.MeshRenderer\":{\"shape\":\"Box\",\"color\":[255,255,255,255],\"material\":\"" + material(fields) + "\"}");
    }

    /** @brief What the player has set, for the pictures drawn from here on: the values of a settings file, or nothing. */
    std::string settings;

    StudioDecodedImage draw(const std::string& name, bool yUp, const std::string& content, int frames = 2, const std::string& environment = "\"ambientColor\":[0,0,0,255]")
    {
        // A directory of its own for what the game saves: the settings asked for, and never the ones of whoever runs the tests.
        const fs::path saved = work / "saved" / name;
        fs::create_directories(saved);
        if (!settings.empty()) { std::ofstream{saved / "settings.json"} << "{\"version\":1,\"values\":{" << settings << "}}"; }
        const fs::path scene = work / "Scenes" / (name + ".cnascene");
        std::ofstream{scene} << "{\"formatVersion\":" << (yUp ? "2,\"coordinates\":\"yUp\"" : "1") << ",\"sceneId\":\"00000000-0000-4000-9000-000000000001\",\"name\":\""
                             << name << "\",\"environment\":{" << environment << "},\"entities\":[" << content.substr(1) << "]}";
        const fs::path picture = work / (name + ".png");
        fs::remove(picture);
        const std::string command = "\"" + self + "\" \"--project=" + (work / "Pictures.cnaproject").string() + "\" --scene=Scenes/" + name + ".cnascene --graphics="
                                    + renderer + " --size=" + std::to_string(kWidth) + "x" + std::to_string(kHeight) + " --lockstep --frames=" + std::to_string(frames) + " \"--save-directory=" + saved.string() + "\" \"--screenshot="
                                    + picture.string() + "\" > \"" + (work / (name + ".log")).string() + "\" 2>&1";
        expect(std::system(command.c_str()) == 0, name + " is drawn");
        std::ifstream log{work / (name + ".log")};
        for (std::string line; std::getline(log, line);)
        {
            if (line.ends_with("the software renderer draws no fog")) { continue; }
            if (line.find("no graphics card draws this") != std::string::npos) { continue; }  // As it is meant to be here.
            if (line.starts_with("[warn]") || line.starts_with("[error]")) { expect(false, name + " says " + line); }
        }
        StudioDecodedImage image = CNA::Studio::studioDecodeImageFile(picture.string()).image;
        if (image.width != kWidth || image.height != kHeight) { expect(false, name + " has a picture"); image = {}; }
        return image;
    }

    /** @brief The sum of a pixel's channels, or its red alone: the background is pure blue. */
    int at(const StudioDecodedImage& image, int x, int y)
    {
        return image.isEmpty() ? -1 : image.pixels[static_cast<std::size_t>((y * kWidth + x) * 4)];
    }
}

int main(int argc, char** argv)
{
    if (argc > 1 && std::string_view{argv[1]}.starts_with("--"))
    {
        return CNA::Gameplay::runGame(std::make_shared<CNA::Gameplay::ComponentTypes>(CNA::Gameplay::ComponentTypes::withRegistered()), argc, argv);
    }
    if (argc != 4) { std::cerr << "usage: cna-gameplay-picture-tests <renderer> <HelloSprites> <work directory>\n"; return 2; }
    self = fs::absolute(argv[0]).string();
    renderer = argv[1];
    work = fs::absolute(argv[3]);
    fs::remove_all(work);
    fs::create_directories(work / "Scenes");
    fs::copy(fs::path{argv[2]} / "Assets", work / "Assets", fs::copy_options::recursive);
    fs::copy_file(fs::path{argv[2]} / "HelloSprites.cnaproject", work / "Pictures.cnaproject");

    // A lamp in front of a wall reaches it in a scene measured in pixels as in one measured in metres.
    const auto lamp = [](const std::string& kind, double unit) {
        return camera(triple(0, 0, 200 * unit), 120 * unit) + box(triple(0, 0, 0), triple(400 * unit, 400 * unit, 2 * unit))
               + light(kind, triple(0, 0, 60 * unit), kUpright, 1.0, 200 * unit);
    };
    const StudioDecodedImage pixels = draw("point-pixels", true, lamp("Point", 1.0));
    const StudioDecodedImage metres = draw("point-metres", true, lamp("Point", 0.01));
    expect(at(pixels, 80, 60) > 60, "a point light 60 units away with a range of 200 lights a wall");
    expect(at(pixels, 80, 60) > at(pixels, 5, 5) + 20, "and weakens with distance");
    // CNA's software renderer leaves out some pixels on the line two triangles share, and which ones
    // depends on the last bit of a coordinate. They are few, and counted rather than ignored.
    int apart = 0;
    for (std::size_t i = 0; i + 3 < pixels.pixels.size() && i + 3 < metres.pixels.size(); i += 4) { apart += std::abs(pixels.pixels[i] - metres.pixels[i]) > 3 ? 1 : 0; }
    const int allowed = renderer == "SOFTWARE" ? kHeight : 0;
    expect(apart <= allowed, "the unit makes no difference: " + std::to_string(apart) + " pixels differ, " + std::to_string(allowed) + " may");

    const StudioDecodedImage spot = draw("spot", true, lamp("Spot", 1.0));
    expect(at(spot, 80, 60) > 60 && at(spot, 80, 30) < 5 && at(spot, 40, 60) < 5, "a spot light lights its cone and nothing beside it");

    // The scene kind of Studio 1.0. Its viewer is at +Z too.
    const StudioDecodedImage down = draw("point-ydown", false, camera(triple(400, 300, 0), 120) + box(triple(400, 300, 0), triple(40, 40, 40)) + light("Point", triple(400, 240, 80), kUpright, 1.0, 300));
    expect(at(down, 80, 60) > 30, "a point light lights a box in a +Y down scene");
    expect(at(down, 80, 45) > at(down, 80, 75), "and it is brighter above, where the light is");

    // A sun from the upper right in front, and a box before the wall. The lamp moves the drawing
    // into another scale, and the shadow has to stay where it was.
    const std::string scene = camera(triple(0, 0, 200), 120) + box(triple(0, 0, 0), triple(400, 400, 2)) + box(triple(0, 0, 30), triple(20, 20, 20))
                              + light("Directional", triple(0, 0, 0), "[0,0.3826834,0,0.9238795]", 1.0, 1);
    const StudioDecodedImage sun = draw("sun", true, scene);
    const StudioDecodedImage both = draw("sun-and-lamp", true, scene + light("Point", triple(60, 0, 100), kUpright, 0.2, 400));
    expect(at(sun, 50, 60) < 20 && at(sun, 110, 60) > 100, "a box throws its shadow to the side away from the sun");
    expect(at(both, 50, 60) < at(both, 50, 20) - 60, "a lamp does not move the shadow");
    expect(at(both, 50, 60) > at(sun, 50, 60) && at(both, 110, 60) > at(sun, 110, 60), "but adds its light");
    // A scene that asks for no shadows, with a Shadow Distance below nought, has none: where the box's lay, the wall is lit.
    const StudioDecodedImage none = draw("sun-without-shadows", true, scene, 2, "\"ambientColor\":[0,0,0,255],\"shadowDistance\":-1");
    expect(at(none, 50, 60) > 100 && std::abs(at(none, 110, 60) - at(sun, 110, 60)) <= 6, "a scene that asks for no shadows has none: " + std::to_string(at(none, 50, 60)));
    // The player's setting renderScale: the scene is drawn half as large and stretched over the window. It is the same
    // picture, softer at its edges: the shadow lies where it lay, the lit wall is as bright.
    settings = "\"renderScale\":0.5";
    const StudioDecodedImage smaller = draw("sun-half-size", true, scene);
    settings.clear();
    expect(at(smaller, 40, 60) < 30 && std::abs(at(smaller, 115, 60) - at(sun, 115, 60)) <= 8 && std::abs(at(smaller, 80, 20) - at(sun, 80, 20)) <= 8,
           "a scene drawn half as large and stretched is the same picture: " + std::to_string(at(smaller, 40, 60)) + ", " + std::to_string(at(smaller, 115, 60)) + " for " + std::to_string(at(sun, 115, 60)));

    // The ball has its highlight in the upper half. Crate.gltf puts the top of its texture at the
    // bottom of the crate's front (v = 0 at y = -1), so there it is in the lower half.
    std::ofstream{work / "Assets/Materials/Ball.cnamaterial"} << "{\"formatVersion\":1,\"name\":\"Ball\",\"diffuseColor\":[1,1,1],\"roughness\":1,\"diffuseTexture\":\"" << kBall << "\"}";
    std::ofstream{work / "Assets/Materials/Ball.cnamaterial.cnaasset"} << "{\"formatVersion\":1,\"id\":\"00000000-0000-4000-a000-000000000001\",\"type\":\"Material\",\"importer\":\"CNA.MaterialImporter\",\"settings\":{}}";
    const std::string sprite = std::string{"\"CNA.SpriteRenderer\":{\"tint\":[255,255,255,255],\"texture\":\""} + kBall + "\"}";
    const std::string crate = std::string{"\"CNA.ModelRenderer\":{\"model\":\""} + kCrate + "\",\"material\":\"00000000-0000-4000-a000-000000000001\"}";
    for (const bool yUp : {true, false})
    {
        const std::string suffix = yUp ? "yup" : "ydown";
        const StudioDecodedImage ball = draw("sprite-" + suffix, yUp, camera(triple(16, yUp ? -16 : 16, yUp ? 100 : 0), 60) + entity(triple(0, 0, 0), kUpright, "[1,1,1]", sprite));
        expect(at(ball, 80, 38) > at(ball, 80, 82) + 80, "a sprite is upright in a " + suffix + " scene");
        expect(at(ball, 45, 25) == 0, "and its corners are transparent");
        const StudioDecodedImage model = draw("model-" + suffix, yUp, camera(triple(0, 0, yUp ? 100 : 0), 60) + entity(triple(0, 0, 0), kUpright, "[1,1,1]", crate)
                                                                          + light("Point", triple(0, 0, 90), kUpright, 2.0, 400));
        expect(at(model, 80, 73) > at(model, 80, 46) + 40, "a textured model is the way its file says in a " + suffix + " scene");
    }

    // Something falls on a model that is drawn as well, and lies on it. The renderer lets go of a model's points once
    // they are on the graphics card, and physics makes its shapes of the points the renderer has: both have to get them.
    {
        const std::string falling = entity(triple(0, 19, 0), kUpright, triple(8, 8, 8),
                                           "\"CNA.MeshRenderer\":{\"shape\":\"Box\",\"color\":[255,255,255,255]},\"CNA.BoxCollider\":{},\"CNA.RigidBody\":{\"mass\":1}");
        const auto after = [&](const std::string& name, const std::string& more) {
            return draw(name, true, camera(triple(0, 0, 100), 60) + falling + entity(triple(0, -4, 0), kUpright, "[1,1,1]", crate + more), 150, "\"ambientColor\":[255,255,255,255]");
        };
        const auto highest = [&](const StudioDecodedImage& image) { for (int y = 0; y < 120; ++y) { if (at(image, 80, y) > 140) { return y; } } return 120; };
        const int lies = highest(after("lies-on-a-model", ",\"CNA.ModelCollider\":{\"convex\":true}")), falls = highest(after("falls-past-a-model", ""));
        expect(lies < falls - 8, "a thing lies on a model that is drawn: its top is at " + std::to_string(lies) + ", and at " + std::to_string(falls) + " with nothing to lie on");
    }

    // Wet ground. A lit box hangs over a dark floor: when the floor is wet, the box is seen in it as far below as it hangs above.
    {
        const std::string floor = newId();
        fs::create_directories(work / "Assets/Models");
        // Sixty units square, and it looks up: four points with their normals and places on a picture, and two triangles.
        std::ofstream{work / "Assets/Models/floor.gltf"}
            << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3}]}],)"
            << R"("accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[-30,0,-30],"max":[30,0,30]},{"bufferView":1,"componentType":5126,"count":4,"type":"VEC3"},)"
            << R"({"bufferView":2,"componentType":5126,"count":4,"type":"VEC2"},{"bufferView":3,"componentType":5123,"count":6,"type":"SCALAR"}],)"
            << R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":48},{"buffer":0,"byteOffset":96,"byteLength":32},{"buffer":0,"byteOffset":128,"byteLength":12}],)"
            << R"("buffers":[{"byteLength":140,"uri":"data:application/octet-stream;base64,)"
            << "AADwwQAAAAAAAPDBAADwQQAAAAAAAPDBAADwQQAAAAAAAPBBAADwwQAAAAAAAPBBAAAAAAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAA"
            << "gD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAgD8AAIA/AAAAAAAAgD8AAAMAAgAAAAIAAQA="
            << "\"}]}";
        asset("Models/floor.gltf", floor, "Model", "CNA.ModelImporter");
        const std::string stone = material("\"diffuseColor\":[0.05,0.05,0.05],\"roughness\":0.8"), lit = material("\"diffuseColor\":[0,0,0],\"roughness\":1,\"emissiveColor\":[1,1,1]");
        const auto over = [&](const std::string& name, const std::string& wetness, const std::string& more = {}) {
            return draw(name, true, entity(triple(0, 2, 6), kUpright, "[1,1,1]", "\"CNA.Camera\":{\"projection\":\"Perspective\",\"isPrimary\":true,\"clearColor\":[0,0,255,255],\"fieldOfView\":60,\"nearPlane\":0.1,\"farPlane\":100}")
                                        + entity(triple(0, 0, 0), kUpright, "[1,1,1]", "\"CNA.ModelRenderer\":{\"model\":\"" + floor + "\",\"material\":\"" + stone + "\"" + more + "}")
                                        + entity(triple(0, 1.5, -4), kUpright, "[1.5,1.5,1.5]", "\"CNA.MeshRenderer\":{\"shape\":\"Box\",\"color\":[255,255,255,255],\"material\":\"" + lit + "\"}")
                                        + light("Directional", triple(0, 9, 0), "[-0.7071068,0,0,0.7071068]", 1.0, 1),
                        2, "\"ambientColor\":[0,0,0,255],\"wetness\":" + wetness);
        };
        const StudioDecodedImage dry = over("wet-0", "0"), wet = over("wet-1", "1"), kept = over("wet-roof", "1", ",\"getsWet\":false");
        settings = "\"reflections\":0";
        const StudioDecodedImage plain = over("wet-plain", "1");
        settings.clear();
        const std::string seen = std::to_string(at(dry, 80, 96)) + " dry, " + std::to_string(at(wet, 80, 96)) + " wet, " + std::to_string(at(kept, 80, 96)) + " under a roof, " + std::to_string(at(plain, 80, 96)) + " without reflections";
        expect(at(wet, 80, 65) > 200 && at(dry, 80, 65) > 200, "the box is in the picture");
        expect(at(plain, 20, 96) < at(dry, 20, 96) - 8, "wet ground is darker");
        expect(at(wet, 80, 96) > at(plain, 80, 96) + 25, "and mirrors what is over it: " + seen);
        expect(at(wet, 80, 96) > at(wet, 20, 96) + 25, "there, and not beside it");
        expect(std::abs(at(kept, 80, 96) - at(dry, 80, 96)) <= 2, "and what does not get wet stays as it was: " + seen);
        expect(std::abs(at(plain, 80, 96) - at(plain, 20, 96)) <= 3, "nothing is mirrored when the player wants none: " + seen);

        // A model casts the shadow of its Shadow Model. The floor lies edge-on to this sun and casts none that one could see.
        const auto before = [&](const std::string& name, const std::string& shown, const std::string& more) {
            return at(draw(name, true, camera(triple(0, 0, 200), 120) + box(triple(0, 0, 0), triple(400, 400, 2)) + light("Directional", triple(0, 0, 0), "[0,0.3826834,0,0.9238795]", 1.0, 1)
                                           + entity(triple(0, 0, 30), kUpright, "[0.6,0.6,0.6]", "\"CNA.ModelRenderer\":{\"model\":\"" + shown + "\"" + more + "}")), 50, 60);
        };
        const std::string crateToo = std::string{",\"shadowModel\":\""} + kCrate + "\"";
        const int thin = before("shadow-of-floor", floor, ""), thick = before("shadow-of-crate", kCrate, ""), lent = before("shadow-lent", floor, crateToo),
                  taken = before("shadow-taken", kCrate, ",\"shadowModel\":\"" + floor + "\""), off = before("shadow-off", floor, crateToo + ",\"castShadows\":false");
        const std::string cast = std::to_string(thin) + ", " + std::to_string(thick) + ", " + std::to_string(lent) + ", " + std::to_string(taken) + ", " + std::to_string(off);
        expect(thin > 100 && thick < 20 && lent < 20 && taken > 100 && off > 100, "a model casts the shadow of its Shadow Model: " + cast);
        // Water: the same floor with waves on it, and no rain. What is under the box is where its image is pulled about; so it is looked for in a few places.
        const StudioDecodedImage river = over("water", "0", ",\"waves\":1");
        settings = "\"reflections\":0";
        const StudioDecodedImage dull = over("water-plain", "0", ",\"waves\":1");
        settings.clear();
        const auto about = [&](const StudioDecodedImage& image, int x) { int sum = 0; for (int y = 88; y < 104; y += 2) { for (int i = -4; i <= 4; i += 2) { sum += at(image, x + i, y); } } return sum / 40; };
        const std::string wet2 = std::to_string(about(river, 80)) + " under the box, " + std::to_string(about(river, 20)) + " beside it, " + std::to_string(about(dull, 80)) + " without reflections";
        expect(about(river, 80) > about(river, 20) + 25, "water mirrors what is over it without any rain: " + wet2);
        expect(std::abs(about(dull, 80) - about(dull, 20)) <= 4, "and does not when the player wants none: " + wet2);

        // An Occluder is not seen itself, so it shows by what is missing: the same floor stood on its edge, twelve units
        // square, hides the box behind its middle. One that reaches out beyond its edge is drawn, and one before it.
        const auto behind = [&](const std::string& name, const std::string& turned) {
            const auto box = [&](const std::string& at) { return entity(at, kUpright, "[2,2,2]", "\"CNA.MeshRenderer\":{\"shape\":\"Box\",\"color\":[255,255,255,255],\"material\":\"" + lit + "\"}"); };
            return draw(name, true, entity(triple(0, 0, 20), kUpright, "[1,1,1]", "\"CNA.Camera\":{\"projection\":\"Perspective\",\"isPrimary\":true,\"clearColor\":[0,0,0,255],\"fieldOfView\":60,\"nearPlane\":0.1,\"farPlane\":100}")
                                        + entity(triple(0, 0, 0), turned, "[0.2,0.2,0.2]", "\"CNA.Occluder\":{\"model\":\"" + floor + "\"}") + box(triple(0, 0, -10)) + box(triple(9, 0, -10)) + box(triple(-3, 0, 5)));
        };
        const StudioDecodedImage hides = behind("occluder", "[0.7071068,0,0,0.7071068]"), turnedAway = behind("occluder-from-behind", "[-0.7071068,0,0,0.7071068]");
        const std::string found = std::to_string(at(hides, 80, 60)) + " behind it, " + std::to_string(at(hides, 111, 60)) + " at its edge, " + std::to_string(at(hides, 59, 60)) + " before it";
        expect(at(hides, 80, 60) < 5 && at(hides, 111, 60) > 200 && at(hides, 59, 60) > 200, "what is wholly behind an occluder is not drawn: " + found);
        expect(at(turnedAway, 80, 60) > 200, "and it hides only from the side it looks to");
    }

    // The maps of a material. Each is compared with the same map the other way round, or with none.
    for (const bool yUp : {true, false})
    {
        const std::string suffix = yUp ? "yup" : "ydown", in = " in a " + suffix + " scene";
        const std::string view = camera(triple(0, 0, yUp ? 200 : 0), 120);
        // A sun shines along its -Z, in a +Y down scene along its +Z (docs/COORDINATES.md): there it is
        // turned by 180 degrees more.
        const auto sunlight = [&](const char* up, const char* down, double intensity) { return light("Directional", triple(0, 0, 0), yUp ? up : down, intensity, 1); };
        const std::string fromRight = sunlight("[0,0.3826834,0,0.9238795]", "[0,0.9238795,0,-0.3826834]", 1.0);
        const std::string fromAbove = sunlight("[-0.3826834,0,0,0.9238795]", "[0.9238795,0,0,-0.3826834]", 1.0);
        const std::string ahead = sunlight(kUpright, "[0,1,0,0]", 1.0);
        // A scene without any light is lit by the renderer. One that has a dark one is not.
        const std::string night = sunlight(kUpright, "[0,1,0,0]", 0.0);
        const Rgb white{255, 255, 255}, black{0, 0, 0}, flat{128, 128, 255};
        const std::string rough = "\"diffuseColor\":[0.5,0.5,0.5],\"roughness\":1";

        const StudioDecodedImage base = draw("base-" + suffix, yUp, view + ahead + wall("\"diffuseColor\":[1,1,1],\"roughness\":1,\"diffuseTexture\":\"" + picture(white, black) + "\""));
        expect(at(base, 40, 60) > 100 && at(base, 120, 60) < 40, "a texture's left half is on the left" + in);
        const StudioDecodedImage glow = draw("emissive-" + suffix, yUp, view + night + wall("\"diffuseColor\":[0,0,0],\"emissiveColor\":[1,1,1],\"emissiveTexture\":\"" + picture(white, black) + "\""));
        expect(at(glow, 40, 60) > 200 && at(glow, 120, 60) < 5, "an emissive map glows without a light" + in);

        const auto bent = [&](const std::string& name, const std::string& lamp, const Rgb& left, const Rgb& right) {
            return draw("normal-" + name + "-" + suffix, yUp, view + lamp + wall(rough + ",\"normalTexture\":\"" + picture(left, right) + "\""));
        };
        const StudioDecodedImage plain = draw("normal-none-" + suffix, yUp, view + fromRight + wall(rough));
        const StudioDecodedImage even = bent("flat", fromRight, flat, flat);
        expect(at(plain, 80, 60) > 40 && std::abs(at(plain, 80, 60) - at(even, 80, 60)) <= 3, "a flat normal map changes nothing" + in);
        const StudioDecodedImage aside = bent("x", fromRight, {218, 128, 218}, {38, 128, 218});
        expect(at(aside, 40, 60) > at(plain, 40, 60) + 10 && at(aside, 120, 60) < 20, "red in a normal map leans to the right" + in);
        const StudioDecodedImage up = bent("y", fromAbove, {128, 218, 218}, {128, 38, 218});
        expect(at(up, 40, 60) > at(up, 120, 60) + 40, "green in a normal map leans up" + in);

        // Green is roughness, blue is metalness. The light comes from the viewer, so what is smooth throws it back.
        const auto packed = [&](const std::string& name, const Rgb& left, const Rgb& right) {
            return draw(name + "-" + suffix, yUp, view + ahead + wall("\"diffuseColor\":[0.2,0.2,0.2],\"metallic\":1,\"roughness\":1,\"metallicRoughnessTexture\":\"" + picture(left, right) + "\""));
        };
        const StudioDecodedImage smooth = packed("roughness", {255, 90, 0}, {255, 255, 0});
        expect(at(smooth, 40, 60) > at(smooth, 120, 60) + 20, "the green of a metallic-roughness map is roughness" + in);
        const StudioDecodedImage metal = packed("metalness", {255, 255, 0}, {255, 255, 255});
        expect(at(metal, 40, 60) > at(metal, 120, 60) + 10, "and its blue is metalness" + in);

        // Black boxes at two distances from the camera; the fog is red.
        const auto dark = [&](double x, double z) { return entity(triple(x, 0, z), kUpright, triple(40, 60, 2), "\"CNA.MeshRenderer\":{\"shape\":\"Box\",\"color\":[0,0,0,255]}"); };
        const std::string boxes = view + night + dark(-40, 100) + dark(40, yUp ? -200 : -350);
        const std::string fog = "\"ambientColor\":[0,0,0,255],\"fogColor\":[255,0,0,255],\"fogStart\":150,\"fogEnd\":500,\"fogEnabled\":";
        const StudioDecodedImage misty = draw("fog-" + suffix, yUp, boxes, 2, fog + "true"), clear = draw("clear-" + suffix, yUp, boxes, 2, fog + "false");
        // CNA 0.3.0 leaves fog out of physically based materials there, and the runtime says so.
        if (renderer == "SOFTWARE")
        {
            std::ifstream log{work / ("fog-" + suffix + ".log")};
            const std::string said{std::istreambuf_iterator<char>{log}, {}};
            expect(said.find("draws no fog") != std::string::npos, "this renderer draws no fog, and the game says so" + in);
        }
        else { expect(at(misty, 40, 60) < 5 && at(misty, 120, 60) > 100, "fog covers what is far and not what is near" + in); }
        expect(at(clear, 40, 60) < 5 && at(clear, 120, 60) < 5, "and only when it is on" + in);

        // Two tiles of 16 pixels: 250 and 100. The map is 2 by 2, its last place empty.
        const std::string sheet = picture({250, 0, 0}, {100, 0, 0});
        const std::string corner = camera(triple(16, yUp ? -16 : 16, yUp ? 100 : 0), 40);
        const StudioDecodedImage tiles = draw("tiles-" + suffix, yUp, corner + entity(triple(0, 0, 0), kUpright, "[1,1,1]", "\"CNA.Tilemap\":{\"tileSet\":\"" + sheet + "\",\"tileWidth\":16,\"tileHeight\":16,\"sheetColumns\":2,\"columns\":2,\"rows\":2,\"tiles\":[0,1,1,-1]}"));
        expect(at(tiles, 56, 36) > 240 && std::abs(at(tiles, 104, 36) - 100) < 5 && std::abs(at(tiles, 56, 84) - 100) < 5 && at(tiles, 104, 84) == 0, "a tilemap lies row by row, from the top left" + in);

        const std::string animated = corner + entity(triple(8, yUp ? -8 : 8, 0), kUpright, "[1,1,1]", "\"CNA.SpriteRenderer\":{},\"CNA.SpriteAnimation\":{\"sheet\":\"" + sheet + "\",\"frameWidth\":16,\"frameHeight\":16,\"sheetColumns\":2,\"frames\":[0,1],\"framesPerSecond\":10,\"loop\":true}");
        const StudioDecodedImage first = draw("frame-a-" + suffix, yUp, animated, 2), second = draw("frame-b-" + suffix, yUp, animated, 9), again = draw("frame-c-" + suffix, yUp, animated, 15);
        expect(at(first, 80, 60) > 240 && std::abs(at(second, 80, 60) - 100) < 5 && at(again, 80, 60) > 240, "a sprite animation shows its frames in time, and again" + in);
    }

    // What the import settings of a texture say. The camera sees 160 x 120 units, a pixel each.
    const auto sprited = [](const std::string& name, const std::string& texture, const std::string& scale, int width) {
        return draw(name, true, camera(triple(0, 0, 100), 120) + entity(triple(-64, 32, 0), kUpright, scale, "\"CNA.SpriteRenderer\":{\"texture\":\"" + texture + "\",\"sourceRectangle\":[0,0," + std::to_string(width) + ",16]}"));
    };
    const Rgb bright{240, 0, 0}, dim{40, 0, 0};
    const auto shades = [](const StudioDecodedImage& image) {
        int between = 0;
        for (int x = 20; x < 140; ++x) { const int red = at(image, x, 40); between += red > 60 && red < 220 ? 1 : 0; }
        return between;
    };
    const StudioDecodedImage smooth = sprited("filter-linear", picture(bright, dim), "[4,4,1]", 32), crisp = sprited("filter-point", picture(bright, dim, "\"filterMode\":\"Point\""), "[4,4,1]", 32);
    expect(shades(smooth) >= 2 && shades(crisp) == 0, "a texture is read smoothly, or pixel by pixel when its filter is Point: " + std::to_string(shades(smooth)) + " and " + std::to_string(shades(crisp)) + " shades between");
    // Twice as wide as the picture: at 20 to 80 it is itself, at 84 to 144 what is beyond its edge.
    const StudioDecodedImage held = sprited("wrap-auto", picture(bright, dim), "[2,2,1]", 64), again = sprited("wrap-wrap", picture(bright, dim, "\"wrapMode\":\"Wrap\""), "[2,2,1]", 64),
                             mirrored = sprited("wrap-mirror", picture(bright, dim, "\"wrapMode\":\"Mirror\""), "[2,2,1]", 64);
    expect(at(held, 95, 40) < 60 && at(held, 130, 40) < 60, "beyond its edge a sprite's texture goes on as it ended");
    expect(at(again, 95, 40) > 220 && at(again, 130, 40) < 60, "or begins again");
    expect(at(mirrored, 95, 40) < 60 && at(mirrored, 130, 40) > 220, "or is mirrored");
    // Every fourth column is bright, and eight columns come to a pixel: without smaller copies it reads two of them.
    const auto comb = [](int column) { return column % 4 == 0 ? Rgb{240, 0, 0} : Rgb{0, 0, 0}; };
    const StudioDecodedImage coarse = sprited("mips-off", columns(comb), "[0.125,1,1]", 32), fine = sprited("mips-on", columns(comb, "\"generateMipmaps\":true"), "[0.125,1,1]", 32);
    expect(std::abs(at(fine, 17, 40) - 60) < 12 && std::abs(at(coarse, 17, 40) - 60) > 30, "a small picture is made of smaller copies when it has them: " + std::to_string(at(fine, 17, 40)) + ", else " + std::to_string(at(coarse, 17, 40)));

    // A sky: a panorama of 32 x 16 pixels, red in front, green at the right, black elsewhere.
    const auto environmentMap = [](const std::string& panorama) {
        const std::string id = newId(), file = "Textures/" + id + ".cnaenv";
        std::ofstream{work / "Assets" / file} << "{\"formatVersion\":1,\"name\":\"sky\",\"panorama\":\"" << panorama << "\"}";
        asset(file, id, "EnvironmentMap", "CNA.EnvironmentMapImporter");
        return id;
    };
    const auto perspective = [] { return entity(triple(0, 0, 5), kUpright, "[1,1,1]", "\"CNA.Camera\":{\"projection\":\"Perspective\",\"isPrimary\":true,\"clearColor\":[0,0,255,255],\"fieldOfView\":60}"); };
    const auto pixel = [](const StudioDecodedImage& image, int x, int y) { return Rgb{at(image, x, y), image.isEmpty() ? -1 : image.pixels[static_cast<std::size_t>((y * kWidth + x) * 4 + 1)], image.isEmpty() ? -1 : image.pixels[static_cast<std::size_t>((y * kWidth + x) * 4 + 2)]}; };
    const auto tell = [](const Rgb& c) { return std::to_string(c.r) + "," + std::to_string(c.g) + "," + std::to_string(c.b); };
    const std::string corners = environmentMap(columns([](int column) { return column >= 12 && column < 20 ? Rgb{240, 0, 0} : column >= 20 && column < 28 ? Rgb{0, 240, 0} : Rgb{0, 0, 0}; }));
    const auto under = [](const std::string& map, const std::string& more = {}) { return "\"ambientColor\":[255,255,255,255],\"environmentMap\":\"" + map + "\"" + more; };
    const StudioDecodedImage front = draw("sky", true, perspective(), 2, under(corners)), turnedSky = draw("sky-turned", true, perspective(), 2, under(corners, ",\"environmentYaw\":90")),
                             hidden = draw("sky-hidden", true, perspective(), 2, under(corners, ",\"showSky\":false"));
    expect(pixel(front, 80, 60).r > 230 && pixel(front, 80, 60).b < 5 && pixel(front, 80, 5).r > 230, "the middle of the panorama is in front: " + tell(pixel(front, 80, 60)));
    expect(pixel(turnedSky, 80, 60).g > 230 && pixel(turnedSky, 80, 60).r < 5, "and turned by 90 degrees its right is: " + tell(pixel(turnedSky, 80, 60)));
    expect(pixel(hidden, 80, 60).b > 250 && pixel(hidden, 80, 60).r < 5, "a sky that is not shown leaves the camera's colour");

    // Far black boxes, in fog alone: blue as the scene has it, or as the sky is behind each of them.
    if (renderer != "SOFTWARE")  // Which draws no fog.
    {
        const auto faded = [&](const std::string& name, const std::string& more) {
            const auto gone = [](double x, double z) { return entity(triple(x, 0, z), kUpright, triple(16, 40, 16), "\"CNA.MeshRenderer\":{\"shape\":\"Box\",\"color\":[0,0,0,255]}"); };
            return draw(name, true, perspective() + gone(0, -95) + gone(95, 5), 2, under(corners, ",\"showSky\":false,\"fogEnabled\":true,\"fogColor\":[0,0,240,255],\"fogStart\":10,\"fogEnd\":50" + more));
        };
        const Rgb plain = pixel(faded("fog-plain", ""), 80, 60), reddened = pixel(faded("fog-sky", ",\"fogFromSky\":1"), 80, 60), half1 = pixel(faded("fog-sky-half", ",\"fogFromSky\":0.5"), 80, 60),
                  greened = pixel(faded("fog-sky-turned", ",\"fogFromSky\":1,\"environmentYaw\":90"), 80, 60);
        expect(plain.b > 230 && plain.r < 5, "fog has the colour the scene gives it: " + tell(plain));
        expect(reddened.r > 200 && reddened.b < 5, "or that of the sky behind what fades: " + tell(reddened));
        expect(half1.r > 100 && half1.r < reddened.r - 20 && half1.b > 100 && half1.b < plain.b - 20, "or something of both: " + tell(half1));
        expect(greened.g > 200 && greened.r < 60, "and it turns with the sky: " + tell(greened));
        // What has faded wholly cannot be told from the sky, however bright or dim the scene has that.
        const std::string even = environmentMap(columns([](int) { return Rgb{120, 130, 140}; }));
        for (const std::string intensity : {"0.4", "1", "1.8"})
        {
            const std::string lit = ",\"environmentIntensity\":" + intensity;
            const auto gone = entity(triple(0, 0, -95), kUpright, triple(16, 40, 16), "\"CNA.MeshRenderer\":{\"shape\":\"Box\",\"color\":[0,0,0,255]}");
            const Rgb seen = pixel(draw("fog-against-" + intensity, true, perspective(), 2, under(even, lit)), 80, 60),
                      lost = pixel(draw("fog-lost-" + intensity, true, perspective() + gone, 2, under(even, lit + ",\"fogEnabled\":true,\"fogStart\":10,\"fogEnd\":50,\"fogFromSky\":1")), 80, 60);
            expect(std::abs(seen.r - lost.r) < 5 && std::abs(seen.g - lost.g) < 5 && std::abs(seen.b - lost.b) < 5, "what has faded is as bright as the sky at an intensity of " + intensity + ": " + tell(seen) + " and " + tell(lost));
        }
    }

    // In a scene of Studio 1.0 what is up in the panorama is up in the picture as well.
    const std::string flag = environmentMap(columns([](int) { return Rgb{240, 0, 0}; }));
    expect(pixel(draw("sky-ydown", false, perspective(), 2, under(flag)), 80, 60).r > 230, "a +Y down scene has its sky too");

    // White above, black below, and nothing else to light with: matt tops are lit, and undersides are not.
    const std::string half = newId();
    {
        // Rows of a BMP go up, so the lower half of the panorama comes first.
        const std::string source = columns([](int) { return Rgb{0, 0, 0}; });
        std::string data;
        { std::ifstream file{work / "Assets/Textures" / (source + ".bmp"), std::ios::binary}; data.assign(std::istreambuf_iterator<char>{file}, {}); }
        for (std::size_t i = 54 + 32 * 8 * 3; i < data.size(); ++i) { data[i] = static_cast<char>(255); }
        std::ofstream{work / "Assets/Textures" / (half + ".bmp"), std::ios::binary} << data;
        asset("Textures/" + half + ".bmp", half, "Texture2D", "CNA.TextureImporter");
    }
    const std::string dayMap = environmentMap(half);
    const auto block = [](const std::string& rotation, const std::string& fields) { return entity(triple(0, 0, 0), rotation, triple(6, 6, 0.1), "\"CNA.MeshRenderer\":{\"shape\":\"Box\",\"color\":[255,255,255,255],\"material\":\"" + material(fields) + "\"}"); };
    const std::string matt = "\"roughness\":1,\"metallic\":0", metal = "\"roughness\":0,\"metallic\":1";
    // Leaning back by 45 degrees a wall looks up, and forward down.
    const std::string back = "[-0.3826834,0,0,0.9238795]", forth = "[0.3826834,0,0,0.9238795]";
    const StudioDecodedImage old = draw("sky-day-ydown", false, perspective(), 2, under(dayMap));
    expect(pixel(old, 80, 10).r > 230 && pixel(old, 80, 110).r < 25, "and it is the right way up: " + tell(pixel(old, 80, 10)) + " above, " + tell(pixel(old, 80, 110)) + " below");
    const int upward = at(draw("sky-light-up", true, perspective() + block(back, matt), 2, under(dayMap)), 80, 60), downward = at(draw("sky-light-down", true, perspective() + block(forth, matt), 2, under(dayMap)), 80, 60),
              unlit = at(draw("sky-light-off", true, perspective() + block(forth, matt), 2, under(dayMap, ",\"lightFromEnvironment\":false")), 80, 60), dimmed = at(draw("sky-light-dim", true, perspective() + block(back, matt), 2, under(dayMap, ",\"environmentIntensity\":0.25")), 80, 60);
    expect(upward > 220 && downward > 20 && downward < 140, "a matt wall is lit by the part of the sky it faces: " + std::to_string(upward) + " looking up, " + std::to_string(downward) + " down");
    expect(unlit > 130 && unlit < 150, "without light from the sky, and without lamps, there is what every dark scene has: " + std::to_string(unlit));
    expect(dimmed > 100 && dimmed < upward - 60, "and a quarter of the light is darker: " + std::to_string(dimmed));
    const Rgb mirror = pixel(draw("sky-mirror", true, perspective() + block(back, metal), 2, under(dayMap)), 80, 60), below = pixel(draw("sky-mirror-down", true, perspective() + block(forth, metal), 2, under(dayMap)), 80, 60);
    expect(mirror.r > 230 && below.r < 25, "metal reflects what is there: " + tell(mirror) + " above, " + tell(below) + " below");
    // A renderer that has no light from the sky, as Direct3D 9, makes do with one colour of it from everywhere, and with a
    // little that everything mirrors: what is black has that alone.
    {
        const auto tellTheGame = [](const char* how) {
#ifdef _WIN32
            _putenv_s("CNA_GAME_SKY_LIGHT", how);
#else
            ::setenv("CNA_GAME_SKY_LIGHT", how, 1);
#endif
        };
        const auto wall = [&](const std::string& shade) { return entity(triple(0, 0, 0), back, triple(6, 6, 0.1), "\"CNA.MeshRenderer\":{\"shape\":\"Box\",\"color\":[" + shade + "," + shade + "," + shade + ",255],\"material\":\"" + material(matt) + "\"}"); };
        const int mirrored = at(draw("sky-light-black", true, perspective() + wall("0"), 2, under(dayMap)), 80, 60), grey = at(draw("sky-light-grey", true, perspective() + wall("120"), 2, under(dayMap)), 80, 60);
        tellTheGame("plain");
        const int bright = at(draw("sky-plain-grey", true, perspective() + wall("120"), 2, under(dayMap)), 80, 60), dark = at(draw("sky-plain-black", true, perspective() + wall("0"), 2, under(dayMap)), 80, 60);
        tellTheGame("");
        expect(grey < 200 && std::abs(bright - grey) < 30, "without light from the sky a wall is about as bright: " + std::to_string(bright) + " for " + std::to_string(grey));
        expect(dark > 20 && std::abs(dark - mirrored) < 20, "and what is black mirrors about as much: " + std::to_string(dark) + " for " + std::to_string(mirrored));
    }

    // A model's own pictures: beside it, named from where it lies, and inside its file. The plane shows them side by side.
    {
        const std::string beside = picture({255, 0, 0}, {0, 0, 255});
        std::ifstream bmp{work / "Assets/Textures" / (beside + ".bmp"), std::ios::binary};
        const std::string bytes{std::istreambuf_iterator<char>{bmp}, {}};
        std::string data;
        const auto put = [&data](const auto& values) { data.append(reinterpret_cast<const char*>(values.data()), sizeof values); };
        put(std::array<float, 12>{-40, -30, 0, 40, -30, 0, 40, 30, 0, -40, 30, 0});
        put(std::array<float, 12>{0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1});
        put(std::array<float, 8>{0, 1, 1, 1, 1, 0, 0, 0});
        put(std::array<std::uint16_t, 6>{0, 1, 2, 0, 2, 3});
        const std::size_t geometry = data.size();
        data += bytes;
        fs::create_directories(work / "Assets/Models/Own");
        std::ofstream{work / "Assets/Models/Own/Own.bin", std::ios::binary} << data;
        const auto plane = [&](const std::string& file, const std::string& image, const std::string& more = {}) {
            std::ofstream{work / "Assets/Models/Own" / (file + ".gltf")} << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3,"material":0}]}],)"
                << R"("materials":[{)" << more << R"("pbrMetallicRoughness":{"metallicFactor":0,"baseColorTexture":{"index":0}}}],"textures":[{"source":0}],"images":[)" << image << R"(],"buffers":[{"byteLength":)" << data.size() << R"(,"uri":"Own.bin"}],)"
                << R"("bufferViews":[{"buffer":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":48},{"buffer":0,"byteOffset":96,"byteLength":32},{"buffer":0,"byteOffset":128,"byteLength":12},{"buffer":0,"byteOffset":)" << geometry << R"(,"byteLength":)" << bytes.size() << R"(}],)"
                << R"("accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[-40,-30,0],"max":[40,30,0]},{"bufferView":1,"componentType":5126,"count":4,"type":"VEC3"},{"bufferView":2,"componentType":5126,"count":4,"type":"VEC2"},{"bufferView":3,"componentType":5123,"count":6,"type":"SCALAR"}]})";
            const std::string id = newId();
            asset("Models/Own/" + file + ".gltf", id, "Model", "CNA.ModelImporter");
            return id;
        };
        for (const auto& [name, id] : {std::pair{std::string{"beside"}, plane("beside", R"({"uri":"../../Textures/)" + beside + R"(.bmp"})")}, {std::string{"inside"}, plane("inside", R"({"bufferView":4,"mimeType":"image/bmp"})")}})
        {
            const StudioDecodedImage own = draw("own-" + name, true, camera(triple(0, 0, 100), 60) + entity(triple(0, 0, 0), kUpright, "[1,1,1]", "\"CNA.ModelRenderer\":{\"model\":\"" + id + "\"}"), 2, "\"ambientColor\":[255,255,255,255]");
            const auto left = pixel(own, 50, 60), right = pixel(own, 110, 60);
            expect(left.r > left.b + 60 && right.b > right.r + 60, "a picture " + name + " the model is on it: " + tell(left) + " and " + tell(right));
        }

        // The same plane with its back to the camera. It has one side unless its material says two, and
        // then the picture is seen from behind: its red half on the right. The background is blue, so
        // the other half is green here.
        const std::string image = R"({"uri":"../../Textures/)" + picture({255, 0, 0}, {0, 255, 0}) + R"(.bmp"})";
        const auto fromBehind = [&](const std::string& name, const std::string& id, const char* turned = "[0,1,0,0]") {
            return draw(name, true, camera(triple(0, 0, 100), 60) + entity(triple(0, 0, 0), turned, "[1,1,1]", "\"CNA.ModelRenderer\":{\"model\":\"" + id + "\"}"), 2,
                        "\"ambientColor\":[255,255,255,255]");
        };
        const StudioDecodedImage gone = fromBehind("one-sided", plane("one", image));
        expect(pixel(gone, 50, 60).r < 5 && pixel(gone, 110, 60).r < 5, "a surface is not seen from behind: " + tell(pixel(gone, 50, 60)) + " and " + tell(pixel(gone, 110, 60)));
        const StudioDecodedImage there = fromBehind("two-sided", plane("two", image, R"("doubleSided":true,)"));
        expect(pixel(there, 110, 60).r > pixel(there, 110, 60).g + 60 && pixel(there, 50, 60).g > pixel(there, 50, 60).r + 60,
               "unless its material has two sides: " + tell(pixel(there, 50, 60)) + " and " + tell(pixel(there, 110, 60)));
        // Under light that comes evenly from everywhere its back is as bright as its front, and its front as
        // that of a surface with one side. It was not: the front was lit as if it looked away.
        const Rgb front = pixel(fromBehind("two-sided-front", plane("two-front", image, R"("doubleSided":true,)"), kUpright), 50, 60);
        const Rgb plain = pixel(fromBehind("one-sided-front", plane("one-front", image), kUpright), 50, 60);
        expect(front.r > 60 && std::abs(front.r - plain.r) <= 4 && std::abs(front.r - pixel(there, 110, 60).r) <= 4,
               "and both its sides are lit as a front is: " + tell(plain) + " with one side, " + tell(front) + " in front, " + tell(pixel(there, 110, 60)) + " behind");
        // A material of the project says it with the same word. A plane lies flat and looks up; turned
        // to look away from the camera it is seen only so.
        const auto away = [&](const std::string& name, const std::string& fields) {
            return draw(name, true, camera(triple(0, 0, 100), 60)
                                        + entity(triple(0, 0, 0), "[-0.7071068,0,0,0.7071068]", triple(160, 1, 160),
                                                 "\"CNA.MeshRenderer\":{\"shape\":\"Plane\",\"color\":[255,255,255,255],\"material\":\"" + material("\"diffuseColor\":[0,0,0],\"emissiveColor\":[1,0,0]" + fields) + "\"}"));
        };
        expect(pixel(away("material-one-sided", ""), 80, 60).r < 5, "nor is a shape with a material of the project");
        expect(pixel(away("material-two-sided", ",\"doubleSided\":true"), 80, 60).r > 200, "unless that one has two sides");
    }

    // Text in the scene and on the window. An "I" of 100 units is a bar, and its box tells where.
    fs::create_directories(work / "Assets/Fonts");
    fs::copy_file(CNA_STUDIO_SOURCE_ROOT "/third_party/fonts/IBMPlexSans-Regular.ttf", work / "Assets/Fonts/Plex.ttf");
    const std::string font = newId();
    asset("Fonts/Plex.ttf", font, "Font", "CNA.FontImporter");
    const auto words = [&](const std::string& position, const std::string& text, double size, const std::string& more = {}) {
        return entity(position, kUpright, "[1,1,1]", "\"CNA.Text\":{\"text\":\"" + text + "\",\"font\":\"" + font + "\",\"color\":[255,0,0,255],\"size\":" + std::to_string(size) + "}" + more);
    };
    struct Seen { int left = kWidth, top = kHeight, right = -1, bottom = -1, count = 0; };
    const auto seen = [](const StudioDecodedImage& image) {
        Seen box;
        for (int y = 0; y < kHeight; ++y)
        {
            for (int x = 0; x < kWidth; ++x)
            {
                if (at(image, x, y) < 128) { continue; }
                box = {std::min(box.left, x), std::min(box.top, y), std::max(box.right, x), std::max(box.bottom, y), box.count + 1};
            }
        }
        return box;
    };
    const auto say = [](const Seen& box) { return std::to_string(box.left) + "," + std::to_string(box.top) + " to " + std::to_string(box.right) + "," + std::to_string(box.bottom) + ", " + std::to_string(box.count) + " pixels"; };
    for (const bool yUp : {true, false})
    {
        const std::string in = yUp ? " (+Y up)" : " (+Y down)", suffix = yUp ? "up" : "down";
        const Seen bar = seen(draw("text-" + suffix, yUp, camera(triple(0, 0, yUp ? 100 : -100), 120) + words(triple(-20, yUp ? 50 : -50, 0), "l", 100)));
        // Upright, to the right of the entity and below it.
        expect(bar.count > 200 && bar.left >= 60 && bar.right < 95 && bar.top > 10 && bar.bottom - bar.top > 55 && bar.bottom - bar.top < 90 && bar.bottom < 119, "a text stands in the scene" + in + ": " + say(bar));
        // The window counts 720 units high, so 6 are a pixel here.
        const Seen corner = seen(draw("text-screen-" + suffix, yUp, camera(triple(5000, 0, yUp ? 100 : -100), 7) + words(triple(-60, yUp ? 300 : -300, 0), "l", 240, ",\"CNA.OnScreen\":{\"anchor\":\"BottomRight\"}")));
        expect(corner.count > 30 && corner.left >= 148 && corner.top > 68 && corner.bottom < 119, "or on the window, wherever the camera is" + in + ": " + say(corner));
    }
    {
        // A shadow is seen round the letters and never over them.
        const auto green = [&](const std::string& name, const std::string& shade) {
            std::string one = words(triple(-20, 50, 0), "l", 100);
            one.insert(one.find("\"size\""), "\"shadow\":[0,255,0," + shade + "],");
            const StudioDecodedImage image = draw(name, true, camera(triple(0, 0, 100), 120) + one);
            std::pair<int, int> counted;
            for (int y = 0; y < image.height; ++y) { for (int x = 0; x < image.width; ++x) { const Rgb at = pixel(image, x, y); counted.first += at.g > 60 && at.r < 60 ? 1 : 0; counted.second += at.r > 240 && at.g < 20 ? 1 : 0; } }
            return counted;
        };
        const auto [none, plain] = green("text-shadow-none", "0");
        const auto [edge, letter] = green("text-shadow", "220");
        expect(none == 0 && edge > 60, "a text has a soft edge when it is asked for: " + std::to_string(none) + " and " + std::to_string(edge) + " pixels");
        expect(plain > 50 && std::abs(plain - letter) <= plain / 20, "and its letters are what they were: " + std::to_string(plain) + " and " + std::to_string(letter) + " pixels");
    }
    const StudioDecodedImage lines = draw("text-lines", true, camera(triple(0, 0, 100), 120) + words(triple(-70, 50, 0), "Score\\n\u017elu\u0165", 40));
    const Seen all = seen(lines);
    int upper = 0, lower = 0;
    for (int x = 0; x < kWidth; ++x) { for (int y = 0; y < kHeight; ++y) { if (at(lines, x, y) >= 128) { ++(y < 62 ? upper : lower); } } }
    expect(upper > 200 && lower > 150 && all.left < 20 && all.right > 90, "a text has lines, and letters beyond ASCII: " + std::to_string(upper) + " and " + std::to_string(lower) + " pixels");

    // The interface. The window counts 960 x 720 here, so 6 are a pixel.
    for (const bool yUp : {true, false})
    {
        const std::string in = yUp ? " (+Y up)" : " (+Y down)", suffix = yUp ? "up" : "down", eye = camera(triple(5000, 0, yUp ? 100 : -100), 120);
        const auto element = [](const std::string& size, const std::string& more, const std::string& parent = {}) {
            std::string made = entity(triple(0, 0, 0), kUpright, "[1,1,1]", "\"CNA.UiElement\":{\"size\":" + size + "}" + more);
            if (!parent.empty()) { made.insert(made.find(",\"name\""), ",\"parent\":\"" + parent + "\""); }
            return made;
        };
        // Eight of the picture's 32 columns are its edge on each side. They stay so narrow when the panel is a hundred pixels wide.
        const std::string frame = columns([](int x) { return x < 8 ? Rgb{255, 0, 0} : x < 24 ? Rgb{0, 255, 0} : Rgb{255, 255, 0}; });
        const StudioDecodedImage panel = draw("ui-panel-" + suffix, yUp, eye + element("[600,360]", ",\"CNA.UiImage\":{\"texture\":\"" + frame + "\",\"border\":8}"));
        const Rgb edge = pixel(panel, 30, 60), inside = pixel(panel, 34, 60), far = pixel(panel, 126, 60), other = pixel(panel, 129, 60), beside = pixel(panel, 26, 60);
        expect(edge.r > 200 && edge.g < 60 && inside.g > 200 && inside.r < 60 && far.g > 200 && far.r < 60 && other.r > 200 && other.g > 200 && beside.b > 250,
               "a panel is as large as it says, and its edge is not stretched" + in + ": " + tell(edge) + tell(inside) + tell(far) + tell(other) + tell(beside));

        const StudioDecodedImage bar = draw("ui-bar-" + suffix, yUp, eye + element("[600,120]", ",\"CNA.UiProgress\":{\"value\":0.25,\"background\":[0,0,0,255],\"fill\":[255,0,0,255]}"));
        const Rgb full = pixel(bar, 45, 60), empty = pixel(bar, 65, 60);
        expect(full.r > 200 && empty.r < 60 && empty.b < 60, "a bar is as full as its value" + in + ": " + tell(full) + tell(empty));

        // Two rows of 300 in a list of 360: the second is cut where the list ends.
        const std::string list = element("[300,360]", ",\"CNA.UiLayout\":{\"direction\":\"Column\",\"padding\":[0,0],\"spacing\":0,\"scrolls\":true}");
        const std::string id = list.substr(list.find("\"id\":\"") + 6, 36);
        const auto row = [&](const char* color) { return element("[300,300]", std::string{",\"CNA.UiImage\":{\"color\":"} + color + "}", id); };
        const StudioDecodedImage rows = draw("ui-list-" + suffix, yUp, eye + list + row("[255,0,0,255]") + row("[0,255,0,255]"));
        const Rgb first = pixel(rows, 80, 70), second = pixel(rows, 80, 85), below = pixel(rows, 80, 95);
        expect(first.r > 200 && second.g > 200 && below.b > 250 && below.g < 60, "a list ends where it ends" + in + ": " + tell(first) + tell(second) + tell(below));
    }

    // Tiles beside each other in the sheet: none shows a hair of the other, at whatever size they are drawn.
    {
        const std::string sheet = columns([](int x) { return x < 24 || x >= 32 ? Rgb{255, 0, 0} : Rgb{0, 255, 0}; }, "\"filterMode\":\"Point\",\"wrapMode\":\"Clamp\"", 56);
        std::string tiles = "3";
        for (int i = 1; i < 60 * 20; ++i) { tiles += ",3"; }
        int stained = 0;
        for (const auto& [height, aside] : {std::pair{120.0, 0.0}, {120.0, 0.5}, {60.0, 0.25}, {240.0, 0.5}, {109.0, 0.0}, {96.5, 0.0}, {90.0, 0.0}, {71.3, 0.1}})
        {
            const StudioDecodedImage map = draw("tiles-" + std::to_string(static_cast<int>(height)) + "-" + std::to_string(static_cast<int>(aside * 100)), false, camera(triple(120 + aside, 96 + aside, -100), height)
                + entity(triple(-120, -64, 0), kUpright, "[1,1,1]", "\"CNA.Tilemap\":{\"tileSet\":\"" + sheet + "\",\"tileWidth\":8,\"tileHeight\":16,\"sheetColumns\":7,\"columns\":60,\"rows\":20,\"tiles\":[" + tiles + "]}"));
            for (int y = 0; y < kHeight; ++y) { for (int x = 0; x < kWidth; ++x) { const Rgb at = pixel(map, x, y); if (at.r > 5 || at.g < 250) { ++stained; } } }
        }
        expect(stained == 0, "a tile shows nothing of the one beside it in the sheet: " + std::to_string(stained) + " pixels");
    }

    // Particles: one large dot, soft towards its edge, over a blue background.
    for (const bool yUp : {true, false})
    {
        const std::string in = yUp ? " (+Y up)" : " (+Y down)", suffix = yUp ? "up" : "down";
        const auto dot = [&](const std::string& more) {
            return entity(triple(0, 0, 0), kUpright, "[1,1,1]", "\"CNA.ParticleEmitter\":{\"rate\":0,\"burst\":1,\"lifetime\":60,\"speed\":0,\"variation\":0,\"startSize\":80,\"endSize\":80,"
                                                                 "\"startColor\":[255,0,0,255],\"endColor\":[255,0,0,255]" + more + "}");
        };
        const std::string eye = camera(triple(0, 0, yUp ? 100 : -100), 120);
        const StudioDecodedImage plain = draw("particle-" + suffix, yUp, eye + dot("")), glow = draw("particle-glow-" + suffix, yUp, eye + dot(",\"additive\":true"));
        const Rgb middle = pixel(plain, 80, 60), edge = pixel(plain, 80 + 28, 60), outside = pixel(plain, 80 + 38, 60 + 38), bright = pixel(glow, 80, 60);
        expect(middle.r > 230 && middle.b < 30 && edge.r > 20 && edge.r < 160 && outside.b > 250 && outside.r < 5,
               "a particle is a soft dot" + in + ": " + tell(middle) + ", at its edge " + tell(edge) + ", beside it " + tell(outside));
        expect(bright.r > 230 && bright.b > 250, "or light on what is behind" + in + ": " + tell(bright));
    }

    // A column that bends to the left, and the block on it. The renderer takes the bones from the animation.
    fs::create_directories(work / "Assets/Models");
    AnimatedModel::write(work / "Assets/Models/Column.gltf");
    const std::string column = newId();
    asset("Models/Column.gltf", column, "Model", "CNA.ModelImporter");
    for (const bool yUp : {true, false})
    {
        const std::string in = yUp ? " (+Y up)" : " (+Y down)", suffix = yUp ? "up" : "down";
        const auto shown = [&](const std::string& name, const std::string& more, double x = 0.0, int frames = 2) {
            return seen(draw("bones-" + name + "-" + suffix, yUp, camera(triple(0, yUp ? 1 : -1, yUp ? 10 : -10), 3)
                        + entity(triple(x, 0, 0), kUpright, "[1,1,1]", "\"CNA.ModelRenderer\":{\"model\":\"" + column + "\",\"material\":\"" + material("\"diffuseColor\":[1,0,0],\"emissiveColor\":[1,0,0]") + "\"}" + more), frames));
        };
        const auto animation = [](const char* clip) { return std::string{",\"CNA.ModelAnimation\":{\"clip\":\""} + clip + "\",\"speed\":1000,\"loop\":false}"; };
        // 40 pixels a unit; the middle of the picture is one above the ground.
        const Seen rest = shown("rest", ""), bend = shown("bend", animation("Bend")), slide = shown("slide", animation("Slide"), -3.0), grown = shown("grown", animation("Grow"));
        const auto is = [](const Seen& box, int left, int top, int right, int bottom) { return std::abs(box.left - left) <= 2 && std::abs(box.top - top) <= 2 && std::abs(box.right - right) <= 2 && std::abs(box.bottom - bottom) <= 2; };
        expect(is(rest, 72, 20, 87, 99), "a model with a skeleton is drawn as it was saved" + in + ": " + say(rest));
        expect(is(bend, 40, 52, 87, 99), "bends as its animation has it" + in + ": " + say(bend));
        expect(is(grown, 64, 4, 95, 99), "takes on the shapes of its file, bent or not" + in + ": " + say(grown));
        // Half of it, after thirty pictures of which each has another form.
        std::string slowly = animation("Grow");
        slowly.replace(slowly.find("1000"), 4, "1");
        const Seen changing = shown("changing", slowly, 0.0, 31);
        expect(is(changing, 68, 18, 91, 99), "and changes from picture to picture" + in + ": " + say(changing));
        expect(is(slide, 72, 20, 87, 99), "and is carried by it, also from outside the picture" + in + ": " + say(slide));
    }

    std::cout << (failures == 0 ? "all pictures are right\n" : std::to_string(failures) + " failed\n");
    return failures == 0 ? 0 : 1;
}
