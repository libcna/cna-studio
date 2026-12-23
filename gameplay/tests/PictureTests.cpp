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
    std::string columns(const std::function<Rgb(int)>& colourOf, const std::string& settings = {})
    {
        const std::string id = newId(), file = "Textures/" + id + ".bmp";
        std::string data(54, '\0');
        const auto put = [&data](std::size_t at, unsigned value) { for (int i = 0; i < 4; ++i) { data[at + static_cast<std::size_t>(i)] = static_cast<char>(value >> (8 * i)); } };
        data[0] = 'B';
        data[1] = 'M';
        put(2, 54 + 32 * 16 * 3);
        put(10, 54);
        put(14, 40);
        put(18, 32);
        put(22, 16);
        put(26, 1 | 24 << 16);
        for (int i = 0; i < 32 * 16; ++i)
        {
            const Rgb colour = colourOf(i % 32);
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

    StudioDecodedImage draw(const std::string& name, bool yUp, const std::string& content, int frames = 2, const std::string& environment = "\"ambientColor\":[0,0,0,255]")
    {
        const fs::path scene = work / "Scenes" / (name + ".cnascene");
        std::ofstream{scene} << "{\"formatVersion\":" << (yUp ? "2,\"coordinates\":\"yUp\"" : "1") << ",\"sceneId\":\"00000000-0000-4000-9000-000000000001\",\"name\":\""
                             << name << "\",\"environment\":{" << environment << "},\"entities\":[" << content.substr(1) << "]}";
        const fs::path picture = work / (name + ".png");
        fs::remove(picture);
        const std::string command = "\"" + self + "\" \"--project=" + (work / "Pictures.cnaproject").string() + "\" --scene=Scenes/" + name + ".cnascene --graphics="
                                    + renderer + " --size=" + std::to_string(kWidth) + "x" + std::to_string(kHeight) + " --lockstep --frames=" + std::to_string(frames) + " \"--screenshot="
                                    + picture.string() + "\" > \"" + (work / (name + ".log")).string() + "\" 2>&1";
        expect(std::system(command.c_str()) == 0, name + " is drawn");
        std::ifstream log{work / (name + ".log")};
        for (std::string line; std::getline(log, line);)
        {
            if (line.ends_with("the software renderer draws no fog")) { continue; }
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
    const StudioDecodedImage lines = draw("text-lines", true, camera(triple(0, 0, 100), 120) + words(triple(-70, 50, 0), "Score\\n\u017elu\u0165", 40));
    const Seen all = seen(lines);
    int upper = 0, lower = 0;
    for (int x = 0; x < kWidth; ++x) { for (int y = 0; y < kHeight; ++y) { if (at(lines, x, y) >= 128) { ++(y < 62 ? upper : lower); } } }
    expect(upper > 200 && lower > 150 && all.left < 20 && all.right > 90, "a text has lines, and letters beyond ASCII: " + std::to_string(upper) + " and " + std::to_string(lower) + " pixels");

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
