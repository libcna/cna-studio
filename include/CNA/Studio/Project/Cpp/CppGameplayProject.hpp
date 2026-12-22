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
}
