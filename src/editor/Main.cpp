// SPDX-License-Identifier: MS-PL
#include <charconv>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>

#include "EditorGame.hpp"
#include "WindowEvents.hpp"
#include "CNA/GraphicsRendererSelection.hpp"
#include "CNA/GraphicsRendererType.hpp"
#include "CNA/Studio/Plugins/Plugin.hpp"
#include "CNA/Studio/Plugins/PluginStartup.hpp"

namespace
{
    constexpr const char* kUsage =
        "usage: cna-studio-editor [options] [PROJECT.cnaproject | SCENE.cnascene]\n"
        "  --scene=PATH       a scene of the project, such as Scenes/Level1.cnascene, instead of its startup scene\n"
        "  --start-page       do not open the last project\n"
        "  --graphics=NAME    the renderer to use, for example OPENGLES3 or SOFTWARE\n"
        "  --plugins=DIR      where the plugins are, instead of plugins/ beside this program\n"
        "  --size=WxH         the window's size\n"
        "  --frames=N         end after N frames\n"
        "  --screenshot=FILE  write the last frame as PNG; needs --frames\n"
        "  --help\n";

    bool number(std::string_view text, int& out)
    {
        const auto [end, code] = std::from_chars(text.data(), text.data() + text.size(), out);
        return code == std::errc{} && end == text.data() + text.size() && out > 0 && out < 1'000'000;
    }
}

int main(int argc, char** argv)
{
    using namespace CNA::Studio;
    std::string open, scene, graphics, screenshot, plugins;
    int width = 1440, height = 900, frames = 0;
    bool startPage = false, sized = false;
    for (int i = 1; i < argc; ++i)
    {
        const std::string argument{argv[i]};
        const std::size_t equals = argument.find('=');
        const std::string name = argument.substr(0, equals);
        const std::string value = equals == std::string::npos ? std::string{} : argument.substr(equals + 1);
        bool good = true;
        if (argument == "--help" || argument == "-h") { std::cout << kUsage; return 0; }
        if (name == "--scene") { scene = value; }
        else if (name == "--plugins") { plugins = value; }
        else if (name == "--graphics") { graphics = value; }
        else if (name == "--screenshot") { screenshot = value; }
        else if (name == "--frames") { good = number(value, frames); }
        else if (name == "--size")
        {
            const std::size_t x = value.find('x');
            sized = true;
            good = x != std::string::npos && number(std::string_view{value}.substr(0, x), width) && number(std::string_view{value}.substr(x + 1), height);
        }
        else if (argument == "--start-page") { startPage = true; }
        else if (!argument.starts_with("-") && open.empty()) { open = argument; }
        else { good = false; }
        if (!good) { std::cerr << "'" << argument << "' is not understood\n" << kUsage; return 2; }
    }
    if (!screenshot.empty() && frames == 0) { std::cerr << "--screenshot needs --frames\n"; return 2; }

    try
    {
        if (!graphics.empty())
        {
            CNA::GraphicsRendererType wanted{};
            if (!CNA::tryParseGraphicsRendererName(graphics, wanted) || !CNA::GraphicsRendererSelection::IsAvailable(wanted))
            {
                std::cerr << "this build has no renderer '" << graphics << "'\n";
                return 4;
            }
            // A picture can be had from it, a window cannot; without this the editor would run unseen.
            if (wanted == CNA::GraphicsRendererType::Software && frames == 0)
            {
                std::cerr << "the renderer SOFTWARE opens no window; use it with --frames and --screenshot\n";
                return 4;
            }
            CNA::GraphicsRendererSelection::SetPreferred(wanted);
        }
        PluginHost pluginHost;
        Editor::EditorSession session;
        // What a plugin gave the session goes before the plugin's code does, and after the window that shows it.
        struct Unload
        {
            PluginHost& host;
            StudioContext& studio;
            ~Unload() { studioUnloadPlugins(host, studio); }
        } unload{pluginHost, session.studio()};
        std::error_code unknown;
        const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", unknown);
        (void)studioLoadPlugins(pluginHost, session.studio(), plugins, self.empty() ? std::string{argv[0]} : self.string());
        const auto absolute = [](const std::string& path) { return std::filesystem::absolute(path).string(); };
        if (!open.empty() && !(open.ends_with(".cnascene") ? session.openScene(absolute(open)) : session.openProject(absolute(open))))
        {
            std::cerr << session.log().entries().back().message << "\n";
            return 3;
        }
        // A run of a few frames is a test or a picture, and shows what it was told to.
        if (open.empty() && frames == 0 && !startPage && session.preferences().reopenLastProject)
        {
            const std::vector<StudioRecentProject> recent = session.recent().load();
            if (!recent.empty() && recent.front().available) { (void)session.openProject(recent.front().path); }
        }
        // As the project names it, or as a shell completes it.
        const std::filesystem::path inProject = session.studio().hasProject() ? session.studio().getProject().getRootPath() / std::filesystem::path{scene} : std::filesystem::path{};
        std::error_code missing;
        if (!scene.empty() && !session.openScene(!inProject.empty() && std::filesystem::is_regular_file(inProject, missing) ? inProject.string() : absolute(scene))) { std::cerr << session.log().entries().back().message << "\n"; return 3; }

        Editor::WindowEvents::countInPixels();
        Editor::EditorGame editor{session, width, height, !sized && frames == 0};
        int drawn = 0, code = 0;
        editor.alwaysDraw = frames > 0;
        editor.onFrame = [&] {
            if (frames == 0 || ++drawn != frames) { return; }
            if (!screenshot.empty())
            {
                if (const std::string why = editor.capture(screenshot); !why.empty()) { std::cerr << "no screenshot: " << why << "\n"; code = 6; }
            }
            editor.Exit();
        };
        editor.Run();
        return code;
    }
    catch (const std::exception& error)
    {
        std::cerr << "cna-studio-editor: " << error.what() << "\n";
        return 5;
    }
}
