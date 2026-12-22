// SPDX-License-Identifier: MS-PL
/**
 * @file StudioMaterialEditorTests.cpp
 * @brief The material asset editor in the native Details panel.
 *
 * `plan.md` STUDIO-07046, the last of the five Inspector sections `STUDIO-07041` found with no
 * native answer — and the one `docs/MIGRATION-INVENTORY.md` had recorded as not existing at all.
 * It said "there is no `.cnamaterial` editor to port". There is one: `InspectorPanel::
 * drawMaterialAsset`, a *section* of the Inspector rather than a panel, which is exactly why an
 * inventory of panels could not see it.
 *
 * A material is a **file**, which makes this the one editor in Studio whose document is not the
 * scene or the asset database. Every case here is about that: an edit rewrites the file, undo
 * replays the bytes that were there, and a file this build cannot read is refused rather than
 * shown as defaults — because an editable form over a file that was not parsed is an offer to
 * overwrite it with less than it holds.
 */

#include "TestHarness.hpp"

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Assets/AssetCommands.hpp"
#include "CNA/Studio/Assets/MaterialCapabilities.hpp"
#include "CNA/Studio/Assets/MaterialPreview.hpp"
#include "CNA/Studio/Assets/MaterialDocument.hpp"
#include "CNA/Studio/Core/Json.hpp"
#include "CNA/Studio/Assets/AssetDependencies.hpp"
#include "CNA/Studio/Assets/AssetDocumentCache.hpp"
#include "CNA/Studio/Assets/AssetShortcuts.hpp"
#include "CNA/Studio/Assets/EnvironmentMapImport.hpp"
#include "CNA/Studio/Assets/TextureImport.hpp"
#include "CNA/Studio/Core/PropertyValue.hpp"
#include "CNA/Studio/Core/StudioMath.hpp"
#include "CNA/Studio/Core/Uuid.hpp"
#include "CNA/Studio/Scene/SceneSky.hpp"
#include "CNA/Studio/Scene/SceneValidation.hpp"
#include "CNA/Studio/Scene/SpriteAnimation.hpp"
#include "CNA/Studio/Ui/UiDrawData.hpp"
#include "CNA/Studio/Ui/UiInputState.hpp"
#include "CNA/Studio/UiCore/UiRect.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string_view>
#include <unordered_map>
#include <utility>
#include "CNA/Studio/StudioContext.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

using namespace CNA::Studio;

namespace
{

    /** @brief A project root with a real `.cnamaterial` in it, removed on the way out. */
    class ScopedProject
    {
    public:
        explicit ScopedProject(const std::string& name)
        {
            path_ = std::filesystem::temp_directory_path()
                  / ("cna-studio-material-" + name + "-" + std::to_string(counter()++));
            std::error_code code;
            std::filesystem::remove_all(path_, code);
            std::filesystem::create_directories(path_ / "Assets", code);
        }

        ~ScopedProject()
        {
            std::error_code code;
            std::filesystem::remove_all(path_, code);
        }

        ScopedProject(const ScopedProject&) = delete;
        ScopedProject& operator=(const ScopedProject&) = delete;

        [[nodiscard]] std::string root() const { return path_.generic_string(); }

        void write(const std::string& relative, const std::string& text) const
        {
            const std::filesystem::path file = path_ / relative;
            std::error_code code;
            std::filesystem::create_directories(file.parent_path(), code);
            std::ofstream stream{file, std::ios::binary};
            stream << text;
        }

        [[nodiscard]] std::string read(const std::string& relative) const
        {
            std::ifstream stream{path_ / relative, std::ios::binary};
            if (!stream) { return {}; }
            return std::string{std::istreambuf_iterator<char>{stream},
                               std::istreambuf_iterator<char>{}};
        }

    private:
        static int& counter() { static int value = 0; return value; }
        std::filesystem::path path_;
    };

    // name, path, type, id, a gap, the Material heading, then the fields. Parent sits second,
    // with the identity it belongs to (`plan.md` STUDIO-19005).
    constexpr std::size_t kNameRow = 6;
    constexpr std::size_t kParentRow = 7;
    constexpr std::size_t kBaseColourRow = 8;
    constexpr std::size_t kRoughnessRow = 11;

    // The alpha mode follows the six values (`plan.md` STUDIO-19004), and the texture slots follow
    // that. The Mask-only cutoff row sits between them and is absent in every other mode, which is
    // why these are the Opaque-mode positions.
    constexpr std::size_t kAlphaModeRow = 13;
    constexpr std::size_t kBaseColourMapRow = 14;
    constexpr std::size_t kOcclusionMapRow = 18;
}

// ------------------------------------------------------------------------------------------------
// Texture slots (STUDIO-19002)
// ------------------------------------------------------------------------------------------------

/**
 * @brief The occlusion map the document gained, through the format and out the other side.
 *
 * Additive at `formatVersion` 1: a material written before it existed still loads, and one written
 * with it is still a version-1 file. The pair of assertions is the whole of what "additive" means
 * and it is the pair that a careless bump would break.
 */
CNA_STUDIO_TEST(AMaterialCarriesASeparateOcclusionMapAndOlderOnesStillLoad)
{
    MaterialDocument material;
    material.occlusionTexture = Uuid::generate();

    MaterialDocument reloaded;
    CNA_STUDIO_EXPECT(reloaded.loadFromJson(material.toJson()));
    CNA_STUDIO_EXPECT(reloaded.occlusionTexture == material.occlusionTexture);

    // Still version 1: a bump would make every material this build writes unreadable by the
    // previous one, for one optional texture.
    CNA_STUDIO_EXPECT_EQ(material.toJson()["formatVersion"].asInt(0),
                         MaterialDocument::kFormatVersion);

    // A material written before the field existed reads as having no occlusion map rather than
    // failing, which is what `loadFromJson` keeping its defaults is for.
    JsonValue older = material.toJson();
    older.remove("occlusionTexture");
    MaterialDocument before;
    CNA_STUDIO_EXPECT(before.loadFromJson(older));
    CNA_STUDIO_EXPECT(!before.occlusionTexture.isValid());

    // Unset is absent from the file rather than written as a nil id -- the two mean the same
    // thing and only one of them is noise.
    MaterialDocument plain;
    CNA_STUDIO_EXPECT_EQ(plain.toJson()["occlusionTexture"].asString("absent"),
                         std::string{"absent"});
}

// ------------------------------------------------------------------------------------------------
// Transparency (STUDIO-19004)
// ------------------------------------------------------------------------------------------------

/**
 * @brief The alpha mode round-trips, defaults to glTF's, and is written only when it is not that.
 *
 * Additive at `formatVersion` 1 like the occlusion map: a material written before this existed has
 * no mode and reads as Opaque, which is what every material drew as.
 */
CNA_STUDIO_TEST(AMaterialsAlphaModeSurvivesTheFileAndDefaultsToOpaque)
{
    MaterialDocument material;
    CNA_STUDIO_EXPECT(material.alphaMode == MeshAlphaMode::Opaque);
    CNA_STUDIO_EXPECT(std::fabs(material.alphaCutoff - 0.5f) < 0.001f);

    // Absent from the file at the default, for the reason an unset texture is: a material carrying
    // every field anybody ever looked at makes its diff noise.
    CNA_STUDIO_EXPECT_EQ(material.toJson()["alphaMode"].asString("absent"), std::string{"absent"});
    CNA_STUDIO_EXPECT_EQ(material.toJson()["alphaCutoff"].asString("absent"),
                         std::string{"absent"});

    material.alphaMode = MeshAlphaMode::Mask;
    material.alphaCutoff = 0.25f;

    MaterialDocument reloaded;
    CNA_STUDIO_EXPECT(reloaded.loadFromJson(material.toJson()));
    CNA_STUDIO_EXPECT(reloaded.alphaMode == MeshAlphaMode::Mask);
    CNA_STUDIO_EXPECT(std::fabs(reloaded.alphaCutoff - 0.25f) < 0.001f);

    // Spelt as glTF spells it, because that is where an imported material's answer comes from and
    // a second spelling would be a second vocabulary for one fact.
    CNA_STUDIO_EXPECT_EQ(material.toJson()["alphaMode"].asString(""), std::string{"MASK"});

    // A mode this build does not know is Opaque -- glTF's own rule for an unrecognised value, so a
    // file from a later editor draws solid rather than not at all.
    JsonValue future = material.toJson();
    future.set("alphaMode", JsonValue{std::string{"DITHER"}});
    MaterialDocument unknown;
    CNA_STUDIO_EXPECT(unknown.loadFromJson(future));
    CNA_STUDIO_EXPECT(unknown.alphaMode == MeshAlphaMode::Opaque);

    // And it reaches the renderer's own form, which is what decides the pass a part is drawn in.
    material.alphaMode = MeshAlphaMode::Blend;
    CNA_STUDIO_EXPECT(material.toMeshMaterial().alphaMode == MeshAlphaMode::Blend);
}

// ------------------------------------------------------------------------------------------------
// Renderer capability diagnostics (STUDIO-19008)
// ------------------------------------------------------------------------------------------------

/**
 * @brief The rule on its own: what a material asks for that the effect drawing it cannot give.
 *
 * Studio carries five texture slots and three alpha modes end to end, and the build draws through
 * `BasicEffect`, which samples one texture and has no alpha test. Four of those maps and one of
 * those modes reach the file, the database, the dependency graph and the renderer -- and not the
 * screen. `STUDIO-19002` and `STUDIO-19004` both recorded that in their acceptance entries, which
 * is the right place for a decision and the wrong place for a warning.
 */
CNA_STUDIO_TEST(AMaterialsUnusableFeaturesAreNamedOneByOne)
{
    MaterialDocument plain;

    // A material the effect can draw in full reports nothing, whichever effect it is.
    CNA_STUDIO_EXPECT(studioMaterialCapabilityIssues("BasicEffect", plain).empty());
    CNA_STUDIO_EXPECT(studioMaterialCapabilityIssues("PbrEffect", plain).empty());

    MaterialDocument rich;
    rich.diffuseTexture = Uuid::generate();
    rich.normalTexture = Uuid::generate();
    rich.metallicRoughnessTexture = Uuid::generate();
    rich.emissiveTexture = Uuid::generate();
    rich.occlusionTexture = Uuid::generate();
    rich.alphaMode = MeshAlphaMode::Mask;

    // `PbrEffect` takes all of it, including the occlusion map and glTF's alpha coverage.
    CNA_STUDIO_EXPECT(studioMaterialCapabilityIssues("PbrEffect", rich).empty());

    const std::vector<StudioMaterialCapabilityIssue> issues =
        studioMaterialCapabilityIssues("BasicEffect", rich);

    // Four maps and the mask. The base-colour map is *not* among them: BasicEffect samples one
    // texture and that is the one, which is the difference between "some of this will not draw"
    // and a list a user can act on.
    CNA_STUDIO_EXPECT_EQ(issues.size(), std::size_t{5});

    const auto names = [&issues] {
        std::string joined;
        for (const StudioMaterialCapabilityIssue& issue : issues) { joined += issue.feature + "|"; }
        return joined;
    }();
    CNA_STUDIO_EXPECT(names.find("Normal map") != std::string::npos);
    CNA_STUDIO_EXPECT(names.find("Metallic-roughness map") != std::string::npos);
    CNA_STUDIO_EXPECT(names.find("Emissive map") != std::string::npos);
    CNA_STUDIO_EXPECT(names.find("Occlusion map") != std::string::npos);
    CNA_STUDIO_EXPECT(names.find("Mask alpha") != std::string::npos);
    CNA_STUDIO_EXPECT(names.find("Base Colour") == std::string::npos);

    // Every one says what happens instead, which is the half a user can act on.
    for (const StudioMaterialCapabilityIssue& issue : issues)
    {
        CNA_STUDIO_EXPECT(!issue.detail.empty());
        CNA_STUDIO_EXPECT(issue.detail.size() > issue.feature.size());
    }

    // Blend is not reported: it is the device's blend state rather than the effect's, so it draws
    // correctly on both. A diagnostic that warned about it would be telling the user to change
    // something that works.
    MaterialDocument blended;
    blended.alphaMode = MeshAlphaMode::Blend;
    CNA_STUDIO_EXPECT(studioMaterialCapabilityIssues("BasicEffect", blended).empty());

    // An effect this build does not recognise reports nothing rather than guessing: a headless
    // preview has no device, and a CNA that grows a third effect should make Studio quiet rather
    // than wrong.
    CNA_STUDIO_EXPECT(studioMaterialCapabilityIssues("", rich).empty());
    CNA_STUDIO_EXPECT(studioMaterialCapabilityIssues("none", rich).empty());
    CNA_STUDIO_EXPECT(studioMaterialCapabilityIssues("SomeFutureEffect", rich).empty());
}

// ------------------------------------------------------------------------------------------------
// Material preview (STUDIO-19007)
// ------------------------------------------------------------------------------------------------

namespace
{
    /** @brief The RGBA of one pixel of a preview. */
    struct PreviewPixel
    {
        int r = 0;
        int g = 0;
        int b = 0;
        int a = 0;
    };

    [[nodiscard]] PreviewPixel pixelAt(const StudioThumbnail& image, std::uint32_t x,
                                       std::uint32_t y)
    {
        const std::size_t offset = (static_cast<std::size_t>(y) * image.width + x) * 4u;
        if (offset + 3 >= image.pixels.size()) { return {}; }
        return PreviewPixel{int{image.pixels[offset]}, int{image.pixels[offset + 1]},
                            int{image.pixels[offset + 2]}, int{image.pixels[offset + 3]}};
    }

    /** @brief The brightest pixel's total, which is where a highlight lands. */
    [[nodiscard]] int brightestTotal(const StudioThumbnail& image)
    {
        int best = 0;
        for (std::size_t offset = 0; offset + 3 < image.pixels.size(); offset += 4)
        {
            if (image.pixels[offset + 3] == 0) { continue; }
            const int total = int{image.pixels[offset]} + int{image.pixels[offset + 1]}
                              + int{image.pixels[offset + 2]};
            best = std::max(best, total);
        }
        return best;
    }
}

/**
 * @brief A material previews as a sphere with transparent corners, not a square of colour.
 *
 * A `.cnamaterial` in the Content Browser was a generic icon, so a folder of forty materials was
 * forty identical rows told apart only by name -- which is the one thing about a material a user
 * did not derive from how it looks.
 */
CNA_STUDIO_TEST(AMaterialPreviewsAsASphereWithNothingInTheCorners)
{
    MaterialDocument material;
    material.diffuseColor = StudioVector3{0.85f, 0.2f, 0.2f};

    const StudioThumbnail preview = studioRenderMaterialPreview(material, 64);
    CNA_STUDIO_EXPECT_EQ(preview.width, std::uint32_t{64});
    CNA_STUDIO_EXPECT_EQ(preview.height, std::uint32_t{64});
    CNA_STUDIO_EXPECT_EQ(preview.pixels.size(), std::size_t{64 * 64 * 4});

    // Transparent rather than a colour: the browser's card is whatever the theme says, and a
    // thumbnail with its own grey corners would be a grey square in the light theme and a
    // different grey square in the dark one.
    CNA_STUDIO_EXPECT_EQ(pixelAt(preview, 0, 0).a, 0);
    CNA_STUDIO_EXPECT_EQ(pixelAt(preview, 63, 0).a, 0);
    CNA_STUDIO_EXPECT_EQ(pixelAt(preview, 0, 63).a, 0);
    CNA_STUDIO_EXPECT_EQ(pixelAt(preview, 63, 63).a, 0);

    // And the middle is the material: opaque, and the colour it was given rather than a grey.
    const PreviewPixel centre = pixelAt(preview, 32, 32);
    CNA_STUDIO_EXPECT_EQ(centre.a, 255);
    CNA_STUDIO_EXPECT(centre.r > centre.g);
    CNA_STUDIO_EXPECT(centre.r > centre.b);

    // The rim is antialiased rather than a staircase: somewhere on the silhouette there is a
    // pixel that is neither fully inside nor fully outside. Asserted because the coverage term is
    // the only thing that produces one -- the early-out that skips pixels beyond the sphere
    // already makes the *corners* transparent, so without this the two are redundant and the
    // antialiasing could be removed with nothing noticing.
    bool partial = false;
    for (std::size_t offset = 3; offset < preview.pixels.size(); offset += 4)
    {
        const int alpha = int{preview.pixels[offset]};
        if (alpha > 0 && alpha < 255) { partial = true; }
    }
    CNA_STUDIO_EXPECT(partial);

    // An empty request is an empty image rather than a crash or a one-pixel one.
    CNA_STUDIO_EXPECT(studioRenderMaterialPreview(material, 0).isEmpty());
}

/**
 * @brief The preview shows the parameters, which is the only reason to render one.
 *
 * Each case is a pair that differs in one parameter, because "the sphere is lit" is a claim a
 * constant-colour disc satisfies. What a thumbnail has to do is let a user tell two materials
 * apart at a glance, and these are the four ways this format can differ.
 */
CNA_STUDIO_TEST(AMaterialPreviewShowsRoughnessMetalnessAndEmission)
{
    MaterialDocument smooth;
    smooth.diffuseColor = StudioVector3{0.5f, 0.5f, 0.5f};
    smooth.roughness = 0.05f;

    MaterialDocument rough = smooth;
    rough.roughness = 1.0f;

    // A smooth surface concentrates its highlight, so its brightest pixel is brighter than a
    // matte one's -- which is what a user reads "shiny" from.
    CNA_STUDIO_EXPECT(brightestTotal(studioRenderMaterialPreview(smooth, 64))
                      > brightestTotal(studioRenderMaterialPreview(rough, 64)));

    // A metal reflects its own colour and a dielectric reflects white, which is the one line of
    // the PBR model that survives the trip to Blinn-Phong. On a red material the difference is
    // visible in the highlight's *hue*, not its brightness.
    MaterialDocument metal;
    metal.diffuseColor = StudioVector3{0.8f, 0.1f, 0.1f};
    metal.metallic = 1.0f;
    metal.roughness = 0.1f;

    MaterialDocument dielectric = metal;
    dielectric.metallic = 0.0f;

    const StudioThumbnail metalImage = studioRenderMaterialPreview(metal, 64);
    const StudioThumbnail plasticImage = studioRenderMaterialPreview(dielectric, 64);

    // The defining difference, asserted as brightness rather than as hue. A metal's reflectance
    // *is* its base colour -- 0.8 here -- while a dielectric's is 0.04, so the metal reflects
    // twenty times as much light and its highlight is far brighter.
    //
    // Two earlier drafts of this case read the blue channel at the brightest pixel, and both were
    // wrong: the first had the sign backwards, because a red metal reflects more blue than a
    // dielectric's near-colourless 0.04, not less; and the core of the highlight saturates on
    // both, so a single pixel says nothing either way.
    CNA_STUDIO_EXPECT(brightestTotal(metalImage) > brightestTotal(plasticImage));

    // Emission lifts the *unlit* side, which is the half of a sphere nothing else reaches.
    MaterialDocument dark;
    dark.diffuseColor = StudioVector3{0.1f, 0.1f, 0.1f};

    MaterialDocument glowing = dark;
    glowing.emissiveColor = StudioVector3{0.0f, 0.6f, 0.0f};

    const StudioThumbnail darkImage = studioRenderMaterialPreview(dark, 64);
    const StudioThumbnail glowImage = studioRenderMaterialPreview(glowing, 64);

    // The far corner of the lit sphere, away from the key light: bottom-right, since the light is
    // up and to the left.
    CNA_STUDIO_EXPECT(pixelAt(glowImage, 42, 42).g > pixelAt(darkImage, 42, 42).g + 40);
}

/** @brief A see-through material previews see-through, which a flat swatch cannot show at all. */
CNA_STUDIO_TEST(ABlendedMaterialPreviewsAsATransparentSphere)
{
    MaterialDocument glass;
    glass.diffuseColor = StudioVector3{0.6f, 0.7f, 0.9f};
    glass.alphaMode = MeshAlphaMode::Blend;
    glass.alpha = 0.3f;

    const StudioThumbnail preview = studioRenderMaterialPreview(glass, 64);
    const PreviewPixel centre = pixelAt(preview, 32, 32);
    CNA_STUDIO_EXPECT(centre.a > 0);
    CNA_STUDIO_EXPECT(centre.a < 128);

    // An opaque material with the same alpha *factor* is solid: the mode is what decides, not the
    // number, which is the same rule the renderer follows (`plan.md` STUDIO-19004).
    MaterialDocument solid = glass;
    solid.alphaMode = MeshAlphaMode::Opaque;
    CNA_STUDIO_EXPECT_EQ(pixelAt(studioRenderMaterialPreview(solid, 64), 32, 32).a, 255);

    // And a masked one too: a cut-out is solid everywhere its map keeps, and the preview has no
    // map to cut against.
    MaterialDocument masked = glass;
    masked.alphaMode = MeshAlphaMode::Mask;
    CNA_STUDIO_EXPECT_EQ(pixelAt(studioRenderMaterialPreview(masked, 64), 32, 32).a, 255);
}

// ------------------------------------------------------------------------------------------------
// Live preview (STUDIO-19006)
// ------------------------------------------------------------------------------------------------

// ------------------------------------------------------------------------------------------------
// Material instances (STUDIO-19005)
// ------------------------------------------------------------------------------------------------

/**
 * @brief An instance states only what it changes, and the file is the evidence.
 *
 * The whole design in one case. `ED-300` forbids an override list kept *beside* the values,
 * because the two can disagree and the disagreement shows up as a property reverting to something
 * the user never chose. Here the values a material does not state are **absent from its file**, so
 * there is no second description to drift: the keys are the override set.
 */
CNA_STUDIO_TEST(AnInstanceWritesOnlyTheParametersItStates)
{
    const Uuid parentId = Uuid::generate();

    MaterialDocument instance;
    instance.parent = parentId;
    instance.name = "Crate Variant";
    instance.roughness = 0.2f;
    instance.overridden.insert("roughness");

    const JsonValue json = instance.toJson();

    // Its own identity and the one parameter it states, and nothing else.
    CNA_STUDIO_EXPECT_EQ(json["parent"].asString(""), parentId.toString());
    CNA_STUDIO_EXPECT_EQ(json["name"].asString(""), std::string{"Crate Variant"});
    CNA_STUDIO_EXPECT(json.contains("roughness"));
    CNA_STUDIO_EXPECT(!json.contains("metallic"));
    CNA_STUDIO_EXPECT(!json.contains("diffuseColor"));
    CNA_STUDIO_EXPECT(!json.contains("alpha"));

    // Read back, the keys *are* the override set -- nothing else records it.
    MaterialDocument reloaded;
    CNA_STUDIO_EXPECT(reloaded.loadFromJson(json));
    CNA_STUDIO_EXPECT(reloaded.parent == parentId);
    CNA_STUDIO_EXPECT_EQ(reloaded.overridden.size(), std::size_t{1});
    CNA_STUDIO_EXPECT(reloaded.overridden.count("roughness") == 1);

    // A material of its own is untouched by any of this: it writes everything, exactly as it did
    // before instances existed, so every material already in a project still round-trips.
    MaterialDocument own;
    own.diffuseColor = StudioVector3{0.4f, 0.5f, 0.6f};
    const JsonValue ownJson = own.toJson();
    CNA_STUDIO_EXPECT(!ownJson.contains("parent"));
    CNA_STUDIO_EXPECT(ownJson.contains("diffuseColor"));
    CNA_STUDIO_EXPECT(ownJson.contains("metallic"));

    // And an instance that overrides a slot *to nothing* -- "this variant has no normal map" --
    // writes the key empty rather than omitting it, which is the one place a nil id and an absent
    // one have to mean different things.
    MaterialDocument cleared;
    cleared.parent = parentId;
    cleared.overridden.insert("normalTexture");
    CNA_STUDIO_EXPECT(cleared.toJson().contains("normalTexture"));
    CNA_STUDIO_EXPECT_EQ(cleared.toJson()["normalTexture"].asString("missing"), std::string{});
}

/** @brief A parameter belongs to the nearest ancestor that states it. */
CNA_STUDIO_TEST(AnInstanceResolvesToItsParentsValuesWithItsOwnOverTheTop)
{
    ScopedProject project{"inherit"};

    StudioContext context;
    context.getAssets().setProjectRoot(project.root());

    const auto add = [&](const std::string& path, const MaterialDocument& document) {
        project.write(path, Json::write(document.toJson(), true));
        AssetRecord record;
        record.id = Uuid::generate();
        record.sourcePath = path;
        record.type = AssetType::Material;
        const Uuid id = record.id;
        CNA_STUDIO_EXPECT(context.getAssets().add(std::move(record)));
        return id;
    };

    MaterialDocument root;
    root.name = "Crate";
    root.diffuseColor = StudioVector3{0.8f, 0.6f, 0.3f};
    root.roughness = 0.9f;
    root.metallic = 0.1f;
    const Uuid rootId = add("Assets/Crate.cnamaterial", root);

    // A middle level that changes one thing, to prove the walk is a chain rather than one step.
    MaterialDocument middle;
    middle.name = "Crate Wet";
    middle.parent = rootId;
    middle.roughness = 0.3f;
    middle.overridden.insert("roughness");
    const Uuid middleId = add("Assets/CrateWet.cnamaterial", middle);

    MaterialDocument leaf;
    leaf.name = "Crate Wet Red";
    leaf.parent = middleId;
    leaf.diffuseColor = StudioVector3{0.9f, 0.1f, 0.1f};
    leaf.overridden.insert("diffuseColor");
    const Uuid leafId = add("Assets/CrateWetRed.cnamaterial", leaf);

    MaterialDocument resolved;
    CNA_STUDIO_EXPECT(resolveMaterialDocument(context.getAssets(), leafId, resolved)
                      == MaterialResolveProblem::None);

    // Its own where it states one, the nearest ancestor's otherwise.
    CNA_STUDIO_EXPECT(std::fabs(resolved.diffuseColor.x - 0.9f) < 0.001f);
    CNA_STUDIO_EXPECT(std::fabs(resolved.roughness - 0.3f) < 0.001f);
    CNA_STUDIO_EXPECT(std::fabs(resolved.metallic - 0.1f) < 0.001f);

    // Still itself: the resolved document carries the leaf's name, parent and override set, not
    // the root's, because it is that material drawn with what it inherits filled in.
    CNA_STUDIO_EXPECT_EQ(resolved.name, std::string{"Crate Wet Red"});
    CNA_STUDIO_EXPECT(resolved.parent == middleId);
    CNA_STUDIO_EXPECT_EQ(resolved.overridden.size(), std::size_t{1});

    // Editing the parent moves every instance that does not state the parameter, which is the
    // entire reason to have instances at all.
    MaterialDocument recoloured = root;
    recoloured.diffuseColor = StudioVector3{0.1f, 0.1f, 0.8f};
    recoloured.metallic = 0.7f;
    project.write("Assets/Crate.cnamaterial", Json::write(recoloured.toJson(), true));

    MaterialDocument followed;
    CNA_STUDIO_EXPECT(resolveMaterialDocument(context.getAssets(), leafId, followed)
                      == MaterialResolveProblem::None);
    CNA_STUDIO_EXPECT(std::fabs(followed.metallic - 0.7f) < 0.001f);

    // But not the one it does state: the leaf is still red.
    CNA_STUDIO_EXPECT(std::fabs(followed.diffuseColor.x - 0.9f) < 0.001f);
}

/** @brief A chain that comes back to itself is reported, not walked. */
CNA_STUDIO_TEST(ACircularParentChainIsReportedAndStillDrawsSomething)
{
    ScopedProject project{"cycle"};

    StudioContext context;
    context.getAssets().setProjectRoot(project.root());

    const Uuid firstId = Uuid::generate();
    const Uuid secondId = Uuid::generate();

    const auto add = [&](const Uuid& id, const std::string& path,
                         const MaterialDocument& document) {
        project.write(path, Json::write(document.toJson(), true));
        AssetRecord record;
        record.id = id;
        record.sourcePath = path;
        record.type = AssetType::Material;
        CNA_STUDIO_EXPECT(context.getAssets().add(std::move(record)));
    };

    MaterialDocument first;
    first.name = "First";
    first.parent = secondId;
    first.diffuseColor = StudioVector3{0.9f, 0.2f, 0.2f};
    first.overridden.insert("diffuseColor");
    add(firstId, "Assets/First.cnamaterial", first);

    MaterialDocument second;
    second.name = "Second";
    second.parent = firstId;
    second.roughness = 0.25f;
    second.overridden.insert("roughness");
    add(secondId, "Assets/Second.cnamaterial", second);

    MaterialDocument resolved;
    CNA_STUDIO_EXPECT(resolveMaterialDocument(context.getAssets(), firstId, resolved)
                      == MaterialResolveProblem::Cycle);

    // Resolved as far as the repeat rather than abandoned: a user with a loop needs to see a
    // material while they fix it, and both levels' parameters are known.
    CNA_STUDIO_EXPECT_EQ(resolved.name, std::string{"First"});
    CNA_STUDIO_EXPECT(std::fabs(resolved.diffuseColor.x - 0.9f) < 0.001f);
    CNA_STUDIO_EXPECT(std::fabs(resolved.roughness - 0.25f) < 0.001f);

    // And the link that would close it is refused before it is written, which is why a user
    // cannot reach this state through the editor at all.
    CNA_STUDIO_EXPECT(studioMaterialChainWouldLoop(context.getAssets(), firstId, secondId));
    CNA_STUDIO_EXPECT(studioMaterialChainWouldLoop(context.getAssets(), firstId, firstId));

    // A material that is nobody's ancestor is a fine parent.
    MaterialDocument loose;
    loose.name = "Loose";
    const Uuid looseId = Uuid::generate();
    add(looseId, "Assets/Loose.cnamaterial", loose);
    CNA_STUDIO_EXPECT(!studioMaterialChainWouldLoop(context.getAssets(), firstId, looseId));
}

