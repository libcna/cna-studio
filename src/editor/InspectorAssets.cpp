// SPDX-License-Identifier: MS-PL
//
// What the Inspector shows of assets, prefabs and the scene itself.
#include "Inspector.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>

#include <CNAUI/scene/control/Button.hpp>
#include <CNAUI/scene/control/Label.hpp>
#include <CNAUI/scene/control/Tooltip.hpp>
#include <CNAUI/scene/image/ImageView.hpp>
#include <CNAUI/scene/input/MouseEvent.hpp>
#include <CNAUI/scene/layout/Pane.hpp>
#include <CNAUI/scene/shape/Rectangle.hpp>

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Assets/AssetImporters.hpp"
#include "CNA/Studio/Assets/AudioImport.hpp"
#include "CNA/Studio/Assets/EnvironmentMapDocument.hpp"
#include "CNA/Studio/Assets/ImageDecode.hpp"
#include "CNA/Studio/Assets/MaterialDocument.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/Scene/Tilemap.hpp"
#include "Widgets.hpp"

namespace CNA::Studio::Editor
{
    using namespace cnaui;
    using namespace cnaui::scene::control;
    using scene::layout::HBox;
    using scene::layout::VBox;

    namespace
    {
        constexpr double kPaletteWidth = 300.0;  ///< As wide as the Inspector usually has room for.

        StudioColor colourOf(const StudioVector3& v)
        {
            const auto channel = [](float part) { return static_cast<std::uint8_t>(std::lround(std::clamp(part, 0.0f, 1.0f) * 255.0f)); };
            return {channel(v.x), channel(v.y), channel(v.z), 255};
        }
        StudioVector3 vectorOf(const StudioColor& c) { return {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f}; }

        PropertyDescriptor describe(std::string name, std::string display, PropertyType type, PropertyValue value, std::string tip, double low = 0.0, double high = 0.0)
        {
            PropertyDescriptor property;
            property.name = std::move(name);
            property.displayName = std::move(display);
            property.type = type;
            property.defaultValue = std::move(value);
            property.tooltip = std::move(tip);
            property.minimum = low;
            property.maximum = high;
            return property;
        }

        std::string studioDescribeByteSize(std::uint64_t bytes)
        {
            constexpr const char* kUnits[] = {"B", "KB", "MB", "GB"};
            double value = static_cast<double>(bytes);
            std::size_t unit = 0;
            for (; value >= 1024.0 && unit + 1 < std::size(kUnits); ++unit) { value /= 1024.0; }
            char text[32];
            std::snprintf(text, sizeof(text), unit > 0 && value < 10.0 ? "%.1f %s" : "%.0f %s", value, kUnits[unit]);
            return text;
        }

        std::string nameOf(const PrefabOverride& one)
        {
            switch (one.kind)
            {
                case PrefabOverride::Kind::AddedEntity: return one.entityName + " (added)";
                case PrefabOverride::Kind::RemovedEntity: return one.entityName + " (removed)";
                case PrefabOverride::Kind::Property: break;
            }
            return one.entityName + "." + one.propertyName;
        }

        PropertyValue settingOf(const AssetRecord& asset, const PropertyDescriptor& property)
        {
            const JsonValue& stored = asset.importerSettings[property.name];
            return stored.isNull() ? property.defaultValue : propertyValueFromJson(stored, property);
        }
        bool isSettingShown(const AssetRecord& asset, const ComponentDescriptor& importer, const PropertyDescriptor& property)
        {
            // 1.0 recorded these for a build of content that never came. The files keep them; no game asks for them.
            constexpr std::string_view kUnused[] = {"outputFormat", "srgbRead", "premultiplyAlpha", "loadIntoMemory"};
            if (std::ranges::find(kUnused, property.name) != std::end(kUnused)) { return false; }
            const PropertyDescriptor* other = property.appliesWhen.isAlways() ? nullptr : importer.findProperty(property.appliesWhen.property);
            if (other == nullptr) { return true; }
            const PropertyValue value = settingOf(asset, *other);
            return studioPropertyConditionMet(property, &value);
        }

        /** @brief A field of a material, named as the file names it. */
        struct MaterialField
        {
            PropertyDescriptor property;
            std::function<PropertyValue(const MaterialDocument&)> get;
            std::function<void(MaterialDocument&, const PropertyValue&)> set;
        };

        const std::vector<MaterialField>& materialFields()
        {
            static const std::vector<MaterialField> fields = [] {
                const MaterialDocument fresh;
                std::vector<MaterialField> made;
                const auto add = [&](PropertyDescriptor property, auto get, auto set) {
                    property.defaultValue = get(fresh);
                    made.push_back({std::move(property), get, set});
                };
                const auto colour = [&](const char* name, const char* display, StudioVector3 MaterialDocument::* member, const char* tip) {
                    add(describe(name, display, PropertyType::Color, {}, tip), [member](const MaterialDocument& m) { return PropertyValue{colourOf(m.*member)}; },
                        [member](MaterialDocument& m, const PropertyValue& v) { m.*member = vectorOf(v.get<StudioColor>()); });
                };
                const auto number = [&](const char* name, const char* display, float MaterialDocument::* member, const char* tip) {
                    add(describe(name, display, PropertyType::Float, {}, tip, 0.0, 1.0), [member](const MaterialDocument& m) { return PropertyValue{m.*member}; },
                        [member](MaterialDocument& m, const PropertyValue& v) { m.*member = v.get<float>(); });
                };
                const auto texture = [&](const char* name, const char* display, Uuid MaterialDocument::* member, const char* tip) {
                    PropertyDescriptor property = describe(name, display, PropertyType::AssetReference, {}, tip);
                    property.assetType = toString(AssetType::Texture2D);
                    add(std::move(property), [member](const MaterialDocument& m) { return PropertyValue{PropertyValue::AssetReference{m.*member}}; },
                        [member](MaterialDocument& m, const PropertyValue& v) { m.*member = v.get<PropertyValue::AssetReference>().id; });
                };
                colour("diffuseColor", "Base Colour", &MaterialDocument::diffuseColor, "Multiplied with the base colour map.");
                texture("diffuseTexture", "Base Colour Map", &MaterialDocument::diffuseTexture, "The picture on the surface.");
                number("metallic", "Metallic", &MaterialDocument::metallic, "0 for plastic, wood or stone; 1 for metal.");
                number("roughness", "Roughness", &MaterialDocument::roughness, "0 is a mirror, 1 is chalk.");
                texture("metallicRoughnessTexture", "Metal/Rough Map", &MaterialDocument::metallicRoughnessTexture, "Roughness in green, metallic in blue.");
                texture("normalTexture", "Normal Map", &MaterialDocument::normalTexture, "Fine relief without more triangles.");
                texture("occlusionTexture", "Occlusion Map", &MaterialDocument::occlusionTexture, "Less light in corners, in red.");
                colour("emissiveColor", "Emissive", &MaterialDocument::emissiveColor, "Light of its own. Multiplied with the emissive map.");
                texture("emissiveTexture", "Emissive Map", &MaterialDocument::emissiveTexture, "Where the surface glows.");
                PropertyDescriptor mode = describe("alphaMode", "Alpha Mode", PropertyType::Enum, {}, "Opaque ignores alpha, Mask cuts holes, Blend is see-through.");
                mode.enumOptions = {"Opaque", "Mask", "Blend"};
                add(std::move(mode), [](const MaterialDocument& m) { return PropertyValue{PropertyValue::EnumValue{m.alphaMode == MeshAlphaMode::Mask ? "Mask" : m.alphaMode == MeshAlphaMode::Blend ? "Blend" : "Opaque"}}; },
                    [](MaterialDocument& m, const PropertyValue& v) {
                        const std::string& name = v.get<PropertyValue::EnumValue>().name;
                        m.alphaMode = name == "Mask" ? MeshAlphaMode::Mask : name == "Blend" ? MeshAlphaMode::Blend : MeshAlphaMode::Opaque;
                    });
                number("alpha", "Alpha", &MaterialDocument::alpha, "For Blend: 0 cannot be seen.");
                number("alphaCutoff", "Alpha Cutoff", &MaterialDocument::alphaCutoff, "For Mask: what has less alpha is a hole.");
                add(describe("doubleSided", "Double Sided", PropertyType::Boolean, {}, "Seen from behind as well: a leaf, a flag, a pane, a fence."),
                    [](const MaterialDocument& m) { return PropertyValue{m.doubleSided}; }, [](MaterialDocument& m, const PropertyValue& v) { m.doubleSided = v.get<bool>(); });
                return made;
            }();
            return fields;
        }
    }

    std::string Inspector::assetSignature() const
    {
        const StudioContext& studio = session_.studio();
        const AssetRecord* asset = studio.getAssets().find(studio.getSelectedAsset());
        if (asset == nullptr) { return "scene"; }
        std::string text = asset->id.toString() + asset->sourcePath + (asset->sourcePresent ? "+" : "-") + std::to_string(asset->sourceSize) + "/" + std::to_string(studio.getAssets().getAll().size());
        MaterialDocument material;
        if (asset->type == AssetType::Material)
        {
            text += std::to_string(static_cast<int>(loadMaterialDocument(studio.getAssets(), asset->id, material))) + material.parent.toString();
        }
        EnvironmentMapDocument sky;
        if (asset->type == AssetType::EnvironmentMap) { text += std::to_string(static_cast<int>(loadEnvironmentMapDocument(studio.getAssets(), asset->id, sky))) + sky.panorama.toString(); }
        if (const ComponentDescriptor* importer = studio.getImporterRegistry().find(asset->importerId))
        {
            for (const PropertyDescriptor& property : importer->properties) { text += isSettingShown(*asset, *importer, property) ? "+" : "-"; }
        }
        return text;
    }

    std::shared_ptr<VBox> Inspector::addSection(const std::string& title)
    {
        auto name = styled(std::make_shared<Label>(title), "component-title");
        auto header = styled(std::make_shared<HBox>(4, name), "component-header");
        auto body = styled(std::make_shared<VBox>(4), "component-body");
        content_->getChildren().addAll(header, body);
        return body;
    }

    void Inspector::addHint(VBox& body, const std::string& text, bool problem)
    {
        auto label = styled(std::make_shared<Label>(text), problem ? "problem" : "hint");
        label->setWrapText(true);
        body.getChildren().add(label);
    }

    void Inspector::buildPalette(const Uuid& entity, VBox& body)
    {
        struct Sheet
        {
            std::string key;
            int tileWidth = 0, tileHeight = 0, columns = 0, rows = 0;
            double zoom = 1.0;
            std::shared_ptr<scene::shape::Rectangle> mark;
        };
        auto sheet = std::make_shared<Sheet>();
        auto holder = std::make_shared<VBox>(4);
        body.getChildren().add(holder);

        // Made anew when the sheet or the size of its tiles is another.
        rows_.push_back([this, entity, sheet, raw = holder.get()] {
            const StudioEntity* found = session_.scene().findEntity(entity);
            const StudioComponent* map = found != nullptr ? found->findComponent(BuiltinComponentIds::kTilemap) : nullptr;
            if (map == nullptr) { return; }
            const ComponentDescriptor* type = session_.studio().getComponentRegistry().find(BuiltinComponentIds::kTilemap);
            const auto number = [&](const char* name) { return static_cast<int>(map->getPropertyOrDefault(name, type).get<std::int64_t>()); };
            const Uuid image = map->getPropertyOrDefault(TilemapKeys::kTileSet, type).get<PropertyValue::AssetReference>().id;
            const std::string key = image.toString() + "/" + std::to_string(number(TilemapKeys::kTileWidth)) + "/" + std::to_string(number(TilemapKeys::kTileHeight)) + "/"
                                    + std::to_string(number(TilemapKeys::kSheetColumns)) + "/" + std::to_string(session_.assetRevision());
            if (key == sheet->key) { return; }
            *sheet = {};
            sheet->key = key;
            raw->getChildren().clear();
            const AssetRecord* asset = session_.studio().getAssets().find(image);
            if (asset == nullptr) { addHint(*raw, "Choose a tile set, then paint in the 2D view."); return; }
            const StudioDecodedImage picture = studioDecodeImageFile(session_.studio().getAssets().resolvePath(asset->sourcePath)).image;
            sheet->tileWidth = number(TilemapKeys::kTileWidth);
            sheet->tileHeight = number(TilemapKeys::kTileHeight);
            sheet->columns = number(TilemapKeys::kSheetColumns);
            if (picture.isEmpty() || sheet->tileWidth <= 0 || sheet->tileHeight <= 0 || sheet->columns <= 0) { addHint(*raw, "The tile set cannot be shown.", true); return; }
            sheet->rows = static_cast<int>(picture.height) / sheet->tileHeight;

            auto view = std::make_shared<scene::image::ImageView>(std::make_shared<scene::image::Image>(static_cast<int>(picture.width), static_cast<int>(picture.height), picture.pixels));
            sheet->zoom = std::min(kPaletteWidth / static_cast<double>(picture.width), 4.0);
            view->setFitWidth(picture.width * sheet->zoom);
            view->setFitHeight(picture.height * sheet->zoom);
            view->setSmooth(false);
            sheet->mark = std::make_shared<scene::shape::Rectangle>();
            sheet->mark->setFill(nullptr);
            sheet->mark->setStroke(scene::paint::Color::WHITE);
            sheet->mark->setStrokeWidth(2);
            sheet->mark->setMouseTransparent(true);
            sheet->mark->setManaged(false);
            auto pane = std::make_shared<scene::layout::Pane>(view, sheet->mark);
            pane->setId("tile-palette");
            pane->setMaxWidth(scene::layout::Region::USE_PREF_SIZE);
            pane->setOnMousePressed([this, sheet](scene::input::MouseEvent& event) {
                const int column = static_cast<int>(event.getX() / (sheet->tileWidth * sheet->zoom)), row = static_cast<int>(event.getY() / (sheet->tileHeight * sheet->zoom));
                if (column >= 0 && column < sheet->columns && row >= 0 && row < sheet->rows && onTile) { onTile(static_cast<std::int64_t>(row) * sheet->columns + column); }
                event.consume();
            });
            raw->getChildren().add(pane);
            addHint(*raw, "Drag in the 2D view to paint. Ctrl erases, Shift fills a rectangle, Alt takes a tile.");
        });
        showBrush_ = [this, sheet] {
            if (sheet->mark == nullptr || !brush) { return; }
            const std::int64_t tile = brush();
            const double width = sheet->tileWidth * sheet->zoom, height = sheet->tileHeight * sheet->zoom;
            sheet->mark->setX(static_cast<double>(tile % sheet->columns) * width);
            sheet->mark->setY(static_cast<double>(tile / sheet->columns) * height);
            sheet->mark->setWidth(width);
            sheet->mark->setHeight(height);
            sheet->mark->setVisible(tile >= 0 && tile / sheet->columns < sheet->rows);
        };
    }

    void Inspector::buildScene()
    {
        addHint(*content_, "Nothing is selected.");
        if (!session_.studio().hasProject() && session_.studio().getScenePath().empty()) { return; }
        const auto body = addSection("Scene Environment");
        const SceneEnvironment fresh;
        const auto add = [&](PropertyDescriptor property, auto member) {
            using Value = std::remove_cvref_t<decltype(fresh.*member)>;
            property.defaultValue = PropertyValue{fresh.*member};
            addProperty(*body, property, "scene/" + property.name,
                        [this, member, name = property.displayName](PropertyValue value, bool interaction) {
                            if (*showing_) { return; }
                            SceneEnvironment next = session_.scene().getEnvironment();
                            next.*member = value.get<Value>();
                            session_.execute(std::make_unique<SetSceneEnvironmentCommand>(session_.studio().getScene(), next, name), interaction);
                        },
                        [this, member] { return std::optional<PropertyValue>{PropertyValue{session_.scene().getEnvironment().*member}}; });
        };
        add(describe("ambientColor", "Ambient Light", PropertyType::Color, {}, "Light that comes from everywhere."), &SceneEnvironment::ambientColor);
        const auto reference = [&](PropertyDescriptor property) {
            property.assetType = toString(AssetType::EnvironmentMap);
            property.defaultValue = PropertyValue::AssetReference{};
            addProperty(*body, property, "scene/" + property.name,
                        [this](PropertyValue value, bool interaction) {
                            if (*showing_) { return; }
                            SceneEnvironment next = session_.scene().getEnvironment();
                            next.environmentMap = value.get<PropertyValue::AssetReference>().id;
                            session_.execute(std::make_unique<SetSceneEnvironmentCommand>(session_.studio().getScene(), next, "Sky"), interaction);
                        },
                        [this] { return std::optional<PropertyValue>{PropertyValue{PropertyValue::AssetReference{session_.scene().getEnvironment().environmentMap}}}; });
        };
        reference(describe("environmentMap", "Sky", PropertyType::AssetReference, {}, "An environment map: a picture of all that is around. \"Make a Sky of It\" in a picture's menu makes one."));
        add(describe("showSky", "Show the Sky", PropertyType::Boolean, {}, "Behind everything, for cameras with perspective."), &SceneEnvironment::showSky);
        add(describe("lightFromEnvironment", "Lit by the Sky", PropertyType::Boolean, {}, "In place of the ambient light. Smooth and metallic things reflect it."), &SceneEnvironment::lightFromEnvironment);
        add(describe("environmentIntensity", "Sky Brightness", PropertyType::Float, {}, "Of the sky and of its light.", 0.0, 8.0), &SceneEnvironment::environmentIntensity);
        add(describe("environmentYaw", "Sky Turned By", PropertyType::Float, {}, "Degrees about the vertical.", -360.0, 360.0), &SceneEnvironment::environmentYaw);
        add(describe("fogEnabled", "Fog", PropertyType::Boolean, {}, "Far things fade into a colour."), &SceneEnvironment::fogEnabled);
        add(describe("fogColor", "Fog Colour", PropertyType::Color, {}, "What they fade into."), &SceneEnvironment::fogColor);
        add(describe("fogStart", "Fog Start", PropertyType::Float, {}, "How far from the camera the fog begins."), &SceneEnvironment::fogStart);
        add(describe("fogEnd", "Fog End", PropertyType::Float, {}, "Where nothing else is seen any more."), &SceneEnvironment::fogEnd);
        add(describe("fogFromSky", "Fog from the Sky", PropertyType::Float, {}, "How much of its colour is that of the sky behind what fades: 1 for hills that fade into a sunset.", 0.0, 1.0), &SceneEnvironment::fogFromSky);
        add(describe("shadowDistance", "Shadow Distance", PropertyType::Float, {}, "How far round the camera there are shadows, in a scene too large for one shadow map. 0 for all of it.", 0.0, 1000.0), &SceneEnvironment::shadowDistance);
        add(describe("lightsPerSurface", "Lamps per Surface", PropertyType::Integer, {}, "How many point and spot lights reach one part of a model. Each beyond the first draws it once more.", 1.0, 16.0), &SceneEnvironment::lightsPerSurface);
        add(describe("glow", "Glow", PropertyType::Float, {}, "Multiplies the light that materials give off: 0 for the windows of a city by day.", 0.0, 16.0), &SceneEnvironment::glow);
        add(describe("wetness", "Wetness", PropertyType::Float, {}, "How wet the ground is: what lies flat gets darker and reflects lamps and sky. 0 is dry.", 0.0, 1.0), &SceneEnvironment::wetness);
        add(describe("gravityScale", "Gravity", PropertyType::Float, {}, "Of what a scene has by itself. 0 is space, 0.17 the Moon."), &SceneEnvironment::gravityScale);
    }

    void Inspector::buildPrefab(const StudioEntity& entity)
    {
        const Uuid instance = session_.prefabInstanceOf(entity.getId());
        if (!instance.isValid()) { return; }
        const Uuid asset = getPrefabAssetOf(session_.scene(), instance);
        const AssetRecord* record = session_.studio().getAssets().find(asset);
        const auto body = addSection("Prefab " + (record != nullptr ? std::filesystem::path{record->sourcePath}.stem().string() : std::string{"(missing)"}));
        auto state = styled(std::make_shared<Label>(), "hint");
        state->setId("prefab-state");
        state->setWrapText(true);
        body->getChildren().add(state);
        const auto button = [](const char* text, const char* id, const char* tip, std::function<void()> action) {
            auto made = std::make_shared<Button>(text);
            made->setId(id);
            made->setTooltip(std::make_shared<Tooltip>(tip));
            made->setOnAction([action = std::move(action)](event::ActionEvent&) { action(); });
            return made;
        };
        auto apply = button("Apply", "prefab-apply", "Write what is different here into the prefab", [this, instance] { (void)session_.applyPrefab(instance); });
        auto revert = button("Revert", "prefab-revert", "Make it like the prefab again", [this, instance] { (void)session_.revertPrefab(instance); });
        auto show = button("Select", "prefab-select", "Select the whole instance", [this, instance] { session_.select(instance); });
        show->setVisible(instance != entity.getId());
        body->getChildren().add(std::make_shared<HBox>(6, apply, revert, show));
        rows_.push_back([this, instance, state = state.get(), apply = apply.get(), revert = revert.get()] {
            const std::vector<PrefabOverride> different = session_.prefabOverrides(instance);
            std::string text = different.empty() ? "Like the prefab." : "Different here: ";
            for (std::size_t i = 0; i < different.size() && i < 5; ++i) { text += (i > 0 ? ", " : "") + nameOf(different[i]); }
            if (different.size() > 5) { text += " and " + std::to_string(different.size() - 5) + " more"; }
            state->setText(text);
            apply->setDisable(different.empty());
            revert->setDisable(different.empty());
        });
    }

    void Inspector::buildAsset(const AssetRecord& asset)
    {
        const std::filesystem::path path{asset.sourcePath};
        auto name = styled(std::make_shared<Label>(path.filename().string()), "panel-title");
        name->setId("asset-name");
        content_->getChildren().add(name);
        addHint(*content_, std::string{toString(asset.type)} + " in " + path.parent_path().generic_string());
        if (!asset.sourcePresent) { addHint(*content_, "The file is missing. Put it back, or delete the asset.", true); buildRelink(asset); return; }
        if (asset.type == AssetType::Material) { buildMaterial(asset); }
        else if (asset.type == AssetType::EnvironmentMap) { buildEnvironmentMap(asset); }
        else { buildImportSettings(asset); }
        if (asset.type == AssetType::SoundEffect || asset.type == AssetType::Song)
        {
            buildListen(*content_, [this, id = asset.id] { if (onListen) { onListen(id, 1.0f, 0.0f, 0.0f); } });
        }
        buildFacts(asset);
    }

    void Inspector::buildListen(VBox& body, std::function<void()> how)
    {
        auto play = std::make_shared<Button>("Listen");
        play->setId("listen");
        play->setOnAction([how = std::move(how)](event::ActionEvent&) { how(); });
        auto stop = std::make_shared<Button>("Stop");
        stop->setId("listen-stop");
        stop->setOnAction([this](event::ActionEvent&) { if (onStopListening) { onStopListening(); } });
        body.getChildren().add(std::make_shared<HBox>(4, play, stop));
    }

    void Inspector::buildRelink(const AssetRecord& asset)
    {
        const std::vector<RelinkCandidate> candidates = session_.candidatesFor(asset.id);
        if (candidates.empty()) { return; }
        const auto body = addSection("Use instead");
        for (const RelinkCandidate& candidate : candidates)
        {
            auto button = styled(std::make_shared<Button>(candidate.path), "flat");
            button->setId("relink/" + candidate.path);
            button->setTooltip(std::make_shared<Tooltip>(candidate.reason + (candidate.kind == RelinkCandidate::Kind::UntrackedFile ? ". The asset gets this file." : ". The open scene refers to this asset instead.")));
            button->setOnAction([this, id = asset.id, candidate](event::ActionEvent&) { (void)session_.relink(id, candidate); });
            body->getChildren().add(button);
        }
    }

    void Inspector::buildFacts(const AssetRecord& asset)
    {
        const auto body = addSection("File");
        std::string facts = studioDescribeByteSize(asset.sourceSize);
        const std::string path = session_.studio().getAssets().resolvePath(asset.sourcePath);
        if (asset.type == AssetType::Texture2D)
        {
            if (const std::optional<ImageSize> size = readImageSize(path)) { facts += ", " + std::to_string(size->width) + " x " + std::to_string(size->height) + " pixels"; }
        }
        else if (asset.type == AssetType::SoundEffect || asset.type == AssetType::Song)
        {
            if (const std::optional<StudioAudioDescription> sound = readAudioDescription(path); sound && sound->isMeasured())
            {
                facts += ", " + studioDescribeDuration(sound->durationSeconds) + ", " + std::to_string(sound->sampleRate) + " Hz, " + (sound->channels == 1 ? "mono" : sound->channels == 2 ? "stereo" : std::to_string(sound->channels) + " channels");
            }
        }
        auto shown = styled(std::make_shared<Label>(facts), "hint");
        shown->setId("asset-facts");
        body->getChildren().add(shown);

        const auto list = [this](const std::string& title, const std::string& id, const std::vector<std::pair<std::string, Uuid>>& rows) {
            constexpr std::size_t kShown = 20;
            const auto section = addSection(title + " (" + std::to_string(rows.size()) + ")");
            if (rows.empty()) { addHint(*section, "Nothing."); }
            for (std::size_t i = 0; i < rows.size() && i < kShown; ++i)
            {
                auto row = styled(std::make_shared<Button>(rows[i].first), "flat");
                row->setId(id + "/" + std::to_string(i));
                row->setDisable(!rows[i].second.isValid());
                row->setOnAction([this, target = rows[i].second](event::ActionEvent&) {
                    if (session_.scene().findEntity(target) != nullptr) { session_.select(target); }
                    else { session_.selectAsset(target); }
                });
                section->getChildren().add(row);
            }
            if (rows.size() > kShown) { addHint(*section, "and " + std::to_string(rows.size() - kShown) + " more"); }
        };
        std::vector<std::pair<std::string, Uuid>> by, uses;
        for (const AssetUsage& usage : session_.usesOf(asset.id))
        {
            // An entity of the open scene is shown itself, others by the file they are in.
            const bool here = session_.scene().findEntity(usage.entityId) != nullptr;
            by.emplace_back(usage.describe(), here ? usage.entityId : session_.studio().getAssets().find(usage.holderId) != nullptr ? usage.holderId : Uuid{});
        }
        for (const Uuid& id : session_.usedBy(asset.id))
        {
            const AssetRecord* target = session_.studio().getAssets().find(id);
            uses.emplace_back(target != nullptr ? target->sourcePath : "An asset the project has not got", target != nullptr ? id : Uuid{});
        }
        list("Used by", "used-by", by);
        list("Uses", "uses", uses);
    }

    void Inspector::buildMaterial(const AssetRecord& asset)
    {
        const Uuid id = asset.id;
        const auto body = addSection("Material");
        MaterialDocument stated;
        const MaterialLoadProblem problem = loadMaterialDocument(session_.studio().getAssets(), id, stated);
        if (problem != MaterialLoadProblem::None)
        {
            // Nothing to edit: what would be written holds less than what is there.
            addHint(*body, problem == MaterialLoadProblem::Unreadable ? "The file cannot be opened." : "The file is damaged, or a newer Studio wrote it.", true);
            return;
        }
        const bool inherits = stated.parent.isValid();
        const auto change = [this, id](const std::string& field, bool interaction, const std::function<void(MaterialDocument&)>& edit) {
            MaterialDocument next;
            if (*showing_ || loadMaterialDocument(session_.studio().getAssets(), id, next) != MaterialLoadProblem::None) { return; }
            edit(next);
            session_.setMaterial(id, next, field, interaction);
        };

        PropertyDescriptor parent = describe("parent", "Parent", PropertyType::AssetReference, PropertyValue{PropertyValue::AssetReference{}}, "A material whose values this one has, where it states none.");
        parent.assetType = toString(AssetType::Material);
        addProperty(*body, parent, "material/parent",
                    [this, id, change](PropertyValue value, bool) {
                        const Uuid chosen = value.get<PropertyValue::AssetReference>().id;
                        if (*showing_) { return; }
                        if (chosen == id || (chosen.isValid() && studioMaterialChainWouldLoop(session_.studio().getAssets(), id, chosen)))
                        {
                            session_.studio().log(LogSeverity::Error, "That material already inherits from this one.");
                            seen_ = 0;  // Shows the parent there is.
                            return;
                        }
                        change("parent", false, [&](MaterialDocument& next) {
                            // A material without a parent states everything. What it looks like stays when it gets one.
                            if (!next.parent.isValid() && chosen.isValid())
                            {
                                const MaterialDocument fresh;
                                for (const MaterialField& field : materialFields()) { if (!(field.get(next) == field.get(fresh))) { next.overridden.insert(field.property.name); } }
                            }
                            next.parent = chosen;
                        });
                    },
                    [this, id]() -> std::optional<PropertyValue> {
                        MaterialDocument now;
                        if (loadMaterialDocument(session_.studio().getAssets(), id, now) != MaterialLoadProblem::None) { return {}; }
                        return PropertyValue{PropertyValue::AssetReference{now.parent}};
                    });

        for (const MaterialField& field : materialFields())
        {
            const std::string key = field.property.name;
            const auto commit = [change, &field, key](PropertyValue value, bool interaction) {
                change(field.property.displayName, interaction, [&](MaterialDocument& next) {
                    field.set(next, value);
                    if (next.parent.isValid()) { next.overridden.insert(key); }
                });
            };
            const auto read = [this, id, &field]() -> std::optional<PropertyValue> {
                MaterialDocument now;
                if (resolveMaterialDocument(session_.studio().getAssets(), id, now) == MaterialResolveProblem::Unreadable) { return {}; }
                return field.get(now);
            };
            if (!inherits) { addProperty(*body, field.property, "material/" + key, commit, read); continue; }
            addProperty(*body, field.property, "material/" + key, commit, read, "Back to the parent's value",
                        [change, key, &field] { change(field.property.displayName, false, [&](MaterialDocument& next) { next.overridden.erase(key); }); },
                        [this, id, key] {
                            MaterialDocument now;
                            (void)loadMaterialDocument(session_.studio().getAssets(), id, now);
                            return now.overridden.contains(key);
                        });
        }
    }

    void Inspector::buildEnvironmentMap(const AssetRecord& asset)
    {
        const Uuid id = asset.id;
        const auto body = addSection("Sky");
        EnvironmentMapDocument stated;
        const EnvironmentMapLoadProblem problem = loadEnvironmentMapDocument(session_.studio().getAssets(), id, stated);
        if (problem != EnvironmentMapLoadProblem::None)
        {
            addHint(*body, problem == EnvironmentMapLoadProblem::Unreadable ? "The file cannot be opened." : "The file is damaged, or a newer Studio wrote it.", true);
            return;
        }
        const auto add = [&](PropertyDescriptor property, auto get, auto set) {
            property.defaultValue = get(EnvironmentMapDocument{});
            addProperty(*body, property, "sky/" + property.name,
                        [this, id, set, name = property.displayName](PropertyValue value, bool interaction) {
                            EnvironmentMapDocument next;
                            if (*showing_ || loadEnvironmentMapDocument(session_.studio().getAssets(), id, next) != EnvironmentMapLoadProblem::None) { return; }
                            set(next, value);
                            session_.setEnvironmentMap(id, next, name, interaction);
                        },
                        [this, id, get]() -> std::optional<PropertyValue> {
                            EnvironmentMapDocument now;
                            if (loadEnvironmentMapDocument(session_.studio().getAssets(), id, now) != EnvironmentMapLoadProblem::None) { return {}; }
                            return get(now);
                        });
        };
        PropertyDescriptor panorama = describe("panorama", "Panorama", PropertyType::AssetReference, {}, "All that is around, twice as wide as high. What is in front (-Z) is in its middle.");
        panorama.assetType = toString(AssetType::Texture2D);
        add(std::move(panorama), [](const EnvironmentMapDocument& map) { return PropertyValue{PropertyValue::AssetReference{map.panorama}}; },
            [](EnvironmentMapDocument& map, const PropertyValue& value) { map.panorama = value.get<PropertyValue::AssetReference>().id; });
        add(describe("specularBaseSize", "Reflection Size", PropertyType::Integer, {}, "How fine the reflections on smooth things are, in pixels. Twice the size takes four times as long to make.", kMinimumEnvironmentSpecularSize, 512),
            [](const EnvironmentMapDocument& map) { return PropertyValue{static_cast<std::int64_t>(map.settings.specularBaseSize)}; },
            [](EnvironmentMapDocument& map, const PropertyValue& value) { map.settings.specularBaseSize = static_cast<int>(value.get<std::int64_t>()); });
        addHint(*body, "How bright it is and which way it is turned belongs to each scene: select nothing to see its settings.");
    }

    void Inspector::buildImportSettings(const AssetRecord& asset)
    {
        const Uuid id = asset.id;
        const ComponentDescriptor* importer = asset.importerId.empty() ? nullptr : session_.studio().getImporterRegistry().find(asset.importerId);
        if (importer == nullptr || importer->properties.empty()) { return; }
        const auto body = addSection(importer->displayName.empty() ? "Import Settings" : importer->displayName);
        for (const PropertyDescriptor& property : importer->properties)
        {
            if (!isSettingShown(asset, *importer, property)) { continue; }
            addProperty(*body, property, "import/" + property.name,
                        [this, id, name = property.name](PropertyValue value, bool interaction) {
                            if (!*showing_) { session_.setImportSetting(id, name, value, interaction); }
                        },
                        [this, id, property]() -> std::optional<PropertyValue> {
                            const AssetRecord* now = session_.studio().getAssets().find(id);
                            return now != nullptr ? std::optional<PropertyValue>{settingOf(*now, property)} : std::nullopt;
                        });
        }
    }
}
