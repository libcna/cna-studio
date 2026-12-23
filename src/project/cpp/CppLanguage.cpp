// SPDX-License-Identifier: MS-PL
/**
 * @file CppLanguage.cpp
 * @brief The C++ adapter: the language seam filled in by CMake, unchanged.
 *
 * `plan.md` STUDIO-02083. Every method here delegates to code that already existed and already had
 * tests. That is the whole design: the seam is introduced without changing what Studio does, so a
 * regression after this commit is a regression in the *wiring* and can be found by reading it.
 */

#include "CNA/Studio/Project/Cpp/CppLanguage.hpp"

#include <memory>
#include <string>
#include <vector>

#include "CNA/Studio/Project/Cpp/CppGameplayProject.hpp"
#include "CNA/Studio/Project/Cpp/CppProjectExport.hpp"
#include "CNA/Studio/Project/Cpp/CppToolchain.hpp"
#include "CNA/Studio/Project/Project.hpp"
#include "CNA/Studio/Project/TargetProfile.hpp"

namespace CNA::Studio
{
    namespace
    {
        class CppLanguageAdapter final : public StudioLanguageAdapter
        {
        public:
            CppLanguageAdapter()
            {
                descriptor_.id = kCppLanguageId;
                descriptor_.displayName = "C++";
                descriptor_.toolchainName = "CMake";

                // Source, not src: the export has written `Source/Main.cpp` since before this seam
                // existed, and a project created by the Hub that used a different directory would
                // be a second convention nobody chose.
                descriptor_.sourceDirectory = "Source";

                // A directory the tool owns outright, separate from the one the user edits.
                // Generation that writes into `Source/` is generation that eventually overwrites
                // something hand-written, and no amount of care at each call site prevents that.
                descriptor_.generatedDirectory = "Generated";

                descriptor_.sourceFileExtensions = {".cpp", ".hpp", ".cc", ".h", ".cxx", ".hxx"};

                // `Source/Main.cpp`, because that is the file this adapter's scaffolding writes
                // (`CppProjectExport.cpp`). Not a convention it hopes a project follows -- one it
                // creates.
                descriptor_.entryPointFile = "Main.cpp";
            }

            [[nodiscard]] const StudioLanguageDescriptor& descriptor() const override
            {
                return descriptor_;
            }

            [[nodiscard]] bool supportsProjectKind(ProjectKind) const override
            {
                // Both, and this is the one adapter that can say so without qualification: CNA's
                // C++ API *is* the XNA-shaped one, so a project with its own
                // Initialize/LoadContent/Update/Draw is a plain CNA C++ program with no entity
                // model, and a CnaNative one is the same program with Studio's scene runtime in it.
                return true;
            }

            [[nodiscard]] StudioToolchainReport probeToolchain(
                std::string_view preferredPath) const override
            {
                StudioToolchainReport report;
                report.toolchainPath =
                    preferredPath.empty() ? findCMake() : std::string{preferredPath};

                if (report.toolchainPath.empty())
                {
                    report.problem =
                        "cmake was not found on the PATH. Install it, or set the path in the build "
                        "panel";
                    return report;
                }

                report.available = true;
                report.gameplaySdk = findGameplaySdk();
                report.webSdk = findGameplayWebSdk(report.gameplaySdk);
                report.webToolchain = findEmscriptenToolchain();
                report.windowsSdk = findGameplayWindowsSdk(report.gameplaySdk);
                report.windowsCompiler = findWindowsCompiler();
                return report;
            }

            [[nodiscard]] std::string describeBuildProblem(
                const Project& project, const StudioToolchainReport& toolchain) const override
            {
                return CNA::Studio::describeBuildProblem(requestFor(project, toolchain));
            }

            [[nodiscard]] StudioBuildJob planBuild(
                const Project& project, const StudioToolchainReport& toolchain,
                StudioBuildKind kind, int jobs) const override
            {
                BuildRequest request = requestFor(project, toolchain);
                request.jobs = jobs;
                if (kind == StudioBuildKind::Debug) { makeDebuggable(request); }

                StudioBuildJob job;
                if (kind == StudioBuildKind::Web || kind == StudioBuildKind::Windows)
                {
                    job.problem = describeSystemBuildProblem(request, kind);
                    request.targetPlatform = kind == StudioBuildKind::Web ? "web" : "windows";
                    request.buildDirectory = getDefaultBuildDirectory(request);
                }
                job.buildDirectory = request.buildDirectory.empty()
                                         ? getDefaultBuildDirectory(request)
                                         : request.buildDirectory;
                job.description = request.targetPlatform + ", " + request.configuration;
                if (kind == StudioBuildKind::Clean) { job.description += ", clean"; }
                if (kind == StudioBuildKind::Package) { job.description += ", package"; }
                job.kind = kind;
                job.steps = CNA::Studio::planBuild(request, kind == StudioBuildKind::Debug ? StudioBuildKind::Incremental : kind);
                if (project.getKind() == ProjectKind::XnaCompatible && !job.steps.empty())
                {
                    // Such a build does not say which program it makes; CMake does, when asked beforehand.
                    const std::string query = cmakeQueryDirectory(job.buildDirectory);
                    const std::string cmake = job.steps.front().executable;
                    job.steps.insert(job.steps.begin(), {BuildStep{"Prepare", cmake, {"-E", "make_directory", query}},
                                                         BuildStep{"Prepare", cmake, {"-E", "touch", query + "/codemodel-v2"}}});
                }
                return job;
            }

            [[nodiscard]] std::vector<StudioProjectFile> projectFiles(
                const StudioProjectScaffold& scaffold) const override
            {
                return scaffold.kind == ProjectKind::CnaGameplay ? studioGameplayProjectFiles(scaffold)
                                                                 : studioCppProjectFiles(scaffold);
            }

            [[nodiscard]] StudioExportResult exportStandalone(
                const Project& project, const StudioExportRequest& request) const override
            {
                return project.getKind() == ProjectKind::CnaGameplay ? exportGameplayProject(project, request)
                                                                     : exportStandaloneProject(project, request);
            }

            [[nodiscard]] std::vector<std::string> standaloneBuildInstructions(
                std::string_view directory) const override
            {
                const std::string path{directory};
                return {"cmake -S " + path + " -B " + path + "/build -DCNA_ROOT=/path/to/cna",
                        "cmake --build " + path + "/build"};
            }


            [[nodiscard]] StudioNewBehaviourResult createBehaviour(const Project& project,
                                                                   const StudioNewBehaviour& request) const override
            {
                if (project.getKind() != ProjectKind::CnaGameplay)
                {
                    return {{}, {}, "Only a project on the gameplay runtime has behaviours."};
                }
                return createCppBehaviour(project, request);
            }

            [[nodiscard]] StudioBuiltGame builtGame(const Project& project, StudioBuildKind kind) const override
            {
                BuildRequest request = makeBuildRequestFromActiveProfile(project);
                if (kind == StudioBuildKind::Debug) { makeDebuggable(request); }
                const std::string directory = getDefaultBuildDirectory(request);
                return project.getKind() == ProjectKind::CnaGameplay     ? readBuiltGame(directory)
                       : project.getKind() == ProjectKind::XnaCompatible ? readBuiltProgram(directory, project.getName())
                                                                         : StudioBuiltGame{};
            }

        private:
            /** @brief A build that already is for a debugger serves as it is. */
            static void makeDebuggable(BuildRequest& request)
            {
                if (request.configuration == "Debug") { return; }
                request.configuration = "Debug";
                request.targetPlatform += "-debug";
                request.buildDirectory = getDefaultBuildDirectory(request);
            }

            /** @brief The C++ request behind a project, with the toolchain that was found. */
            [[nodiscard]] static BuildRequest requestFor(const Project& project,
                                                         const StudioToolchainReport& toolchain)
            {
                BuildRequest request = makeBuildRequestFromActiveProfile(project);
                request.cmakePath = toolchain.toolchainPath;
                request.gameplay = project.getKind() == ProjectKind::CnaGameplay;
                request.gameplaySdk = toolchain.gameplaySdk;
                request.webSdk = toolchain.webSdk;
                request.webToolchain = toolchain.webToolchain;
                request.windowsSdk = toolchain.windowsSdk;
                request.windowsCompiler = toolchain.windowsCompiler;
                return request;
            }

            StudioLanguageDescriptor descriptor_;
        };
    }

    std::shared_ptr<const StudioLanguageAdapter> makeCppLanguageAdapter()
    {
        return std::make_shared<const CppLanguageAdapter>();
    }
}
