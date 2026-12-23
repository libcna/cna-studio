// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Project/Cpp/CppGameplayProject.hpp"
#include "CNA/Studio/Project/Cpp/CppToolchain.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string_view>

#include "CNA/Studio/Core/Json.hpp"
#include "CNA/Studio/Core/StudioFileWrite.hpp"
#include "CNA/Studio/Project/Project.hpp"
#include "CNA/Studio/Project/ProjectPackaging.hpp"

namespace CNA::Studio
{
    namespace
    {
        namespace fs = std::filesystem;

        constexpr const char* kGameCMakeLists = R"(cmake_minimum_required(VERSION 3.30)
project(@TARGET@ LANGUAGES CXX)

# This file is yours; CNA Studio does not write to it again. Every .cpp file under Source is built.
#
#   cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=<CnaGameplay SDK>
#   cmake --build build
#   cmake --install build --prefix dist --strip   # a directory that runs on its own

find_package(CnaGameplay 0.1 REQUIRED CONFIG)

cna_gameplay_add_game(@TARGET@)
)";

        constexpr const char* kGameReadme = R"(# @NAME@

A game made with CNA. Building it needs CMake 3.30, a C++23 compiler, zlib and zstd with their
development files, and the CnaGameplay SDK; CNA Studio is not needed.

```
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=<CnaGameplay SDK>
cmake --build build
./build/@TARGET@
cmake --install build --prefix dist --strip
```

| Path | |
|------|---|
| `Source/` | The game's code. Every `.cpp` file here is built |
| `Scenes/` | Scenes, edited in CNA Studio |
| `Assets/` | Textures, models, materials and sounds |
| `Settings/Input.json` | Optional: which keys and buttons the input actions are |
| `CMakeLists.txt` | The build |

`dist` holds the finished game: the executable, its libraries, scenes and assets.
)";

        constexpr const char* kBehaviourHeader = R"(#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

class @CLASS@ final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<@CLASS@>& type);

    float speed = @SPEED@;

protected:
    void onUpdate(float elapsed) override;
};
)";

        // The id is what scenes store. It stays when the class is renamed.
        constexpr const char* kBehaviourSource = R"(#include "@CLASS@.hpp"

#include "CNA/Gameplay/Input.hpp"

using namespace CNA::Gameplay;

// Scenes refer to this component by its id. Keep the id when you rename the class.
CNA_GAMEPLAY_COMPONENT(@CLASS@, "@ID@")

void @CLASS@::describe(ComponentType<@CLASS@>& type)
{
    // What is listed here appears in the Inspector.
    type.field("speed", &@CLASS@::speed).range(0.0f, @FASTEST@).tooltip("@UNITS@ per second");
}

void @CLASS@::onUpdate(float elapsed)
{
    const Vector3 direction{@DIRECTION@};
    transform().translate(direction * (speed * elapsed));
}
)";

        std::string filled(std::string text, std::initializer_list<std::pair<std::string_view, std::string>> values)
        {
            for (const auto& [name, value] : values)
            {
                for (std::size_t at = text.find(name); at != std::string::npos; at = text.find(name, at + value.size()))
                {
                    text.replace(at, name.size(), value);
                }
            }
            return text;
        }

        bool isIdentifier(std::string_view name)
        {
            const auto letter = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };
            return !name.empty() && letter(name.front())
                && std::all_of(name.begin(), name.end(), [&](char c) { return letter(c) || c == '_' || (c >= '0' && c <= '9'); })
                && name.find("__") == std::string_view::npos;
        }

        /** @brief Words that C++ keeps for itself, and names the generated file already uses. */
        bool isTaken(std::string_view name)
        {
            static constexpr std::array words = std::to_array<std::string_view>({
                "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "break", "case", "catch", "char",
                "char8_t", "char16_t", "char32_t", "class", "compl", "concept", "const", "consteval", "constexpr", "constinit",
                "const_cast", "continue", "co_await", "co_return", "co_yield", "decltype", "default", "delete", "do", "double",
                "dynamic_cast", "else", "enum", "explicit", "export", "extern", "false", "float", "for", "friend", "goto", "if",
                "inline", "int", "long", "mutable", "namespace", "new", "noexcept", "not", "not_eq", "nullptr", "operator", "or",
                "or_eq", "private", "protected", "public", "register", "reinterpret_cast", "requires", "return", "short", "signed",
                "sizeof", "static", "static_assert", "static_cast", "struct", "switch", "template", "this", "thread_local", "throw",
                "true", "try", "typedef", "typeid", "typename", "union", "unsigned", "using", "virtual", "void", "volatile",
                "wchar_t", "while", "xor", "xor_eq", "main", "std", "CNA"});
            // Unqualified, these would mean two things below `using namespace CNA::Gameplay`.
            static constexpr std::array runtime = std::to_array<std::string_view>({
                "Behaviour", "Component", "ComponentType", "ComponentTypes", "ComponentTypeInfo", "Entity", "World", "Input",
                "InputMap", "Transform", "Camera", "Light", "Vector2", "Vector3", "Vector4", "Quaternion", "Color", "Matrix"});
            return std::find(words.begin(), words.end(), name) != words.end()
                || std::find(runtime.begin(), runtime.end(), name) != runtime.end();
        }

        /** @brief Whether @p directory has a file of this name in any case: other systems see one file. */
        bool hasFile(const fs::path& directory, const std::string& name)
        {
            const auto lower = [](std::string text) {
                std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                return text;
            };
            std::error_code code;
            for (const fs::directory_entry& entry : fs::directory_iterator{directory, code})
            {
                if (lower(entry.path().filename().generic_string()) == lower(name)) { return true; }
            }
            return false;
        }
    }

    std::vector<StudioProjectFile> studioGameplayProjectFiles(const StudioProjectScaffold& scaffold)
    {
        const std::string target = studioExportTargetName(scaffold.projectName);
        return {
            {"CMakeLists.txt", filled(kGameCMakeLists, {{"@TARGET@", target}})},
            {"README.md", filled(kGameReadme, {{"@TARGET@", target}, {"@NAME@", scaffold.projectName}})},
            {".gitignore", "/build/\n/dist/\n/dist-web/\n/dist-windows/\n/Captures/\n"},
            // The directory has to exist for the first behaviour and for version control to keep it.
            {"Source/.gitkeep", ""},
        };
    }

    namespace
    {
        bool isSdk(const fs::path& directory)
        {
            std::error_code ignored;
            return fs::is_regular_file(directory / "lib/cmake/CnaGameplay/CnaGameplayConfig.cmake", ignored)
                   || fs::is_regular_file(directory / "lib64/cmake/CnaGameplay/CnaGameplayConfig.cmake", ignored);
        }
        std::string fromEnvironment(const char* name)
        {
            const char* value = std::getenv(name);
            return value != nullptr ? value : std::string{};
        }
        /** @brief The SDK for another system: where the environment says, else beside the one for this. */
        std::string sdkFor(const char* variable, const std::string& sdk, const char* name)
        {
            for (const fs::path& candidate : {fs::path{fromEnvironment(variable)}, sdk.empty() ? fs::path{} : fs::path{sdk}.parent_path() / name})
            {
                if (!candidate.empty() && isSdk(candidate)) { return candidate.lexically_normal().generic_string(); }
            }
            return {};
        }
    }

    std::string findGameplayWebSdk(const std::string& sdk) { return sdkFor("CNA_GAMEPLAY_WEB_SDK", sdk, "sdk-web"); }
    std::string findGameplayWindowsSdk(const std::string& sdk) { return sdkFor("CNA_GAMEPLAY_WINDOWS_SDK", sdk, "sdk-windows"); }
    std::string findWindowsCompiler() { return findProgram("x86_64-w64-mingw32-g++"); }

    std::string findEmscriptenToolchain()
    {
        std::vector<fs::path> places;
        if (const std::string named = fromEnvironment("EMSDK"); !named.empty()) { places.push_back(fs::path{named} / "upstream/emscripten"); }
        std::error_code ignored;
        if (const std::string compiler = findProgram("emcc"); !compiler.empty()) { places.push_back(fs::weakly_canonical(compiler, ignored).parent_path()); }
        if (const std::string home = fromEnvironment("HOME"); !home.empty()) { places.push_back(fs::path{home} / "emsdk/upstream/emscripten"); }
        for (const fs::path& place : places)
        {
            const fs::path file = place / "cmake/Modules/Platform/Emscripten.cmake";
            if (fs::is_regular_file(file, ignored)) { return file.lexically_normal().generic_string(); }
        }
        return {};
    }

    std::string findGameplaySdk()
    {
        std::vector<fs::path> candidates;
        if (const char* named = std::getenv("CNA_GAMEPLAY_SDK"); named != nullptr && *named != '\0') { candidates.emplace_back(named); }
#if defined(__linux__)
        std::error_code code;
        if (const fs::path self = fs::read_symlink("/proc/self/exe", code); !code)
        {
            candidates.push_back(self.parent_path() / "sdk");
            candidates.push_back(self.parent_path().parent_path() / "sdk");
        }
#endif
        for (const fs::path& candidate : candidates)
        {
            if (isSdk(candidate)) { return candidate.lexically_normal().generic_string(); }
        }
        return {};
    }

    StudioNewBehaviourResult createCppBehaviour(const Project& project, const StudioNewBehaviour& request)
    {
        StudioNewBehaviourResult result;
        if (!isIdentifier(request.name))
        {
            result.problem = "'" + request.name + "' cannot be a C++ class name: use letters, digits and single underscores, starting with a letter.";
            return result;
        }
        if (isTaken(request.name))
        {
            result.problem = "'" + request.name + "' already means something in C++ or in the gameplay runtime.";
            return result;
        }

        const fs::path directory = fs::path{project.getRootPath()} / "Source";
        std::error_code code;
        fs::create_directories(directory, code);
        if (code)
        {
            result.problem = "cannot create '" + directory.generic_string() + "': " + code.message();
            return result;
        }
        for (const char* extension : {".hpp", ".cpp"})
        {
            if (hasFile(directory, request.name + extension))
            {
                result.problem = "Source/" + request.name + extension + " already exists. Studio does not overwrite your code.";
                return result;
            }
        }

        const std::string id = studioExportTargetName(project.getName()) + "." + request.name;
        const std::array files{std::pair{".hpp", kBehaviourHeader}, std::pair{".cpp", kBehaviourSource}};
        for (const auto& [extension, text] : files)
        {
            const std::string relative = "Source/" + request.name + extension;
            const StudioFileWriteResult wrote = studioWriteFileAtomically(
                fs::path{project.getRootPath()} / relative, filled(text, {{"@CLASS@", request.name},
                                                                               {"@ID@", id},
                                                                               {"@SPEED@", request.flat ? "200.0f" : "3.0f"},
                                                                               {"@FASTEST@", request.flat ? "2000.0f" : "20.0f"},
                                                                               {"@UNITS@", request.flat ? "Pixels" : "Units"},
                                                                               {"@DIRECTION@", request.flat ? R"(input().axis("MoveX"), -input().axis("MoveY"), 0.0f)" : R"(input().axis("MoveX"), 0.0f, -input().axis("MoveY"))"}}));
            if (!wrote.succeeded)
            {
                result.problem = wrote.error;
                return result;
            }
            result.writtenFiles.push_back(relative);
        }
        result.componentId = id;
        return result;
    }

    StudioExportResult exportGameplayProject(const Project& project, const StudioExportRequest& request)
    {
        StudioExportResult result;
        if (request.outputDirectory.empty()) { result.errorMessage = "no output directory was given"; return result; }
        std::error_code code;
        const fs::path from = fs::weakly_canonical(project.getRootPath(), code);
        const fs::path to = fs::weakly_canonical(request.outputDirectory, code);
        if (fs::exists(to, code) && !fs::is_empty(to, code) && !request.overwrite)
        {
            result.errorMessage = "'" + to.generic_string() + "' already has something in it. Export to an empty directory, or ask for it to be overwritten.";
            return result;
        }
        std::vector<fs::path> files;
        for (fs::recursive_directory_iterator it{from, code}, end; !code && it != end; it.increment(code))
        {
            if (it->is_directory(code))
            {
                const std::string name = it->path().filename().generic_string();
                const bool top = it.depth() == 0;
                if (fs::equivalent(it->path(), to, code) || (top && (name.front() == '.' || name == "build" || name.starts_with("dist-") || name == "dist" || name == "Exported" || name == "Captures")))
                {
                    it.disable_recursion_pending();
                }
                code.clear();
            }
            else if (it->is_regular_file(code)) { files.push_back(it->path()); }
        }
        std::sort(files.begin(), files.end());
        for (const fs::path& file : files)
        {
            const fs::path relative = file.lexically_relative(from);
            fs::create_directories((to / relative).parent_path(), code);
            if (!code) { fs::copy_file(file, to / relative, fs::copy_options::overwrite_existing, code); }
            if (code)
            {
                result.errorMessage = "cannot write '" + (to / relative).generic_string() + "': " + code.message();
                return result;
            }
            result.writtenFiles.push_back(relative.generic_string());
        }
        return result;
    }

    StudioBuiltGame readBuiltGame(const std::string& buildDirectory)
    {
        StudioBuiltGame game;
        std::ifstream stream{fs::path{buildDirectory} / "cna-game.json", std::ios::binary};
        if (!stream) { return game; }
        std::ostringstream text;
        text << stream.rdbuf();
        const JsonParseResult parsed = Json::parse(text.str());
        if (!parsed.succeeded) { return game; }

        // The build describes itself when it is configured. The files are there once it succeeded.
        const std::string executable = parsed.value["executable"].asString();
        const std::string components = parsed.value["components"].asString();
        std::error_code code;
        if (fs::is_regular_file(executable, code)) { game.executable = executable; }
        if (fs::is_regular_file(components, code)) { game.componentMetadata = components; }
        if (fs::is_regular_file(fs::path{buildDirectory} / "compile_commands.json", code)) { game.compileCommandsDirectory = buildDirectory; }
        return game;
    }

    std::string cmakeQueryDirectory(const std::string& buildDirectory) { return (fs::path{buildDirectory} / ".cmake/api/v1/query").generic_string(); }

    StudioBuiltGame readBuiltProgram(const std::string& buildDirectory, const std::string& projectName)
    {
        StudioBuiltGame game;
        const fs::path reply = fs::path{buildDirectory} / ".cmake/api/v1/reply";
        const auto read = [&reply](const std::string& name) {
            std::ifstream stream{reply / name, std::ios::binary};
            std::ostringstream text;
            text << stream.rdbuf();
            const JsonParseResult parsed = Json::parse(text.str());
            return parsed.succeeded ? parsed.value : JsonValue::makeObject();
        };
        // The newest index has the greatest name; that is what the API promises.
        std::string index;
        std::error_code code;
        for (const fs::directory_entry& entry : fs::directory_iterator{reply, code})
        {
            const std::string name = entry.path().filename().string();
            if (name.starts_with("index-") && name > index) { index = name; }
        }
        if (index.empty()) { return game; }
        const std::string model = read(index)["reply"]["codemodel-v2"]["jsonFile"].asString();
        if (model.empty()) { return game; }
        const JsonValue configurations = read(model)["configurations"];
        if (configurations.getElements().empty()) { return game; }
        const JsonValue& configuration = configurations.getElements().front();
        const std::string wanted = studioExportTargetName(projectName);
        for (const JsonValue& entry : configuration["targets"].getElements())
        {
            const std::size_t at = static_cast<std::size_t>(entry["directoryIndex"].asNumber());
            const auto& directories = configuration["directories"].getElements();
            if (at >= directories.size() || directories[at]["source"].asString() != ".") { continue; }
            const JsonValue target = read(entry["jsonFile"].asString());
            if (target["type"].asString() != "EXECUTABLE" || target["artifacts"].getElements().empty()) { continue; }
            const fs::path program = (fs::path{buildDirectory} / target["artifacts"].getElements().front()["path"].asString()).lexically_normal();
            if (!fs::is_regular_file(program, code)) { continue; }
            const bool named = entry["name"].asString() == wanted;
            if (named || game.executable.empty()) { game.executable = program.generic_string(); }
            if (named) { break; }
        }
        if (fs::is_regular_file(fs::path{buildDirectory} / "compile_commands.json", code)) { game.compileCommandsDirectory = buildDirectory; }
        return game;
    }
}
