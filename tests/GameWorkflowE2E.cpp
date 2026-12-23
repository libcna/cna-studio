// SPDX-License-Identifier: MS-PL
//
// The first playable milestone, through the services both editors use: create a project, build its
// world, write a behaviour, get it wrong, put it right, tune it, play it, lose it to a crash, and run
// the same game without Studio. Needs the CnaGameplay SDK; every wait has an end.
//
//   cna-studio-game-e2e --work-dir=<directory>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

#include "CNA/Studio/Code/DebugAdapter.hpp"
#include "CNA/Studio/Core/Json.hpp"
#include "CNA/Studio/GameWorkflow.hpp"
#include "CNA/Studio/Project/Cpp/CppGameplayProject.hpp"
#include "CNA/Studio/Project/ProjectCreation.hpp"
#include "CNA/Studio/Project/ProjectTemplate.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/EntityArchetypes.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/StudioContext.hpp"

using namespace CNA::Studio;
namespace fs = std::filesystem;

namespace
{
    std::string g_log;

    [[noreturn]] void fail(const std::string& what)
    {
        std::cerr << "FAILED: " << what << "\n--- log ---\n" << g_log;
        std::exit(1);
    }
    void expect(bool condition, const std::string& what)
    {
        if (!condition) { fail(what); }
        std::cout << "ok: " << what << std::endl;
    }

    std::string read(const fs::path& path)
    {
        std::ifstream stream{path, std::ios::binary};
        std::ostringstream text;
        text << stream.rdbuf();
        return text.str();
    }
    void write(const fs::path& path, const std::string& text) { std::ofstream{path, std::ios::binary} << text; }
    std::string replaced(std::string text, const std::string& from, const std::string& to)
    {
        const std::size_t at = text.find(from);
        if (at == std::string::npos) { fail("the generated behaviour no longer contains '" + from + "'"); }
        return text.replace(at, from.size(), to);
    }

    template <typename Condition>
    bool waitFor(GameWorkflow& game, int seconds, Condition condition)
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds{seconds};
        while (std::chrono::steady_clock::now() < end)
        {
            game.poll();
            if (condition()) { return true; }
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        return false;
    }

    Uuid create(StudioContext& studio, const char* archetype, const char* name, StudioVector3 position, StudioVector3 scale)
    {
        const StudioEntityArchetype* kind = studioFindEntityArchetype(archetype);
        if (kind == nullptr) { fail(std::string{"no archetype "} + archetype); }
        StudioEntity entity = studioMakeArchetypeEntity(*kind, studio.getComponentRegistry());
        const Uuid id = entity.getId();
        studio.execute(std::make_unique<CreateEntityCommand>(studio.getScene(), std::move(entity)));
        studio.execute(std::make_unique<RenameEntityCommand>(studio.getScene(), id, name));
        const char* transform = BuiltinComponentIds::kTransform;
        studio.execute(std::make_unique<SetPropertyCommand>(studio.getScene(), id, transform, "position", PropertyValue{position}));
        studio.execute(std::make_unique<SetPropertyCommand>(studio.getScene(), id, transform, "scale", PropertyValue{scale}));
        return id;
    }

    /** @brief Where an entity was when the game that @ref playAlone ran ended, along X, Y or Z. */
    double placeOf(const fs::path& world, const char* name, std::size_t axis)
    {
        const JsonParseResult parsed = Json::parse(read(world));
        for (const JsonValue& entity : parsed.value["entities"].getElements())
        {
            if (entity["name"].asString() == name) { return entity["position"].getElements().at(axis).asNumber(); }
        }
        fail(std::string{"the game has no "} + name);
    }

    /** @brief Runs the built game the way a player would, without Studio, and returns the cube's x. */
    double playAlone(const std::string& executable, const fs::path& work, const std::string& name)
    {
        write(work / "keys.txt", "10 +D\n70 -D\n");
        const fs::path world = work / (name + ".json");
        fs::remove(world);
        const std::string command = "\"" + executable + "\" --headless --lockstep --frames=90 \"--input-script="
                                  + (work / "keys.txt").string() + "\" \"--dump-world=" + world.string() + "\" > \""
                                  + (work / (name + ".log")).string() + "\" 2>&1";
        if (std::system(command.c_str()) != 0) { fail("the game failed on its own:\n" + read(work / (name + ".log"))); }
        return placeOf(world, "Cube", 0);
    }
}

int main(int argc, char** argv)
{
    fs::path work;
    for (int i = 1; i < argc; ++i)
    {
        const std::string argument = argv[i];
        if (argument.rfind("--work-dir=", 0) == 0) { work = argument.substr(11); }
    }
    if (work.empty()) { std::cerr << "--work-dir=<directory> is required\n"; return 2; }
    if (findGameplaySdk().empty()) { fail("no CnaGameplay SDK; build the cna-game-sdk target first"); }
    work = fs::absolute(work);
    fs::remove_all(work);
    fs::create_directories(work);

    // --- A project ---------------------------------------------------------------------------------
    StudioTemplateCatalogue templates;
    for (const std::string& path : studioTemplateSearchPaths(argv[0])) { (void)templates.addSearchPath(path); }
    const std::string root = (work / "Walking Cube").string();  // A space, because users have them.
    const StudioNewProjectResult made =
        createStudioProject({"Walking Cube", root, "game-3d", ""}, templates, studioBuiltInLanguages());
    for (const auto& problem : made.problems) { g_log += problem.message + "\n"; }
    expect(made.succeeded(), "a project is created from the 3D Game template");

    StudioContext studio;
    studio.setLogSink([](LogSeverity, const std::string& line) { g_log += line + "\n"; });
    expect(studio.openProject(made.projectFilePath) && studio.getScene().getCoordinates() == SceneCoordinates::YUp,
           "it opens with a +Y up scene");

    // --- Its world ---------------------------------------------------------------------------------
    create(studio, "mesh.plane", "Floor", {0, 0, 0}, {12, 1, 12});
    const Uuid cube = create(studio, "mesh.box", "Cube", {0, 0.5f, 0}, {1, 1, 1});
    const Uuid crate = create(studio, "mesh.box", "Crate", {4, 3, 0}, {1, 1, 1});
    for (const char* part : {BuiltinComponentIds::kBoxCollider, BuiltinComponentIds::kRigidBody})
    {
        studio.execute(std::make_unique<AddComponentCommand>(studio.getScene(), studio.getComponentRegistry(), crate, part));
    }

    // --- Its code, first wrong, then right ---------------------------------------------------------
    GameWorkflow game{studio};
    const StudioNewBehaviourResult behaviour = game.createBehaviour("Mover", cube);
    expect(behaviour.succeeded() && studio.getScene().findEntity(cube)->findComponent(behaviour.componentId) != nullptr,
           "a new behaviour is written and sits on the cube");
    expect(!game.createBehaviour("Mover").succeeded(), "a second one of that name is refused, so no code is overwritten");

    const fs::path source = fs::path{root} / "Source/Mover.cpp";
    const std::string good = read(source);
    write(source, replaced(good, "transform().translate", "transform().tranzlate"));
    expect(game.play(), "Play saves and starts a build");
    expect(waitFor(game, 180, [&] { return game.state() != GameWorkflow::State::Building; }), "the build ends");
    expect(game.lastBuildSucceeded() == false && game.state() == GameWorkflow::State::Idle, "code that does not compile does not play");
    bool located = false;
    for (const BuildDiagnostic& entry : game.diagnostics().entries)
    {
        located = located || (entry.severity == BuildDiagnosticSeverity::Error && entry.line > 0
                              && entry.file == "Source/Mover.cpp");
    }
    expect(located, "the error names the file, as the project knows it, and the line");
    expect(studio.saveScene() && studio.getScene().getEntityCount() == 5, "the editor goes on: the scene saves");

    const fs::path lists = fs::path{root} / "CMakeLists.txt";
    const std::string rightLists = read(lists);
    write(lists, "cmake_minimum_required(VERSION 99.0)\n" + rightLists);
    expect(game.build() && waitFor(game, 180, [&] { return game.state() != GameWorkflow::State::Building; }) && game.lastBuildSucceeded() == false, "a CMake that is too old builds nothing");
    const auto& found = game.diagnostics().entries;
    expect(!found.empty() && found.front().file == "CMakeLists.txt" && found.front().line == 1 && found.front().message.starts_with("CMake 99.0 or higher is required"), "and that is what the problem says");
    write(lists, rightLists);

    write(source, good);
    expect(game.build() && waitFor(game, 180, [&] { return game.state() != GameWorkflow::State::Building; })
               && game.lastBuildSucceeded() == true, "the corrected code builds");

    // --- Its fields --------------------------------------------------------------------------------
    const ComponentDescriptor* descriptor = studio.getComponentRegistry().find(behaviour.componentId);
    const PropertyDescriptor* speed = descriptor != nullptr ? descriptor->findProperty("speed") : nullptr;
    expect(speed != nullptr && speed->type == PropertyType::Float && speed->maximum == 20.0 && speed->defaultValue.get<float>() == 3.0f,
           "the Inspector knows the speed field, its range and its default");

    const auto speedNow = [&] {
        return studio.getScene().findEntity(cube)->findComponent(behaviour.componentId)->getPropertyOrDefault(
            "speed", studio.getComponentRegistry().find(behaviour.componentId)).get<float>();
    };
    studio.execute(std::make_unique<SetPropertyCommand>(studio.getScene(), cube, behaviour.componentId, "speed", PropertyValue{6.0f}));
    studio.getHistory().undo();
    expect(speedNow() == 3.0f, "undo brings the default speed back");
    studio.getHistory().redo();
    expect(speedNow() == 6.0f && studio.saveScene(), "redo sets it again, and it saves");
    {
        StudioContext again;
        expect(again.openProject(made.projectFilePath), "a new Studio opens the project");
        const StudioComponent* component = again.getScene().findEntity(cube)->findComponent(behaviour.componentId);
        expect(again.getComponentRegistry().contains(behaviour.componentId) && component->getProperty("speed").get<float>() == 6.0f,
               "it knows the component without building, and the saved speed");
    }

    // --- The game, alone ---------------------------------------------------------------------------
    const std::string executable = studio.getLanguage()->builtGame(studio.getProject()).executable;
    const auto builtAt = fs::last_write_time(executable);
    expect(std::fabs(playAlone(executable, work, "speed-6") - 6.0) < 0.01, "60 steps at speed 6 move the cube by 6");
    expect(std::fabs(placeOf(work / "speed-6.json", "Crate", 1) - 0.5) < 0.02, "and a crate with a body has fallen on the floor");
    studio.execute(std::make_unique<SetPropertyCommand>(studio.getScene(), cube, behaviour.componentId, "speed", PropertyValue{2.0f}));
    expect(studio.saveScene() && std::fabs(playAlone(executable, work, "speed-2") - 2.0) < 0.01 && fs::last_write_time(executable) == builtAt,
           "another speed needs no build");

    // --- The game, played from Studio --------------------------------------------------------------
    const std::string sceneBefore = read(studio.getScenePath());
    game.setGameArguments({"--headless"});
    expect(game.play() && waitFor(game, 120, [&] { return game.state() == GameWorkflow::State::Playing; }), "Play builds and starts the game");
    expect(waitFor(game, 20, [&] { return !game.player().getReportedBackend().empty(); }), "the game reports for duty");
    expect(game.setPaused(true) && game.stepFrame() && game.setPaused(false), "it pauses, steps and resumes");
    expect(game.mirrorEdit(cube, behaviour.componentId, "speed", PropertyValue{9.0f}), "a property edit reaches the running game");
    expect(waitFor(game, 20, [&] { return !game.frameStats().getMembers().empty(); }), "it sends frame statistics");
    game.stop();
    expect(game.state() == GameWorkflow::State::Idle && !game.player().isRunning(), "Stop ends it");
    expect(read(studio.getScenePath()) == sceneBefore && speedNow() == 2.0f, "and discards what happened in the game");

    // --- The game as a web page, where there is what it takes ----------------------------------------
    if (!findGameplayWebSdk(findGameplaySdk()).empty() && !findEmscriptenToolchain().empty())
    {
        const std::string played = studio.getLanguage()->builtGame(studio.getProject()).executable;
        expect(game.package(StudioBuildKind::Web) && waitFor(game, 300, [&] { return game.state() != GameWorkflow::State::Building; }) && game.lastBuildSucceeded() == true,
               "Studio makes a web page of it");
        for (const char* part : {"index.html", "index.js", "index.wasm", "index.data", "Licenses"}) { expect(fs::exists(fs::path{root} / "dist-web" / part), std::string{"the page has its "} + part); }
        expect(read(fs::path{root} / "dist-web/index.html").find("Walking Cube") != std::string::npos, "and the name of the project");
        expect(read(fs::path{root} / "dist-web/index.data").find("Main.cnascene") != std::string::npos
                   || read(fs::path{root} / "dist-web/index.js").find("/Scenes/Main.cnascene") != std::string::npos, "and its scene");
        expect(studio.getComponentRegistry().contains(behaviour.componentId) && studio.getLanguage()->builtGame(studio.getProject()).executable == played,
               "what Play uses is left as it was");
    }
    else { std::cout << "no SDK for the web or no Emscripten: the web page was not tried\n"; }

    if (!findGameplayWindowsSdk(findGameplaySdk()).empty() && !findWindowsCompiler().empty())
    {
        expect(game.package(StudioBuildKind::Windows) && waitFor(game, 300, [&] { return game.state() != GameWorkflow::State::Building; }) && game.lastBuildSucceeded() == true,
               "Studio makes a game for Windows of it");
        for (const char* part : {"SDL3.dll", "Scenes/Main.cnascene", "Licenses"}) { expect(fs::exists(fs::path{root} / "dist-windows" / part), std::string{"the game for Windows has its "} + part); }
        expect(read(fs::path{root} / "dist-windows" / (fs::path{executable}.filename().string() + ".exe")).starts_with("MZ"), "and its program");
    }
    else { std::cout << "no SDK for Windows or no MinGW-w64: the game for Windows was not tried\n"; }

    // --- A game that crashes -----------------------------------------------------------------------
    write(source, replaced(good, "    const Vector3 direction", "    std::abort();\n    const Vector3 direction"));
    write(source, "#include <cstdlib>\n" + read(source));
    expect(game.play() && waitFor(game, 180, [&] { return game.state() == GameWorkflow::State::Playing; }), "a game with a fatal bug starts");
    const bool ended = waitFor(game, 20, [&] { return game.state() == GameWorkflow::State::Idle; });
    expect(ended && game.lastFailure().find("SIGABRT") != std::string::npos, "its end is noticed and named: " + game.lastFailure());
    expect(studio.saveScene(), "Studio is still there");

    // --- A game that never comes back ----------------------------------------------------------------
    write(source, replaced(good, "    const Vector3 direction", "    static int calls = 0;\n    static volatile bool forever = true;\n    if (++calls > 3) { while (forever) {} }\n    const Vector3 direction"));
    expect(game.play() && waitFor(game, 180, [&] { return game.state() == GameWorkflow::State::Playing; }) && game.isAnswering(), "a game with an endless loop starts");
    expect(waitFor(game, 30, [&] { return !game.isAnswering(); }) && game.state() == GameWorkflow::State::Playing, "its silence is noticed");
    const auto asked = std::chrono::steady_clock::now();
    game.stop();
    expect(game.state() == GameWorkflow::State::Idle && !game.player().isRunning() && std::chrono::steady_clock::now() - asked < std::chrono::seconds{2}, "and Stop ends it at once");

    // One that is only busy for a while.
    write(source, replaced(good, "    const Vector3 direction", "    static float played = 0.0f;\n    if (played < 1.0f && (played += elapsed) >= 1.0f) { std::this_thread::sleep_for(std::chrono::seconds{8}); }\n    const Vector3 direction"));
    write(source, "#include <chrono>\n#include <thread>\n" + read(source));
    expect(game.play() && waitFor(game, 180, [&] { return game.state() == GameWorkflow::State::Playing; }) && waitFor(game, 30, [&] { return !game.isAnswering(); }), "a busy game is silent after its frames, too");
    expect(waitFor(game, 15, [&] { return game.isAnswering(); }) && g_log.find("The game answers again.") != std::string::npos, "and when it answers again, that is told");
    game.stop();

    // --- A behaviour that is gone ------------------------------------------------------------------
    fs::remove(source);
    fs::remove(fs::path{root} / "Source/Mover.hpp");
    expect(game.build() && waitFor(game, 180, [&] { return game.state() != GameWorkflow::State::Building; })
               && game.lastBuildSucceeded() == true, "the game builds without its behaviour");
    expect(!studio.getComponentRegistry().contains(behaviour.componentId) && studio.saveScene()
               && read(studio.getScenePath()) == sceneBefore, "the component is unknown now, and its data stays in the scene");

    // --- A project of Studio 1.0, made a game ------------------------------------------------------
    const StudioNewProjectResult old = createStudioProject({"Old Project", (work / "Old Project").string(), "basic-sample", ""}, templates, studioBuiltInLanguages());
    StudioContext second;
    second.setLogSink([](LogSeverity, const std::string& line) { g_log += line + "\n"; });
    GameWorkflow oldGame{second};
    expect(old.succeeded() && second.openProject(old.projectFilePath) && oldGame.isScenesOnly(), "a project without behaviours opens");
    expect(oldGame.adoptGameplay().empty() && second.openProject(old.projectFilePath) && oldGame.isAvailable(), "it is made a game");
    const StudioNewBehaviourResult drifter = oldGame.createBehaviour("Drifter");
    expect(drifter.succeeded(), "which can have a behaviour");
    oldGame.setGameArguments({"--headless"});
    expect(oldGame.play() && waitFor(oldGame, 180, [&] { return oldGame.state() == GameWorkflow::State::Playing; }), "and builds and runs");
    expect(second.getComponentRegistry().find(drifter.componentId) != nullptr, "with that behaviour in it");
    oldGame.stop();

    // --- A game that is a program of its own, with a CMakeLists.txt of its own -----------------------
    const fs::path own = work / "Own Program";
    fs::create_directories(own / "code");
    write(own / "Own Program.cnaproject", R"({"formatVersion": 1, "name": "Own Program", "kind": "XnaCompatible"})");
    write(own / "CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(Own LANGUAGES CXX)\nadd_executable(helper code/helper.cpp)\n"
                                  "set_target_properties(helper PROPERTIES RUNTIME_OUTPUT_DIRECTORY \"${CMAKE_BINARY_DIR}/tools\")\nadd_executable(Own_Program code/main.cpp)\n");
    write(own / "code/helper.cpp", "int main() { return 1; }\n");
    write(own / "code/main.cpp", "#include <chrono>\n#include <fstream>\n#include <thread>\nint main() { std::ofstream{\"" + (own / "ran").string()
                                 + "\"} << 1;\nint answer = 6 * 7;\nstd::this_thread::sleep_for(std::chrono::seconds{30 + answer * 0}); }\n");
    StudioContext third;
    third.setLogSink([](LogSeverity, const std::string& line) { g_log += line + "\n"; });
    GameWorkflow ownGame{third};
    expect(third.openProject((own / "Own Program.cnaproject").string()) && ownGame.canPlay() && !ownGame.isAvailable(), "a project with its own program opens");
    expect(ownGame.play() && waitFor(ownGame, 120, [&] { return ownGame.state() == GameWorkflow::State::Playing; }), "it is built and started");
    expect(waitFor(ownGame, 10, [&] { return fs::exists(own / "ran"); }), "and it is that program that runs, not its helper");
    ownGame.stop();
    expect(ownGame.state() == GameWorkflow::State::Idle && !ownGame.player().isRunning(), "Stop ends it too");
    if (!findDebuggers().empty())
    {
        ownGame.breakpoints().toggle((own / "code/main.cpp").string(), 4);  // Counted from 0.
        const auto halted = [&] { return ownGame.debugger().isHalted() && !ownGame.debugger().frames().empty(); };
        expect(ownGame.canDebug() && ownGame.debug() && waitFor(ownGame, 120, halted), "it can be debugged and halts at a breakpoint");
        expect(ownGame.debugger().frames().front().line == 4, "at that line");
        ownGame.stop();
        expect(ownGame.state() == GameWorkflow::State::Idle && !ownGame.debugger().isActive() && !ownGame.player().isRunning(), "and Stop ends it halted");
    }

    // The template of such a game finds CNA in the SDK beside Studio.
    const StudioNewProjectResult xna = createStudioProject({"Plain", (work / "Plain").string(), "xna-compatible", ""}, templates, studioBuiltInLanguages());
    StudioContext fourth;
    fourth.setLogSink([](LogSeverity, const std::string& line) { g_log += line + "\n"; });
    GameWorkflow plain{fourth};
    expect(xna.succeeded() && fourth.openProject(xna.projectFilePath) && plain.build(), "a plain CNA game is made and its build starts");
    expect(waitFor(plain, 240, [&] { return plain.state() != GameWorkflow::State::Building; }) && plain.lastBuildSucceeded() == true
               && !fourth.getLanguage()->builtGame(fourth.getProject()).executable.empty(), "and succeeds without a checkout of CNA");

    std::cout << "the whole workflow works\n";
    return 0;
}
