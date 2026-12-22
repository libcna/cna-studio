// SPDX-License-Identifier: MS-PL
//
// cna-studio -- what Studio does without a window: projects are made, checked and exported. The
// editor is cna-studio-editor.
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>

#include "CNA/Studio/Project/LanguageAdapter.hpp"
#include "CNA/Studio/Project/Project.hpp"
#include "CNA/Studio/Project/ProjectCreation.hpp"
#include "CNA/Studio/Project/ProjectTemplate.hpp"
#include "CNA/Studio/StudioContext.hpp"

namespace
{
    using namespace CNA::Studio;

    constexpr const char* kUsage =
        "cna-studio -- CNA Studio's projects, from the command line. The editor is cna-studio-editor.\n"
        "\n"
        "  cna-studio --list-templates\n"
        "  cna-studio --new-project=DIR --template=ID [--project-name=NAME] [--language=ID]\n"
        "  cna-studio --project=FILE --check\n"
        "      Opens the project and its first scene, and tells what is wrong with them.\n"
        "  cna-studio --project=FILE --export=DIR [--export-overwrite]\n"
        "      Writes the project as one that is built without Studio.\n"
        "  cna-studio --version | --help\n";

    int listTemplates(const StudioTemplateCatalogue& templates)
    {
        // The id is first because scripts read this.
        for (const StudioProjectTemplate& entry : templates.all()) { std::cout << entry.id << "\t" << entry.name << "\t" << toString(entry.kind) << "\t" << toString(entry.view) << "\n"; }
        return templates.empty() ? 6 : 0;
    }

    int makeProject(StudioNewProjectRequest request, const StudioTemplateCatalogue& templates)
    {
        const std::filesystem::path directory = std::filesystem::absolute(request.directory).lexically_normal();
        request.directory = directory.generic_string();
        if (request.name.empty()) { request.name = (directory.has_filename() ? directory : directory.parent_path()).filename().string(); }
        const StudioNewProjectResult made = createStudioProject(request, templates, studioBuiltInLanguages());
        for (const auto& problem : made.problems) { std::cerr << "cna-studio: " << problem.field << ": " << problem.message << "\n"; }
        if (!made.succeeded()) { return 6; }
        for (const std::string& warning : made.warnings) { std::cerr << "cna-studio: warning: " << warning << "\n"; }
        std::cout << "cna-studio: created " << made.writtenFiles.size() << " files in '" << request.directory << "'\n" << made.projectFilePath << "\n";
        return 0;
    }

    int check(const std::string& path)
    {
        StudioContext studio;
        bool failed = false;
        studio.setLogSink([&](LogSeverity severity, const std::string& line) {
            failed = failed || severity == LogSeverity::Error;
            (severity >= LogSeverity::Warning ? std::cerr : std::cout) << line << "\n";
        });
        std::string problem;
        if (!studio.openProject(path, &problem)) { std::cerr << "cna-studio: cannot open '" << path << "': " << problem << "\n"; return 4; }
        std::cout << "cna-studio: '" << studio.getProject().getName() << "', scene '" << studio.getScene().getName() << "' with " << studio.getScene().getEntityCount() << " entities\n";
        return failed ? 5 : 0;
    }

    int exportProject(const std::string& path, const StudioExportRequest& request)
    {
        Project project;
        const ProjectLoadResult loaded = project.loadFromFile(path, &getProjectFormatMigrator());
        for (const std::string& warning : loaded.warnings) { std::cerr << "cna-studio: warning: " << warning << "\n"; }
        if (!loaded.succeeded) { std::cerr << "cna-studio: cannot open '" << path << "': " << loaded.errorMessage << "\n"; return 4; }
        const StudioLanguageRegistry languages = studioBuiltInLanguages();
        const StudioLanguageAdapter* language = languages.forProject(project);
        if (language == nullptr) { std::cerr << "cna-studio: this Studio does not know the language '" << project.getLanguage() << "'\n"; return 5; }
        const StudioExportResult result = language->exportStandalone(project, request);
        for (const std::string& warning : result.warnings) { std::cerr << "cna-studio: warning: " << warning << "\n"; }
        if (!result.succeeded()) { std::cerr << "cna-studio: export failed: " << result.errorMessage << "\n"; return 5; }
        std::cout << "cna-studio: exported " << result.writtenFiles.size() << " files to '" << request.outputDirectory << "'\nBuild it with:\n";
        for (const std::string& line : language->standaloneBuildInstructions(request.outputDirectory)) { std::cout << "  " << line << "\n"; }
        return 0;
    }
}

int main(int argc, char** argv)
{
    std::string project;
    StudioNewProjectRequest fresh;
    StudioExportRequest exported;
    bool list = false, checking = false;
    const auto wrong = [](const std::string& what) { std::cerr << "cna-studio: " << what << "\n\n" << kUsage; return 2; };
    for (int i = 1; i < argc; ++i)
    {
        const std::string_view argument{argv[i]};
        const auto value = [&](std::string_view name, std::string& into) {
            if (!argument.starts_with(name)) { return false; }
            into = argument.substr(name.size());
            return true;
        };
        if (argument == "--help" || argument == "-h") { std::cout << kUsage; return 0; }
        if (argument == "--version") { std::cout << "cna-studio " << CNA_STUDIO_VERSION << "\n"; return 0; }
        if (argument == "--list-templates") { list = true; }
        else if (argument == "--check") { checking = true; }
        else if (argument == "--export-overwrite") { exported.overwrite = true; }
        else if (!value("--project=", project) && !value("--new-project=", fresh.directory) && !value("--template=", fresh.templateId) && !value("--project-name=", fresh.name)
                 && !value("--language=", fresh.languageId) && !value("--export=", exported.outputDirectory)) { return wrong("unknown option '" + std::string{argument} + "'"); }
    }
    try
    {
        if (list || !fresh.directory.empty())
        {
            StudioTemplateCatalogue templates;
            for (const std::string& path : studioTemplateSearchPaths(argv[0])) { for (const std::string& problem : templates.addSearchPath(path)) { std::cerr << "cna-studio: warning: " << problem << "\n"; } }
            return list ? listTemplates(templates) : makeProject(std::move(fresh), templates);
        }
        if (!exported.outputDirectory.empty()) { return project.empty() ? wrong("--export needs --project=FILE") : exportProject(project, exported); }
        if (checking) { return project.empty() ? wrong("--check needs --project=FILE") : check(project); }
    }
    catch (const std::exception& error) { std::cerr << "cna-studio: " << error.what() << "\n"; return 5; }
    return wrong(argc > 1 ? "nothing to do" : "say what to do; the editor is cna-studio-editor");
}
