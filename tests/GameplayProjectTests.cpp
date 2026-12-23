// SPDX-License-Identifier: MS-PL
//
// Projects on the gameplay runtime, up to the point where a compiler is needed. GameWorkflowE2E goes on.
#include "TestHarness.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "CNA/Studio/Core/PropertyValue.hpp"
#include "CNA/Studio/RuntimeBridge/PlayerProcess.hpp"
#include "CNA/Studio/Ui/StudioLog.hpp"
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>
#include "CNA/Studio/GameWorkflow.hpp"
#include "CNA/Studio/Project/Cpp/CppGameplayProject.hpp"
#include "CNA/Studio/Project/Cpp/CppToolchain.hpp"
#include "CNA/Studio/Project/ProjectCreation.hpp"
#include "CNA/Studio/Project/ProjectTemplate.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/StudioContext.hpp"

using namespace CNA::Studio;
namespace fs = std::filesystem;

namespace
{
    struct GameProject
    {
        fs::path work = fs::temp_directory_path() / "cna-studio-game";
        fs::path root = work / "My Game";
        StudioNewProjectResult made;
        StudioContext studio;
        std::string log;

        explicit GameProject(const char* templateId = "game-3d")
        {
            fs::remove_all(work);
            StudioTemplateCatalogue templates;
            for (const std::string& path : studioTemplateSearchPaths({})) { (void)templates.addSearchPath(path); }
            made = createStudioProject({"My Game", root.string(), templateId, ""}, templates, studioBuiltInLanguages());
            studio.setLogSink([this](LogSeverity, const std::string& line) { log += line + "\n"; });
            CNA_STUDIO_EXPECT(made.succeeded() && studio.openProject(made.projectFilePath));
        }
        ~GameProject() { fs::remove_all(work); }

        void write(const std::string& relative, const std::string& text) const
        {
            fs::create_directories((root / relative).parent_path());
            std::ofstream{root / relative, std::ios::binary} << text;
        }
        [[nodiscard]] std::string read(const fs::path& path) const
        {
            std::ifstream stream{path, std::ios::binary};
            std::ostringstream text;
            text << stream.rdbuf();
            return text.str();
        }
        /** @brief Leaves what a build leaves, with these component types. */
        void pretendBuilt(const std::string& components) const
        {
            const std::string build = getDefaultBuildDirectory(makeBuildRequestFromActiveProfile(studio.getProject()));
            const std::string relative = fs::path{build}.lexically_relative(root).string();
            write(relative + "/components.json", R"({"metadataVersion": 1, "components": [)" + components + "]}");
            write(relative + "/game", "");
            write(relative + "/cna-game.json", R"({"executable": ")" + build + R"(/game", "components": ")" + build + R"(/components.json"})");
        }
        Uuid addCube()
        {
            StudioEntity cube{Uuid::generate(), "Cube"};
            const Uuid id = cube.getId();
            studio.execute(std::make_unique<CreateEntityCommand>(studio.getScene(), std::move(cube)));
            return id;
        }
    };

    constexpr const char* kMover = R"({"id": "My_Game.Mover", "displayName": "Mover", "category": "Game", "properties": [
        {"name": "speed", "displayName": "Speed", "type": "float", "default": 3, "minimum": 0, "maximum": 20},
        {"name": "target", "displayName": "Target", "type": "entity", "default": ""},
        {"name": "tint", "displayName": "Tint", "type": "color", "default": [255, 255, 255, 255]}]})";
}

CNA_STUDIO_TEST(BothGameTemplatesMakeProjectsThatNeedNoStudio)
{
    for (const char* id : {"game-3d", "game-2d"})
    {
        const GameProject project{id};
        CNA_STUDIO_EXPECT(project.studio.getProject().getKind() == ProjectKind::CnaGameplay);
        CNA_STUDIO_EXPECT(project.studio.getScene().getCoordinates()
                          == (std::string{id} == "game-3d" ? SceneCoordinates::YUp : SceneCoordinates::YDown));
        CNA_STUDIO_EXPECT(project.studio.getScene().getEntityCount() >= 1);
        const std::string cmake = project.read(project.root / "CMakeLists.txt");
        CNA_STUDIO_EXPECT(cmake.find("cna_gameplay_add_game(My_Game)") != std::string::npos);
        CNA_STUDIO_EXPECT(cmake.find("@") == std::string::npos);
        CNA_STUDIO_EXPECT(!fs::exists(project.root / "Runtime") && !fs::exists(project.root / "Source/Main.cpp"));
        CNA_STUDIO_EXPECT(project.log.find("rror") == std::string::npos);
    }
}

CNA_STUDIO_TEST(ANewBehaviourNeverTouchesExistingCode)
{
    GameProject project;
    GameWorkflow game{project.studio};
    const StudioNewBehaviourResult made = game.createBehaviour("Mover");
    CNA_STUDIO_EXPECT(made.succeeded() && made.componentId == "My_Game.Mover" && made.writtenFiles.size() == 2);
    CNA_STUDIO_EXPECT(project.read(project.root / "Source/Mover.cpp").find("CNA_GAMEPLAY_COMPONENT(Mover, \"My_Game.Mover\")") != std::string::npos);

    project.write("Source/Mover.cpp", "// mine\n");
    project.write("Source/Jumper.cpp", "// mine too\n");
    CNA_STUDIO_EXPECT(!game.createBehaviour("Mover").succeeded());
    CNA_STUDIO_EXPECT(!game.createBehaviour("mover").succeeded());   // One file on some systems.
    CNA_STUDIO_EXPECT(!game.createBehaviour("Jumper").succeeded());  // Only one of the two exists.
    CNA_STUDIO_EXPECT(!fs::exists(project.root / "Source/Jumper.hpp"));
    CNA_STUDIO_EXPECT(project.read(project.root / "Source/Mover.cpp") == "// mine\n");

    for (const char* name : {"", "2Fast", "class", "My Mover", "Über", "Behaviour", "a__b", "../Out"})
    {
        CNA_STUDIO_EXPECT(!game.createBehaviour(name).succeeded());
    }
    CNA_STUDIO_EXPECT(!fs::exists(project.work / "Out.cpp"));
}

CNA_STUDIO_TEST(ANewBehaviourMovesTheWayTheSceneCounts)
{
    GameProject project;
    GameWorkflow game{project.studio};
    project.studio.getScene().setCoordinates(SceneCoordinates::YUp);
    CNA_STUDIO_EXPECT(game.createBehaviour("Walk").succeeded());
    project.studio.getScene().setCoordinates(SceneCoordinates::YDown);
    CNA_STUDIO_EXPECT(game.createBehaviour("Glide").succeeded());
    CNA_STUDIO_EXPECT(project.read(project.root / "Source/Walk.cpp").find("{input().axis(\"MoveX\"), 0.0f, -input().axis(\"MoveY\")}") != std::string::npos);
    CNA_STUDIO_EXPECT(project.read(project.root / "Source/Glide.cpp").find("{input().axis(\"MoveX\"), -input().axis(\"MoveY\"), 0.0f}") != std::string::npos);
    CNA_STUDIO_EXPECT(project.read(project.root / "Source/Glide.hpp").find("speed = 200.0f") != std::string::npos);
    for (const char* file : {"Source/Walk.cpp", "Source/Walk.hpp", "Source/Glide.cpp", "Source/Glide.hpp"}) { CNA_STUDIO_EXPECT(project.read(project.root / file).find('@') == std::string::npos); }
}

CNA_STUDIO_TEST(ABehaviourIsOnItsEntityBeforeItIsBuiltAndUndoTakesItOff)
{
    GameProject project;
    const Uuid cube = project.addCube();
    GameWorkflow game{project.studio};
    CNA_STUDIO_EXPECT(game.createBehaviour("Mover", cube).succeeded());
    CNA_STUDIO_EXPECT(project.studio.getScene().findEntity(cube)->findComponent("My_Game.Mover") != nullptr);
    project.studio.getHistory().undo();
    CNA_STUDIO_EXPECT(project.studio.getScene().findEntity(cube)->findComponent("My_Game.Mover") == nullptr);
    CNA_STUDIO_EXPECT(fs::exists(project.root / "Source/Mover.cpp"));
}

CNA_STUDIO_TEST(ABuildGivesTheScenesValuesTheirTypesAndLosingItLosesNothing)
{
    GameProject project;
    const Uuid cube = project.addCube();
    SceneDocument& scene = project.studio.getScene();
    // As read from a file whose component nobody knows.
    StudioComponent raw{"My_Game.Mover"};
    raw.setProperty("speed", PropertyValue{7.0f});
    raw.setProperty("tint", PropertyValue{StudioVector4{1, 2, 3, 255}});
    raw.setProperty("target", PropertyValue{cube.toString()});
    raw.setProperty("older", PropertyValue{"kept"});
    scene.findEntityForEdit(cube)->addComponent(raw);
    CNA_STUDIO_EXPECT(project.studio.saveScene());
    const std::string untyped = project.read(project.studio.getScenePath());

    project.pretendBuilt(kMover);
    project.studio.refreshGameComponents();
    const StudioComponent* mover = scene.findEntity(cube)->findComponent("My_Game.Mover");
    CNA_STUDIO_EXPECT(mover->getProperty("speed").get<float>() == 7.0f);
    CNA_STUDIO_EXPECT((mover->getProperty("tint").get<StudioColor>() == StudioColor{1, 2, 3, 255}));
    CNA_STUDIO_EXPECT(mover->getProperty("target").get<PropertyValue::EntityReference>().id == cube);
    CNA_STUDIO_EXPECT(mover->getProperty("older").get<std::string>() == "kept");

    // A description that cannot be read leaves the last one standing.
    project.pretendBuilt("{\"id\": \"\"}");
    project.studio.refreshGameComponents();
    CNA_STUDIO_EXPECT(project.studio.getComponentRegistry().contains("My_Game.Mover"));
    CNA_STUDIO_EXPECT(project.log.find("without an id") != std::string::npos);

    // The type goes; the data does not.
    project.pretendBuilt("");
    project.studio.refreshGameComponents();
    CNA_STUDIO_EXPECT(!project.studio.getComponentRegistry().contains("My_Game.Mover"));
    mover = scene.findEntity(cube)->findComponent("My_Game.Mover");
    CNA_STUDIO_EXPECT(mover != nullptr && mover->getProperties().size() == 4);
    CNA_STUDIO_EXPECT(mover->getProperty("target").get<PropertyValue::EntityReference>().id == cube);
    CNA_STUDIO_EXPECT(!untyped.empty());
}

CNA_STUDIO_TEST(AGameCannotTakeTheNameOfAComponentOfStudios)
{
    GameProject project;
    project.pretendBuilt(R"({"id": "CNA.Transform", "properties": []})");
    project.studio.refreshGameComponents();
    CNA_STUDIO_EXPECT(!project.studio.getComponentRegistry().find("CNA.Transform")->properties.empty());
    CNA_STUDIO_EXPECT(project.studio.getGameComponents().empty());
    CNA_STUDIO_EXPECT(project.log.find("another id") != std::string::npos);
}

CNA_STUDIO_TEST(AGameplayBuildFindsItsSdkAndKeepsToAFewCores)
{
    const GameProject project;
    BuildRequest request = makeBuildRequestFromActiveProfile(project.studio.getProject());
    request.gameplay = true;
    CNA_STUDIO_EXPECT(describeBuildProblem(request).find("SDK") != std::string::npos);
    request.gameplaySdk = "/opt/cna sdk";
    const std::vector<BuildStep> steps = planBuild(request);
    CNA_STUDIO_EXPECT(steps.size() == 2);
    const auto has = [](const BuildStep& step, const std::string& argument) {
        return std::find(step.arguments.begin(), step.arguments.end(), argument) != step.arguments.end();
    };
    CNA_STUDIO_EXPECT(has(steps.front(), "-DCMAKE_PREFIX_PATH=/opt/cna sdk"));
    CNA_STUDIO_EXPECT(has(steps.front(), "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"));
    CNA_STUDIO_EXPECT(steps.front().toCommandLine().find("CNA_GRAPHICS_RENDERER") == std::string::npos);
    if (std::getenv("CMAKE_BUILD_PARALLEL_LEVEL") == nullptr) { CNA_STUDIO_EXPECT(steps.back().arguments.back() == "3"); }
    // Asked for, it holds whatever the environment says.
    request.jobs = 7;
    CNA_STUDIO_EXPECT(planBuild(request, StudioBuildKind::Incremental).back().arguments.back() == "7");
}

CNA_STUDIO_TEST(AWebBuildUsesTheOtherSdkAndADirectoryOfItsOwn)
{
    const GameProject project;
    BuildRequest request = makeBuildRequestFromActiveProfile(project.studio.getProject());
    CNA_STUDIO_EXPECT(!describeSystemBuildProblem(request, StudioBuildKind::Web).empty());
    request.gameplay = true;
    request.gameplaySdk = "/opt/sdk";
    // What is missing is named, the first thing to get first.
    CNA_STUDIO_EXPECT(describeSystemBuildProblem(request, StudioBuildKind::Web).find("Emscripten") != std::string::npos);
    request.webToolchain = "/opt/Emscripten.cmake";
    CNA_STUDIO_EXPECT(describeSystemBuildProblem(request, StudioBuildKind::Web).find("SDK for the web") != std::string::npos);
    CNA_STUDIO_EXPECT(planBuild(request, StudioBuildKind::Web).empty());
    request.webSdk = "/opt/sdk-web";
    CNA_STUDIO_EXPECT(describeSystemBuildProblem(request, StudioBuildKind::Web).empty());

    const std::vector<BuildStep> steps = planBuild(request, StudioBuildKind::Web);
    CNA_STUDIO_EXPECT(steps.size() == 3);
    const std::string configure = steps.front().toCommandLine(), install = steps.back().toCommandLine();
    CNA_STUDIO_EXPECT(configure.find("-DCMAKE_TOOLCHAIN_FILE=/opt/Emscripten.cmake") != std::string::npos);
    CNA_STUDIO_EXPECT(configure.find("-DCMAKE_FIND_ROOT_PATH=/opt/sdk-web") != std::string::npos);
    CNA_STUDIO_EXPECT(configure.find("-DCMAKE_PREFIX_PATH=/opt/sdk-web") != std::string::npos);
    CNA_STUDIO_EXPECT(install.find("dist-web") != std::string::npos && install.find("--strip") == std::string::npos);
    // Without a web SDK the ordinary game builds as ever.
    request.webSdk.clear();
    CNA_STUDIO_EXPECT(planBuild(request).size() == 2);

    // The adapter keeps it apart from the build that Play uses, and says what is missing in its own words.
    StudioToolchainReport tools;
    tools.available = true;
    tools.toolchainPath = "/bin/sh";  // Only has to exist: nothing is run.
    tools.gameplaySdk = "/opt/sdk";
    const StudioLanguageAdapter& language = *project.studio.getLanguage();
    CNA_STUDIO_EXPECT(!language.planBuild(project.studio.getProject(), tools, StudioBuildKind::Web, 0).problem.empty());
    tools.webSdk = "/opt/sdk-web";
    tools.webToolchain = "/opt/Emscripten.cmake";
    const StudioBuildJob web = language.planBuild(project.studio.getProject(), tools, StudioBuildKind::Web, 0);
    const StudioBuildJob play = language.planBuild(project.studio.getProject(), tools, StudioBuildKind::Incremental, 0);
    CNA_STUDIO_EXPECT(web.problem.empty() && web.steps.size() == 3 && web.buildDirectory != play.buildDirectory);
}

CNA_STUDIO_TEST(AGameForWindowsIsBuiltWithTheSdkForIt)
{
    const GameProject project;
    BuildRequest request = makeBuildRequestFromActiveProfile(project.studio.getProject());
    CNA_STUDIO_EXPECT(!describeSystemBuildProblem(request, StudioBuildKind::Windows).empty());
    request.gameplay = true;
    request.gameplaySdk = "/opt/sdk";
    CNA_STUDIO_EXPECT(describeSystemBuildProblem(request, StudioBuildKind::Windows).find("MinGW") != std::string::npos);
    request.windowsCompiler = "/usr/bin/x86_64-w64-mingw32-g++";
    CNA_STUDIO_EXPECT(describeSystemBuildProblem(request, StudioBuildKind::Windows).find("SDK for Windows") != std::string::npos);
    CNA_STUDIO_EXPECT(planBuild(request, StudioBuildKind::Windows).empty() && planBuild(request).size() == 2);
    request.windowsSdk = "/opt/sdk-windows";
    const std::vector<BuildStep> steps = planBuild(request, StudioBuildKind::Windows);
    CNA_STUDIO_EXPECT(steps.size() == 3);
    const std::string configure = steps.front().toCommandLine(), install = steps.back().toCommandLine();
    CNA_STUDIO_EXPECT(configure.find("-DCMAKE_TOOLCHAIN_FILE=/opt/sdk-windows/lib/cmake/CnaGameplay/windows.cmake") != std::string::npos);
    CNA_STUDIO_EXPECT(configure.find("-DCMAKE_PREFIX_PATH=/opt/sdk-windows") != std::string::npos);
    CNA_STUDIO_EXPECT(install.find("dist-windows") != std::string::npos && install.find("--strip") != std::string::npos);

    StudioToolchainReport tools;
    tools.available = true;
    tools.toolchainPath = "/bin/sh";  // Only has to exist: nothing is run.
    tools.gameplaySdk = "/opt/sdk";
    const StudioLanguageAdapter& language = *project.studio.getLanguage();
    CNA_STUDIO_EXPECT(!language.planBuild(project.studio.getProject(), tools, StudioBuildKind::Windows, 0).problem.empty());
    tools.windowsSdk = "/opt/sdk-windows";
    tools.windowsCompiler = "/usr/bin/x86_64-w64-mingw32-g++";
    const StudioBuildJob windows = language.planBuild(project.studio.getProject(), tools, StudioBuildKind::Windows, 0);
    const StudioBuildJob play = language.planBuild(project.studio.getProject(), tools, StudioBuildKind::Incremental, 0);
    CNA_STUDIO_EXPECT(windows.problem.empty() && windows.steps.size() == 3 && windows.buildDirectory != play.buildDirectory);
}

CNA_STUDIO_TEST(ExportingAGameplayProjectCopiesWhatIsTheUsers)
{
    GameProject project;
    GameWorkflow game{project.studio};
    CNA_STUDIO_EXPECT(game.createBehaviour("Mover").succeeded());
    project.pretendBuilt(kMover);
    StudioExportRequest request;
    request.outputDirectory = (project.root / "Exported").string();
    project.write("dist-web/index.html", "made");
    project.write("dist-windows/Game.exe", "made");
    const StudioExportResult result = project.studio.getLanguage()->exportStandalone(project.studio.getProject(), request);
    CNA_STUDIO_EXPECT(result.succeeded());
    const fs::path out = project.root / "Exported";
    for (const char* file : {"CMakeLists.txt", "Source/Mover.cpp", "Scenes/Main.cnascene"})
    {
        CNA_STUDIO_EXPECT(project.read(out / file) == project.read(project.root / file) && fs::exists(out / file));
    }
    CNA_STUDIO_EXPECT(!fs::exists(out / "build") && !fs::exists(out / "Exported") && !fs::exists(out / "dist-web") && !fs::exists(out / "dist-windows"));
}

CNA_STUDIO_TEST(AProjectOfStudio1BecomesAGameWithBehavioursAndLosesNothing)
{
    GameProject project{"empty-2d"};
    GameWorkflow game{project.studio};
    CNA_STUDIO_EXPECT(!game.isAvailable() && game.isScenesOnly() && game.canPlay());
    CNA_STUDIO_EXPECT(!game.package());
    CNA_STUDIO_EXPECT(project.log.find("Make It a C++ Game") != std::string::npos);

    const std::string cmake = "# mine\n" + project.read(project.root / "CMakeLists.txt");
    project.write("CMakeLists.txt", cmake);
    project.write("README.md", "my words");
    const std::string main = project.read(project.root / "Source/Main.cpp"), scene = project.read(project.studio.getScenePath());
    CNA_STUDIO_EXPECT(!main.empty());

    // What would be written over stops it before anything is changed.
    const std::string before = project.read(project.made.projectFilePath);
    project.write("Source/Main.cpp.studio-1.0", "older");
    CNA_STUDIO_EXPECT(!game.adoptGameplay().empty());
    CNA_STUDIO_EXPECT(project.read(project.root / "CMakeLists.txt") == cmake && project.read(project.made.projectFilePath) == before);
    fs::remove(project.root / "Source/Main.cpp.studio-1.0");

    CNA_STUDIO_EXPECT_EQ(game.adoptGameplay(), std::string{});
    CNA_STUDIO_EXPECT(project.read(project.root / "CMakeLists.txt.studio-1.0") == cmake && project.read(project.root / "Source/Main.cpp.studio-1.0") == main);
    CNA_STUDIO_EXPECT(!fs::exists(project.root / "Source/Main.cpp"));
    CNA_STUDIO_EXPECT(project.read(project.root / "CMakeLists.txt").find("cna_gameplay_add_game") != std::string::npos);
    CNA_STUDIO_EXPECT(project.read(project.root / "README.md") == "my words" && project.read(project.studio.getScenePath()) == scene);

    StudioContext again;
    GameWorkflow there{again};
    CNA_STUDIO_EXPECT(again.openProject(project.made.projectFilePath) && there.isAvailable() && !there.isScenesOnly());
    CNA_STUDIO_EXPECT(there.createBehaviour("Mover").succeeded());
    CNA_STUDIO_EXPECT(!there.adoptGameplay().empty());
}
