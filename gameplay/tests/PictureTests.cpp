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

#include <cstdlib>
#include <filesystem>
#include <fstream>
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

    StudioDecodedImage draw(const std::string& name, bool yUp, const std::string& content)
    {
        const fs::path scene = work / "Scenes" / (name + ".cnascene");
        std::ofstream{scene} << "{\"formatVersion\":" << (yUp ? "2,\"coordinates\":\"yUp\"" : "1") << ",\"sceneId\":\"00000000-0000-4000-9000-000000000001\",\"name\":\""
                             << name << "\",\"environment\":{\"ambientColor\":[0,0,0,255]},\"entities\":[" << content.substr(1) << "]}";
        const fs::path picture = work / (name + ".png");
        fs::remove(picture);
        const std::string command = "\"" + self + "\" \"--project=" + (work / "Pictures.cnaproject").string() + "\" --scene=Scenes/" + name + ".cnascene --graphics="
                                    + renderer + " --size=" + std::to_string(kWidth) + "x" + std::to_string(kHeight) + " --lockstep --frames=2 \"--screenshot="
                                    + picture.string() + "\" > \"" + (work / (name + ".log")).string() + "\" 2>&1";
        expect(std::system(command.c_str()) == 0, name + " is drawn");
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

    std::cout << (failures == 0 ? "all pictures are right\n" : std::to_string(failures) + " failed\n");
    return failures == 0 ? 0 : 1;
}
