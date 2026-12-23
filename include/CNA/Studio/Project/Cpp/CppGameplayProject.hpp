#pragma once

/**
 * @file CppGameplayProject.hpp
 * @brief C++ projects that use the gameplay runtime: their files, their behaviours, their build.
 *
 * Such a project finds the runtime with `find_package(CnaGameplay)` and builds with ordinary CMake.
 * Everything written here is written once and belongs to the user from then on.
 *
 * SPDX-License-Identifier: MS-PL
 */

#include <string>
#include <vector>

#include "CNA/Studio/Project/LanguageAdapter.hpp"

namespace CNA::Studio
{
    /** @brief The files a new gameplay project starts with, beside its scenes and assets. */
    [[nodiscard]] std::vector<StudioProjectFile> studioGameplayProjectFiles(const StudioProjectScaffold& scaffold);

    /**
     * @brief Where the CnaGameplay SDK is, or empty.
     *
     * `CNA_GAMEPLAY_SDK` in the environment, then `sdk` beside Studio's executable or one level up.
     */
    [[nodiscard]] std::string findGameplaySdk();

    /** @brief The SDK for the browser: `CNA_GAMEPLAY_WEB_SDK`, then `sdk-web` beside @p sdk. Empty when there is none. */
    [[nodiscard]] std::string findGameplayWebSdk(const std::string& sdk);
    /** @brief That for Windows: `CNA_GAMEPLAY_WINDOWS_SDK`, then `sdk-windows`. */
    [[nodiscard]] std::string findGameplayWindowsSdk(const std::string& sdk);
    /** @brief MinGW-w64's compiler for 64-bit Windows, on the PATH. */
    [[nodiscard]] std::string findWindowsCompiler();

    /** @brief Emscripten's toolchain file: by `EMSDK`, by `emcc` on the PATH, or in `~/emsdk`. Empty when there is none. */
    [[nodiscard]] std::string findEmscriptenToolchain();

    /** @brief Writes a behaviour's two files; see StudioLanguageAdapter::createBehaviour. */
    [[nodiscard]] StudioNewBehaviourResult createCppBehaviour(const Project& project, const StudioNewBehaviour& request);

    /**
     * @brief Copies the project's own files -- code, scenes, assets, settings, build -- elsewhere.
     *
     * Such a project already is standalone; what stays behind is what building and Studio left in it.
     */
    [[nodiscard]] StudioExportResult exportGameplayProject(const Project& project, const StudioExportRequest& request);

    /** @brief Reads what the project's CMake build left in @p buildDirectory. */
    [[nodiscard]] StudioBuiltGame readBuiltGame(const std::string& buildDirectory);

    /**
     * @brief What the CMake build of a project with a `CMakeLists.txt` of its own left there.
     *
     * CMake tells it (its File API), when it was asked before configuring: @ref cmakeQueryDirectory.
     * Of several programs it is the one named like the project, else the first of the top directory.
     */
    [[nodiscard]] StudioBuiltGame readBuiltProgram(const std::string& buildDirectory, const std::string& projectName);
    /** @brief A file `codemodel-v2` in here has CMake describe its targets. */
    [[nodiscard]] std::string cmakeQueryDirectory(const std::string& buildDirectory);
}
