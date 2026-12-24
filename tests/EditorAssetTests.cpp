// SPDX-License-Identifier: MS-PL
#include "AnimatedModel.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

#if !defined(_WIN32)
#include <csignal>
#include <sys/resource.h>
#endif

#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "CNA/Studio/Editor/EditorSession.hpp"
#include "CNA/Studio/Editor/SceneViewport.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"

using namespace CNA::Studio;
using namespace CNA::Studio::Editor;
namespace fs = std::filesystem;

namespace
{
    std::string read(const fs::path& path)
    {
        std::ifstream stream{path, std::ios::binary};
        return {std::istreambuf_iterator<char>{stream}, {}};
    }

    struct Project3D
    {
        explicit Project3D(const std::string& name) : folder(fs::temp_directory_path() / ("cna-studio-assets-" + name))
        {
            fs::remove_all(folder);
            session.recovery().setDirectory((folder / "recovery").string());
            CNA_STUDIO_EXPECT(session.createProject("Game", (folder / "Game").string(), "game-3d").empty());
            root = session.studio().getProject().getRootPath();
        }
        ~Project3D() { fs::remove_all(folder); }
        const AssetRecord* asset(const Uuid& id) const { return session.studio().getAssets().find(id); }
        std::string pathOf(const Uuid& id) const { return asset(id) != nullptr ? asset(id)->sourcePath : std::string{}; }
        void pollFor(int milliseconds)
        {
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds{milliseconds};
            while (std::chrono::steady_clock::now() < end) { session.poll(); std::this_thread::sleep_for(std::chrono::milliseconds{10}); }
        }
        fs::path folder, root;
        EditorSession session;
    };
    const fs::path kExamples = fs::path{CNA_STUDIO_SOURCE_ROOT} / "examples/HelloSprites/Assets";
}

CNA_STUDIO_TEST(AModelBringsWhatItNeedsIntoAFolderOfItsOwn)
{
    Project3D it{"import-model"};
    const fs::path from = it.folder / "outside";
    fs::create_directories(from / "maps");
    std::ofstream{from / "Tower.gltf"} << R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":4,"uri":"Tower.bin"}],)"
                                          R"("images":[{"uri":"maps/old%20wall.png"},{"uri":"../secret.png"},{"uri":"gone.png"}]})";
    std::ofstream{from / "Tower.bin"} << "1234";
    fs::copy_file(kExamples / "Textures/player.png", from / "maps/old wall.png");
    // The buffer is chosen as well, as whoever takes all files of a folder does. It comes once.
    const auto made = it.session.importFiles({(from / "Tower.bin").string(), (from / "Tower.gltf").string()}, "Assets/Models");
    CNA_STUDIO_EXPECT_EQ(made.size(), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(it.pathOf(made.front()), std::string{"Assets/Models/Tower/Tower.gltf"});
    CNA_STUDIO_EXPECT_EQ(read(it.root / "Assets/Models/Tower/Tower.bin"), std::string{"1234"});
    CNA_STUDIO_EXPECT(it.session.studio().getAssets().findByPath("Assets/Models/Tower/maps/old wall.png") != nullptr);
    CNA_STUDIO_EXPECT(!fs::exists(it.root / "Assets/Models/Tower.bin"));
    const auto again = it.session.importFiles({(from / "Tower.gltf").string()}, "Assets/Models");
    CNA_STUDIO_EXPECT_EQ(it.pathOf(again.front()), std::string{"Assets/Models/Tower 2/Tower.gltf"});
}

CNA_STUDIO_TEST(FilesAreCopiedIntoTheProjectWithoutReplacingOthers)
{
    Project3D it{"import"};
    const std::string picture = (kExamples / "Textures/player.png").string();
    const auto first = it.session.importFiles({picture}, "Assets/Textures");
    const auto second = it.session.importFiles({picture, "/none/such.png"}, "Assets/Textures");
    CNA_STUDIO_EXPECT_EQ(first.size(), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(second.size(), std::size_t{1});
    CNA_STUDIO_EXPECT_EQ(it.pathOf(first.front()), std::string{"Assets/Textures/player.png"});
    CNA_STUDIO_EXPECT_EQ(it.pathOf(second.front()), std::string{"Assets/Textures/player 2.png"});
    CNA_STUDIO_EXPECT(it.asset(first.front())->type == AssetType::Texture2D);
    CNA_STUDIO_EXPECT(it.session.studio().getSelectedAsset() == second.front());
}

#if !defined(_WIN32)
CNA_STUDIO_TEST(WhereThereIsNoRoomNothingIsLostAndNothingIsLeftHalf)
{
    // No file may grow beyond this, which fails where a full disk does: in the middle of a write.
    struct Room
    {
        explicit Room(rlim_t bytes) : handler(std::signal(SIGXFSZ, SIG_IGN))
        {
            ::getrlimit(RLIMIT_FSIZE, &before);
            const rlimit less{bytes, before.rlim_max};
            ::setrlimit(RLIMIT_FSIZE, &less);
        }
        ~Room() { ::setrlimit(RLIMIT_FSIZE, &before); std::signal(SIGXFSZ, handler); }
        void (*handler)(int);
        rlimit before{};
    };
    Project3D it{"no-room"};
    const Uuid sound = it.session.importFiles({(kExamples / "Textures/player.png").string()}).front();
    const Uuid material = it.session.createMaterial();
    const Uuid gone = it.session.duplicateAsset(sound);
    const fs::path goneFile = it.root / it.pathOf(gone);
    CNA_STUDIO_EXPECT(it.session.deleteAsset(gone));
    const fs::path scene = it.session.studio().getScenePath();
    const std::string before = read(scene);
    std::ofstream{it.folder / "large.bin.png"} << std::string(100000, 'x');
    const auto files = [&] { std::vector<std::string> all; for (const auto& entry : fs::recursive_directory_iterator{it.root}) { all.push_back(entry.path().string()); } std::ranges::sort(all); return all; };
    const auto had = files();
    CNA_STUDIO_EXPECT(it.session.rename(it.session.studio().getScene().getEntities().front().getId(), "Renamed"));
    CNA_STUDIO_EXPECT(it.session.isModified());
    {
        const Room room{40};
        CNA_STUDIO_EXPECT(!it.session.save());
        CNA_STUDIO_EXPECT(it.session.isModified());
        CNA_STUDIO_EXPECT(it.session.importFiles({(it.folder / "large.bin.png").string()}).empty());
        // What cannot be written is no step, and leaves nothing behind.
        const CommandHistory& history = it.session.studio().getHistory();
        const std::size_t steps = history.getCount();
        CNA_STUDIO_EXPECT(!it.session.duplicateAsset(sound).isValid());
        CNA_STUDIO_EXPECT(!it.session.createMaterial().isValid());
        const std::string look = read(it.root / it.pathOf(material));
        it.session.setMaterial(material, MaterialDocument{}, "roughness");
        CNA_STUDIO_EXPECT(!look.empty() && read(it.root / it.pathOf(material)) == look);
        it.session.setImportSetting(sound, "filter", PropertyValue{std::string{"point"}});
        CNA_STUDIO_EXPECT(it.asset(sound)->importerSettings["filter"].isNull());
        CNA_STUDIO_EXPECT_EQ(history.getCount(), steps);
        // An undo that finds no room can be tried again: the step is still done.
        CNA_STUDIO_EXPECT(it.session.undo());
        CNA_STUDIO_EXPECT(!it.session.undo());
        CNA_STUDIO_EXPECT(!fs::exists(goneFile) && it.asset(gone) == nullptr);
        CNA_STUDIO_EXPECT_EQ(history.getCursor(), steps - 1);
        CNA_STUDIO_EXPECT(it.session.redo());
        EditorSession other;
        other.recovery().setDirectory((it.folder / "recovery-2").string());
        CNA_STUDIO_EXPECT(!other.createProject("Other", (it.folder / "Other").string(), "game-3d").empty());
        CNA_STUDIO_EXPECT(!other.studio().hasProject());
    }
    CNA_STUDIO_EXPECT(read(scene) == before);
    CNA_STUDIO_EXPECT(files() == had);
    CNA_STUDIO_EXPECT(it.session.save());
    CNA_STUDIO_EXPECT(!it.session.isModified() && read(scene) != before);
    CNA_STUDIO_EXPECT(it.session.undo() && it.session.undo());
    CNA_STUDIO_EXPECT(fs::exists(goneFile) && it.asset(gone) != nullptr);
}
#endif

CNA_STUDIO_TEST(AnAssetKeepsItsIdentityWhenItIsRenamedMovedDeletedAndUndone)
{
    Project3D it{"move"};
    const Uuid id = it.session.importFiles({(kExamples / "Textures/player.png").string()}).front();
    CNA_STUDIO_EXPECT(it.session.renameAsset(id, "hero.png"));
    CNA_STUDIO_EXPECT_EQ(it.pathOf(id), std::string{"Assets/hero.png"});
    CNA_STUDIO_EXPECT(!it.session.renameAsset(id, "a/b.png"));
    CNA_STUDIO_EXPECT(it.session.moveAsset(id, "Assets/People"));
    CNA_STUDIO_EXPECT(fs::exists(it.root / "Assets/People/hero.png"));
    const Uuid copy = it.session.duplicateAsset(id);
    CNA_STUDIO_EXPECT(copy.isValid() && copy != id && it.session.studio().getSelectedAsset() == copy);
    CNA_STUDIO_EXPECT(it.session.deleteAsset(id));
    CNA_STUDIO_EXPECT(!fs::exists(it.root / "Assets/People/hero.png"));
    CNA_STUDIO_EXPECT(it.session.undo());
    CNA_STUDIO_EXPECT(fs::exists(it.root / "Assets/People/hero.png"));
    CNA_STUDIO_EXPECT_EQ(it.pathOf(id), std::string{"Assets/People/hero.png"});
    CNA_STUDIO_EXPECT(it.session.undo());
    CNA_STUDIO_EXPECT(!fs::exists(it.root / fs::path{"Assets/People/hero 2.png"}) && it.asset(id) != nullptr);
    CNA_STUDIO_EXPECT(it.session.undo() && it.session.undo());
    CNA_STUDIO_EXPECT_EQ(it.pathOf(id), std::string{"Assets/player.png"});
}

CNA_STUDIO_TEST(AMaterialIsMadeEditedInOneStepPerGestureAndUndone)
{
    Project3D it{"material"};
    const Uuid id = it.session.createMaterial();
    CNA_STUDIO_EXPECT(id.isValid());
    const fs::path file = it.root / it.pathOf(id);
    const std::string fresh = read(file);
    (void)it.session.takeChangedAssets();
    MaterialDocument material;
    CNA_STUDIO_EXPECT(loadMaterialDocument(it.session.studio().getAssets(), id, material) == MaterialLoadProblem::None);
    const std::size_t steps = it.session.studio().getHistory().getCount();
    for (const float value : {0.2f, 0.5f, 0.8f}) { material.metallic = value; it.session.setMaterial(id, material, "metallic", true); }
    it.session.endInteraction();
    CNA_STUDIO_EXPECT_EQ(it.session.studio().getHistory().getCount(), steps + 1);
    const std::vector<Uuid> changed = it.session.takeChangedAssets();
    CNA_STUDIO_EXPECT(std::find(changed.begin(), changed.end(), id) != changed.end());
    MaterialDocument stored;
    (void)loadMaterialDocument(it.session.studio().getAssets(), id, stored);
    CNA_STUDIO_EXPECT_EQ(stored.metallic, 0.8f);
    CNA_STUDIO_EXPECT(it.session.undo());
    CNA_STUDIO_EXPECT_EQ(read(file), fresh);
    CNA_STUDIO_EXPECT(it.session.createMaterial() != id);
    CNA_STUDIO_EXPECT(it.session.undo() && it.session.undo());
    CNA_STUDIO_EXPECT(!fs::exists(file));
}

CNA_STUDIO_TEST(APictureBecomesTheSkyOfTheSceneAndIsUndone)
{
    Project3D it{"sky"};
    const Uuid picture = it.session.importFiles({(kExamples / "Textures/player.png").string()}, "Assets/Textures").front();
    CNA_STUDIO_EXPECT(!it.session.createSky(Uuid{}).isValid() && !it.session.createSky(it.session.createMaterial()).isValid());
    const Uuid sky = it.session.createSky(picture);
    CNA_STUDIO_EXPECT(sky.isValid() && it.session.scene().getEnvironment().environmentMap == sky);
    CNA_STUDIO_EXPECT_EQ(it.pathOf(sky), std::string{"Assets/Textures/player Sky.cnaenv"});
    CNA_STUDIO_EXPECT_EQ(it.session.usesOf(sky).size(), std::size_t{1});  // By the scene as it is now, saved or not.
    CNA_STUDIO_EXPECT(it.session.createSky(picture) == sky);  // One is enough.
    CNA_STUDIO_EXPECT(it.session.undo());
    const auto skyIssues = [&] { const auto issues = it.session.checkScene(); return std::ranges::count_if(issues, [](const SceneIssue& issue) { return issue.ruleId.starts_with("sky-"); }); };
    CNA_STUDIO_EXPECT_EQ(skyIssues(), 0);

    EnvironmentMapDocument map;
    CNA_STUDIO_EXPECT(loadEnvironmentMapDocument(it.session.studio().getAssets(), sky, map) == EnvironmentMapLoadProblem::None && map.panorama == picture);
    map.panorama = {};
    it.session.setEnvironmentMap(sky, map, "Panorama");
    CNA_STUDIO_EXPECT_EQ(skyIssues(), 1);
    CNA_STUDIO_EXPECT(it.session.undo());
    CNA_STUDIO_EXPECT_EQ(skyIssues(), 0);
    CNA_STUDIO_EXPECT(it.session.undo() && !it.session.scene().getEnvironment().environmentMap.isValid());
    CNA_STUDIO_EXPECT(it.session.undo() && !fs::exists(it.root / "Assets/Textures/player Sky.cnaenv"));
}

CNA_STUDIO_TEST(ATextureOrAModelBecomesAnEntityWhereItIsDropped)
{
    Project3D it{"place"};
    const Uuid model = it.session.importFiles({(kExamples / "Models/Crate.gltf").string()}, "Assets/Models").front();
    const Uuid made = it.session.placeAsset(model, StudioVector3{1, 2, 3});
    const StudioEntity* entity = it.session.scene().findEntity(made);
    CNA_STUDIO_EXPECT(entity != nullptr && entity->findComponent(BuiltinComponentIds::kModelRenderer) != nullptr);
    CNA_STUDIO_EXPECT(entity->findComponent(BuiltinComponentIds::kTransform)->getProperty("position").get<StudioVector3>() == (StudioVector3{1, 2, 3}));
    CNA_STUDIO_EXPECT(it.session.studio().getPrimarySelection() == made && !it.session.studio().getSelectedAsset().isValid());
    CNA_STUDIO_EXPECT(!it.session.placeAsset(it.session.createMaterial()).isValid());
}

CNA_STUDIO_TEST(AModelWithAnimationsMovesAndItsNamesAreOffered)
{
    Project3D it{"animated"};
    AnimatedModel::write(it.root / "Column.gltf");
    const Uuid model = it.session.importFiles({(it.root / "Column.gltf").string()}, "Assets/Models").front();
    const Uuid column = it.session.placeAsset(model, StudioVector3{});
    CNA_STUDIO_EXPECT(it.session.scene().findEntity(column)->findComponent(BuiltinComponentIds::kModelAnimation) != nullptr);
    const auto clips = it.session.choicesFor("CNA.ModelAnimation/clip");
    CNA_STUDIO_EXPECT(clips.size() == 5 && clips[0].second.empty() && clips[2].second == "Slide" && it.session.choicesFor("CNA.ModelAnimation/speed").empty());

    // It moves in the scene view while it is selected, from the beginning, and the scene stays as it is.
    SceneViewport view{it.session};
    view.setAssets([&](const Uuid& id) { return it.session.studio().getMeshes().get(it.session.studio().getAssets(), id); }, [](const Uuid&) { return StudioVector2{}; });
    it.session.setProperty(column, BuiltinComponentIds::kModelAnimation, "clip", PropertyValue{std::string{"Slide"}});
    const Uuid held = it.session.create("mesh.box", column, StudioVector3{});
    CNA_STUDIO_EXPECT(it.session.addComponent(held, BuiltinComponentIds::kFollowJoint));
    const auto joints = it.session.choicesFor("CNA.FollowJoint/joint");
    CNA_STUDIO_EXPECT(joints.size() == 5 && joints[0].second.empty());
    it.session.setProperty(held, BuiltinComponentIds::kFollowJoint, "joint", PropertyValue{std::string{"Block"}});
    const std::uint64_t before = it.session.revision();
    const auto place = [&] { return view.world().find(held)->transform().worldPosition(); };
    const auto isAt = [&](const StudioVector3& wanted) { return length(subtract(place(), wanted)) < 1e-4f; };
    view.refresh();
    CNA_STUDIO_EXPECT(isAt({0, 1.5f, 0}));
    CNA_STUDIO_EXPECT(!view.animate(0.5f) && isAt({0, 1.5f, 0}));
    it.session.select(column);
    view.refresh();
    CNA_STUDIO_EXPECT(view.animate(0.5f) && isAt({1.5f, 1.5f, 0}));
    CNA_STUDIO_EXPECT(it.session.revision() >= before && it.session.scene().findEntity(held)->findComponent(BuiltinComponentIds::kTransform)->getProperty("position").get<StudioVector3>() == StudioVector3{});
}

CNA_STUDIO_TEST(APrefabIsMadePlacedOverriddenAppliedAndReverted)
{
    Project3D it{"prefab"};
    const Uuid box = it.session.create("mesh.box", {}, StudioVector3{0, 1, 0});
    const Uuid child = it.session.create("mesh.sphere", box, StudioVector3{0, 1, 0});
    CNA_STUDIO_EXPECT(it.session.rename(box, "Lamp"));
    const Uuid prefab = it.session.createPrefab(box);
    CNA_STUDIO_EXPECT(prefab.isValid() && it.session.prefabInstanceOf(child) == box);
    const Uuid other = it.session.placeAsset(prefab, StudioVector3{5, 0, 0});
    CNA_STUDIO_EXPECT(other.isValid() && other != box);
    CNA_STUDIO_EXPECT_EQ(it.session.scene().getChildren(other).size(), std::size_t{1});

    const auto colourOf = [&](const Uuid& id) { return it.session.scene().findEntity(id)->findComponent(BuiltinComponentIds::kMeshRenderer)->getProperty("color"); };
    const PropertyValue red{StudioColor{255, 0, 0, 255}}, plain = colourOf(other);
    it.session.setProperty(other, BuiltinComponentIds::kMeshRenderer, "color", red);
    const auto isColour = [](const PrefabOverride& one) { return one.propertyName == "color"; };
    auto overrides = it.session.prefabOverrides(other);
    CNA_STUDIO_EXPECT(std::any_of(overrides.begin(), overrides.end(), isColour));
    CNA_STUDIO_EXPECT(it.session.revertPrefab(other));
    CNA_STUDIO_EXPECT(colourOf(other) == plain && it.session.prefabOverrides(other).empty());
    CNA_STUDIO_EXPECT(it.session.scene().findEntity(other)->findComponent(BuiltinComponentIds::kTransform)->getProperty("position").get<StudioVector3>() == (StudioVector3{5, 0, 0}));
    CNA_STUDIO_EXPECT(it.session.undo());
    CNA_STUDIO_EXPECT(colourOf(other) == red);
    CNA_STUDIO_EXPECT(it.session.applyPrefab(other));
    overrides = it.session.prefabOverrides(other);
    CNA_STUDIO_EXPECT(std::none_of(overrides.begin(), overrides.end(), isColour));
    const Uuid third = it.session.placeAsset(prefab);
    CNA_STUDIO_EXPECT(colourOf(third) == red);
}

CNA_STUDIO_TEST(FilesThatOtherProgramsAddOrChangeAreNoticed)
{
    Project3D it{"watch"};
    it.pollFor(2200);
    fs::create_directories(it.root / "Assets/New");
    fs::copy_file(kExamples / "Textures/player.png", it.root / "Assets/New/outside.png");
    it.pollFor(2600);
    const AssetRecord* found = it.session.studio().getAssets().findByPath("Assets/New/outside.png");
    CNA_STUDIO_EXPECT(found != nullptr && !it.session.isImporting());
    CNA_STUDIO_EXPECT(!found->importerSettings["pixelSize"].isNull());
    // What Studio wrote beside it is not taken for another change.
    it.pollFor(2200);
    const std::uint64_t settled = it.session.assetRevision();
    it.pollFor(2200);
    CNA_STUDIO_EXPECT_EQ(it.session.assetRevision(), settled);
}

CNA_STUDIO_TEST(WorkThatWasNotSavedIsOfferedAgain)
{
    const fs::path folder = fs::temp_directory_path() / "cna-studio-assets-recovery";
    fs::remove_all(folder);
    std::string project;
    {
        EditorSession session;
        session.recovery().setDirectory((folder / "recovery").string());
        CNA_STUDIO_EXPECT(session.createProject("Game", (folder / "Game").string(), "game-3d").empty());
        project = session.studio().getProject().getFilePath();
        session.recovery().setIntervalSeconds(0.01);
        (void)session.create("mesh.box", {}, StudioVector3{0, 0, 0});
        std::this_thread::sleep_for(std::chrono::milliseconds{30});
        session.poll();
    }
    {
        EditorSession session;
        session.recovery().setDirectory((folder / "recovery").string());
        CNA_STUDIO_EXPECT(session.openProject(project));
        const std::size_t saved = session.scene().getEntityCount();
        CNA_STUDIO_EXPECT(session.recovery().hasRecoverable());
        CNA_STUDIO_EXPECT(session.recover());
        CNA_STUDIO_EXPECT_EQ(session.scene().getEntityCount(), saved + 1);
        CNA_STUDIO_EXPECT(session.isModified());
        CNA_STUDIO_EXPECT(session.save());
    }
    EditorSession session;
    session.recovery().setDirectory((folder / "recovery").string());
    CNA_STUDIO_EXPECT(session.openProject(project) && !session.recovery().hasRecoverable());
    fs::remove_all(folder);
}

CNA_STUDIO_TEST(AnAssetWhoseFileWasMovedAwayGetsItBackAndEveryReferenceWithIt)
{
    Project3D it{"relink"};
    const std::string picture = (kExamples / "Textures/player.png").string();
    const Uuid asset = it.session.importFiles({picture}, "Assets/Textures").front();
    const Uuid entity = it.session.placeAsset(asset);
    CNA_STUDIO_EXPECT(it.session.missingReferences().empty());

    // Another program moves it, without the record beside it.
    fs::create_directories(it.root / "Assets/Moved");
    fs::rename(it.root / "Assets/Textures/player.png", it.root / "Assets/Moved/player.png");
    it.session.studio().getAssets().refreshPresence();
    const std::vector<MissingReference> missing = it.session.missingReferences();
    CNA_STUDIO_EXPECT_EQ(missing.size(), std::size_t{1});
    if (missing.empty()) { return; }
    CNA_STUDIO_EXPECT(missing.front().entityId == entity && missing.front().assetId == asset);

    const std::vector<RelinkCandidate> candidates = it.session.candidatesFor(asset);
    CNA_STUDIO_EXPECT(!candidates.empty());
    if (candidates.empty()) { return; }
    CNA_STUDIO_EXPECT_EQ(candidates.front().path, std::string{"Assets/Moved/player.png"});
    CNA_STUDIO_EXPECT(it.session.relink(asset, candidates.front()));
    CNA_STUDIO_EXPECT_EQ(it.pathOf(asset), std::string{"Assets/Moved/player.png"});
    CNA_STUDIO_EXPECT(it.session.missingReferences().empty());
    CNA_STUDIO_EXPECT(!it.session.relink(asset, candidates.front()));
    CNA_STUDIO_EXPECT(it.session.usesOf(asset).size() == 1);
}

CNA_STUDIO_TEST(AMovedFileThatBecameANewAssetGoesBackToTheOldOneUnlessTheNewOneIsUsed)
{
    for (const bool used : {false, true})
    {
        Project3D it{"returned"};
        AssetDatabase& database = it.session.studio().getAssets();
        const Uuid asset = it.session.importFiles({(kExamples / "Textures/player.png").string()}, "Assets/Textures").front();
        (void)it.session.placeAsset(asset);
        fs::create_directories(it.root / "Assets/Moved");
        fs::rename(it.root / "Assets/Textures/player.png", it.root / "Assets/Moved/player.png");
        (void)database.scan();
        const AssetRecord* newcomer = database.findByPath("Assets/Moved/player.png");
        CNA_STUDIO_EXPECT(newcomer != nullptr && newcomer->id != asset);
        if (newcomer == nullptr) { return; }
        const Uuid other = newcomer->id;
        if (used) { (void)it.session.placeAsset(other); }
        const auto candidates = it.session.candidatesFor(asset);
        CNA_STUDIO_EXPECT(!candidates.empty());
        if (candidates.empty()) { return; }
        CNA_STUDIO_EXPECT(it.session.relink(asset, candidates.front()));
        CNA_STUDIO_EXPECT(it.session.missingReferences().empty());
        CNA_STUDIO_EXPECT((it.asset(other) != nullptr) == used);
        CNA_STUDIO_EXPECT_EQ(it.session.usesOf(used ? other : asset).size(), std::size_t{used ? 2U : 1U});
        // The record beside the file says so too.
        (void)database.scan();
        CNA_STUDIO_EXPECT(database.findByPath("Assets/Moved/player.png")->id == (used ? other : asset));
    }
}

CNA_STUDIO_TEST(ReferencesAreReplacedOrClearedInOneStep)
{
    Project3D it{"replace"};
    const std::string picture = (kExamples / "Textures/player.png").string();
    const auto assets = it.session.importFiles({picture, picture}, "Assets/Textures");
    CNA_STUDIO_EXPECT_EQ(assets.size(), std::size_t{2});
    (void)it.session.placeAsset(assets[0]);
    (void)it.session.placeAsset(assets[0]);
    CNA_STUDIO_EXPECT_EQ(it.session.usesOf(assets[0]).size(), std::size_t{2});
    CNA_STUDIO_EXPECT(it.session.replaceReferences(assets[0], assets[1]));
    CNA_STUDIO_EXPECT_EQ(it.session.usesOf(assets[1]).size(), std::size_t{2});
    CNA_STUDIO_EXPECT(!it.session.replaceReferences(assets[0], assets[1]));
    CNA_STUDIO_EXPECT(it.session.replaceReferences(assets[1], {}));
    CNA_STUDIO_EXPECT(it.session.usesOf(assets[1]).empty());
    (void)it.session.undo();
    (void)it.session.undo();
    CNA_STUDIO_EXPECT_EQ(it.session.usesOf(assets[0]).size(), std::size_t{2});
}

CNA_STUDIO_TEST(FavouriteAndRecentAssetsAreRememberedForTheProject)
{
    Project3D it{"favourites"};
    const std::string picture = (kExamples / "Textures/player.png").string();
    const auto assets = it.session.importFiles({picture, picture}, "Assets/Textures");
    it.session.toggleFavourite(assets[0]);
    (void)it.session.placeAsset(assets[1]);
    CNA_STUDIO_EXPECT(it.session.shortcuts().isFavourite(assets[0]) && !it.session.shortcuts().isFavourite(assets[1]));
    CNA_STUDIO_EXPECT(it.session.shortcuts().recent == std::vector<Uuid>{assets[1]});

    EditorSession again;
    again.recovery().setDirectory((it.folder / "recovery").string());
    CNA_STUDIO_EXPECT(again.openProject(it.session.studio().getProject().getFilePath()));
    CNA_STUDIO_EXPECT(again.shortcuts().isFavourite(assets[0]));
    CNA_STUDIO_EXPECT(again.shortcuts().recent == std::vector<Uuid>{assets[1]});
    again.toggleFavourite(assets[0]);
    CNA_STUDIO_EXPECT(again.shortcuts().favourites.empty());
}

CNA_STUDIO_TEST(WhatAGameIsBuiltForIsChangedWithUndoAndWrittenToTheProject)
{
    Project3D it{"targets"};
    std::vector<StudioTargetProfile> profiles = it.session.studio().getProject().getTargetProfiles();
    StudioTargetProfile debug = profiles.front();
    debug.name = "Debug";
    debug.configuration = StudioBuildConfiguration::Debug;
    profiles.push_back(debug);
    CNA_STUDIO_EXPECT(it.session.setTargetProfiles(profiles, 1));
    CNA_STUDIO_EXPECT(!it.session.setTargetProfiles(profiles, 1));
    CNA_STUDIO_EXPECT(!it.session.setTargetProfiles({}, 0));
    {
        EditorSession again;
        CNA_STUDIO_EXPECT(again.openProject(it.session.studio().getProject().getFilePath()));
        CNA_STUDIO_EXPECT_EQ(again.studio().getProject().getActiveTargetProfile().name, std::string{"Debug"});
    }
    CNA_STUDIO_EXPECT(it.session.undo());
    CNA_STUDIO_EXPECT_EQ(it.session.studio().getProject().getTargetProfiles().size(), profiles.size() - 1);
    CNA_STUDIO_EXPECT(it.session.checkProject().empty());
}

CNA_STUDIO_TEST(TheSceneAGameBeginsWithIsChosenWithUndo)
{
    Project3D it{"start-scene"};
    const std::string before = it.session.studio().getProject().getStartupScene();
    CNA_STUDIO_EXPECT(!it.session.setStartScene(before));
    CNA_STUDIO_EXPECT(it.session.setStartScene("Scenes/Other.cnascene"));
    const auto written = [&] { return read(it.session.studio().getProject().getFilePath()); };
    CNA_STUDIO_EXPECT(written().find("Scenes/Other.cnascene") != std::string::npos);
    CNA_STUDIO_EXPECT(it.session.undo());
    CNA_STUDIO_EXPECT_EQ(it.session.studio().getProject().getStartupScene(), before);
    CNA_STUDIO_EXPECT(written().find("Scenes/Other.cnascene") == std::string::npos);
}

CNA_STUDIO_TEST(AFirstTextBringsAFontAndTheNextOneUsesIt)
{
    Project3D it{"font"};
    const auto fontOf = [&](const Uuid& id) {
        return it.session.scene().findEntity(id)->findComponent(BuiltinComponentIds::kText)->getProperty("font").get<PropertyValue::AssetReference>().id;
    };
    const Uuid first = it.session.create("text.screen");
    CNA_STUDIO_EXPECT_EQ(it.pathOf(fontOf(first)), std::string{"Assets/Fonts/IBMPlexSans-Regular.ttf"});
    CNA_STUDIO_EXPECT(read(it.root / "Assets/Fonts/IBMPlexSans-Regular.ttf") == read(fs::path{CNA_STUDIO_SOURCE_ROOT} / "third_party/fonts/IBMPlexSans-Regular.ttf"));
    CNA_STUDIO_EXPECT(read(it.root / "Assets/Fonts/OFL-IBMPlex.txt").find("SIL OPEN FONT LICENSE") != std::string::npos);
    // Added to an entity there is, the component has it too, in one step of undo.
    const Uuid box = it.session.create("mesh.box");
    CNA_STUDIO_EXPECT(it.session.addComponentToSelected(BuiltinComponentIds::kText));
    CNA_STUDIO_EXPECT(fontOf(box) == fontOf(first));
    CNA_STUDIO_EXPECT(it.session.undo());
    CNA_STUDIO_EXPECT(it.session.scene().findEntity(box) != nullptr && it.session.scene().findEntity(box)->findComponent(BuiltinComponentIds::kText) == nullptr);
    CNA_STUDIO_EXPECT(it.session.redo());
    CNA_STUDIO_EXPECT(fontOf(box) == fontOf(first));
}

CNA_STUDIO_TEST(ACopyOfAnAssetWithItsSidecarBecomesAnAssetOfItsOwn)
{
    Project3D it{"twins"};
    const Uuid original = it.session.importFiles({(kExamples / "Textures/player.png").string()}).front();
    const std::string path = it.pathOf(original);
    // As a file manager does it, to a name that comes before the original's.
    const std::string twin = "Assets/A/player.png";
    fs::create_directories(it.root / "Assets/A");
    fs::copy_file(it.root / path, it.root / twin);
    fs::copy_file((it.root / path).string() + ".cnaasset", (it.root / twin).string() + ".cnaasset");
    (void)it.session.importFiles({(kExamples / "Textures/player.png").string()});  // Which looks at the folder anew.
    CNA_STUDIO_EXPECT_EQ(it.pathOf(original), path);
    const AssetRecord* copy = it.session.studio().getAssets().findByPath(twin);
    CNA_STUDIO_EXPECT(copy != nullptr && copy->id != original);
    if (copy == nullptr) { return; }
    const Uuid own = copy->id;
    // Kept on disk: another start, which knows nothing of before, sees the same two.
    EditorSession again;
    CNA_STUDIO_EXPECT(again.openProject(it.session.studio().getProject().getFilePath()));
    CNA_STUDIO_EXPECT(again.studio().getAssets().findByPath(path)->id == original);
    CNA_STUDIO_EXPECT(again.studio().getAssets().findByPath(twin)->id == own);
}

CNA_STUDIO_TEST(AnInterruptedMoveKeepsTheIdentityOfTheAsset)
{
    // What moving does, one step after another, with the end coming after each.
    for (int steps = 1; steps <= 3; ++steps)
    {
        Project3D it{"cut-" + std::to_string(steps)};
        const Uuid asset = it.session.importFiles({(kExamples / "Textures/player.png").string()}).front();
        const fs::path from = it.root / it.pathOf(asset), to = it.root / "Assets/Moved/hero.png";
        fs::create_directories(to.parent_path());
        fs::copy_file(from.string() + ".cnaasset", to.string() + ".cnaasset");
        if (steps > 1) { fs::rename(from, to); }
        if (steps > 2) { fs::remove(from.string() + ".cnaasset"); }
        EditorSession next;
        CNA_STUDIO_EXPECT(next.openProject(it.session.studio().getProject().getFilePath()));
        const AssetRecord* found = next.studio().getAssets().findByPath(fs::relative(steps > 1 ? to : from, it.root).generic_string());
        CNA_STUDIO_EXPECT(found != nullptr && found->id == asset);
        const bool told = std::ranges::any_of(next.log().entries(), [](const StudioLogEntry& entry) { return entry.message.find("was left behind when") != std::string::npos; });
        CNA_STUDIO_EXPECT_EQ(told, steps < 3);
    }
}

CNA_STUDIO_TEST(ASettingOfTheProjectThatCannotBeWrittenIsNotChanged)
{
    Project3D it{"settings"};
    const fs::path project = it.session.studio().getProject().getFilePath();
    const std::vector<std::string> layers = it.session.studio().getProject().getLayers();
    const fs::perms mode = fs::status(project).permissions();
    fs::permissions(project, fs::perms::owner_read);
    const std::size_t steps = it.session.studio().getHistory().getCount();
    CNA_STUDIO_EXPECT(!it.session.setLayers({"Only"}));
    CNA_STUDIO_EXPECT(!it.session.setStartScene("Scenes/Other.cnascene"));
    CNA_STUDIO_EXPECT(it.session.studio().getProject().getLayers() == layers);
    CNA_STUDIO_EXPECT(it.session.studio().getProject().getStartupScene() != "Scenes/Other.cnascene");
    CNA_STUDIO_EXPECT_EQ(it.session.studio().getHistory().getCount(), steps);
    fs::permissions(project, mode);
    CNA_STUDIO_EXPECT(it.session.setLayers({"Only"}));
}

CNA_STUDIO_TEST(ASceneThatAnotherProgramWroteIsNotOverwrittenWithoutAsking)
{
    Project3D it{"outside"};
    const fs::path scene = it.session.studio().getScenePath();
    const Uuid first = it.session.scene().getEntities().front().getId();
    const auto writeOutside = [&](const std::string& name) {
        SceneDocument other;
        CNA_STUDIO_EXPECT(other.loadFromFile(scene.string(), it.session.studio().getComponentRegistry()).succeeded);
        other.findEntityForEdit(first)->setName(name);
        CNA_STUDIO_EXPECT(other.saveToFile(scene.string()));
    };
    const auto look = [&] { it.session.poll(); std::this_thread::sleep_for(std::chrono::milliseconds{1050}); it.session.poll(); };
    const auto name = [&] { return it.session.scene().findEntity(first)->getName(); };

    // Nothing to lose here: it is shown as it is now, with the selection kept.
    it.session.select(first);
    writeOutside("Outside");
    look();
    CNA_STUDIO_EXPECT_EQ(name(), std::string{"Outside"});
    CNA_STUDIO_EXPECT(it.session.studio().isSelected(first) && !it.session.isModified());

    CNA_STUDIO_EXPECT(it.session.rename(first, "Mine"));
    writeOutside("Theirs");
    look();
    CNA_STUDIO_EXPECT_EQ(name(), std::string{"Mine"});
    CNA_STUDIO_EXPECT(!it.session.save() && it.session.isModified());
    CNA_STUDIO_EXPECT(it.session.studio().isSceneChangedOutside());
    CNA_STUDIO_EXPECT(read(scene).find("Theirs") != std::string::npos);
    CNA_STUDIO_EXPECT(it.session.save({}, true) && !it.session.isModified());
    CNA_STUDIO_EXPECT(read(scene).find("Mine") != std::string::npos);
    CNA_STUDIO_EXPECT(it.session.rename(first, "Mine again") && it.session.save());
    // A file that is gone is written anew.
    fs::remove(scene);
    CNA_STUDIO_EXPECT(it.session.rename(first, "Back") && it.session.save() && fs::exists(scene));
}
