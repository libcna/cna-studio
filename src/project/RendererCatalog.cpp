// SPDX-License-Identifier: MS-PL
/**
 * @file RendererCatalog.cpp
 * @brief The renderer and platform catalogue, audited against CNA.
 *
 * Audited against CNA 0.3.0, the revision Studio pins in cmake/StudioDependencyPins.cmake, read from
 * `cmake/RendererRegistry.cmake` and `cmake/PlatformSelection.cmake` on 2026-12-22. A test compares
 * the tables with those files whenever Studio is built with CNA.
 *
 * The host-support column is **Studio's judgement, not CNA's**. CNA has no opinion about whether a
 * renderer can host an editor; the requirement belongs to Studio, so the classification lives here.
 */

#include "CNA/Studio/Project/RendererCatalog.hpp"

#include <algorithm>
#include <cctype>

namespace CNA::Studio
{
    namespace
    {
        /** @brief Case-insensitive comparison, for matching a user's spelling of an identity. */
        bool equalsIgnoreCase(std::string_view a, std::string_view b)
        {
            if (a.size() != b.size()) { return false; }
            for (std::size_t i = 0; i < a.size(); ++i)
            {
                const auto lhs = static_cast<unsigned char>(a[i]);
                const auto rhs = static_cast<unsigned char>(b[i]);
                if (std::tolower(lhs) != std::tolower(rhs)) { return false; }
            }
            return true;
        }

        constexpr auto kHost = RendererHostSupport::StudioHost;
        constexpr auto kPreview = RendererHostSupport::PreviewOnly;
        constexpr auto kRuntime = RendererHostSupport::RuntimeOnly;
        constexpr std::string_view kGone = "CNA 0.3.0 no longer contains this renderer.";
    } // namespace

    std::string_view getAuditedCnaCommit() { return "81df8645124cc370e8232a4f874d95465f6da2ed"; }
    std::string_view getAuditedCnaBranch() { return "v0.3.0"; }

    const std::vector<RendererInfo>& getKnownRenderers()
    {
        // In CNA's own declaration order, so a diff against cmake/RendererRegistry.cmake reads
        // straight down rather than needing to be sorted first.
        static const std::vector<RendererInfo> renderers{
            {"OPENGLES3", "opengles3", "OpenGL ES 3.0", kHost,
             "The reference Studio host on Linux and embedded targets."},
            {"OPENGL33", "opengl33", "OpenGL 3.3 Core", kHost, "Full Studio host support."},
            {"WEBGL2", "webgl2", "WebGL 2", kRuntime,
             "Browser only; there is no desktop Studio process to host."},
            {"WEBGPU", "webgpu", "WebGPU", kPreview,
             "Capable in principle; native support is still settling. Useful for previewing a "
             "browser build's rendering."},
            {"HEADLESS", "headless", "Headless", kRuntime,
             "No window by definition. Used by Studio's own automated tests."},
            {"SOFTWARE", "software", "Software (CPU rasterizer)", kPreview,
             "Correct but slow. Ideal as a comparison reference, unusable as an interactive host."},
            {"STUB", "stub", "Stub", kRuntime, "Draws nothing. A build and API conformance target."},
            {"DIRECTX9", "directx9", "Direct3D 9", kPreview,
             "Fixed-function-era feature set. Exactly what the separate player process exists for."},
            {"SDLGPU", "sdlgpu", "SDL_GPU", kHost, "Full Studio host support."},
            {"FNA3D", "fna3d", "FNA3D", kPreview,
             "Targets the XNA feature set faithfully, which is below what the Studio UI needs."},
        };
        return renderers;
    }

    const RendererInfo* findRenderer(std::string_view name)
    {
        for (const RendererInfo& renderer : getKnownRenderers())
        {
            if (equalsIgnoreCase(renderer.cnaIdentity, name)
                || equalsIgnoreCase(renderer.commandLineName, name))
            {
                return &renderer;
            }
        }
        return nullptr;
    }

    const std::vector<PlatformInfo>& getKnownPlatforms()
    {
        // From cmake/PlatformSelection.cmake. The reserved entries are listed on purpose: CNA
        // makes selecting one a hard error rather than falling back, and Studio should be able to
        // say why rather than showing a user an option that does not exist.
        static const std::vector<PlatformInfo> platforms{
            {"SDL3", "sdl3", "SDL 3", PlatformStatus::Implemented, true,
             "CNA's default, and the reference platform for Studio."},
            {"HEADLESS", "headless", "Headless", PlatformStatus::Implemented, false,
             "No window, so it provides no surface for a GPU renderer. Used for automated tests."},
            {"TERMINAL", "terminal", "Terminal", PlatformStatus::Implemented, false,
             "POSIX only, built on termios. A game presentation, not a Studio host."},
            {"SDL12", "sdl12", "SDL 1.2", PlatformStatus::Reserved, false,
             "Recognised by CNA's build but not implemented; selecting it is a hard error."},
            {"WIN32", "win32", "Native Win32", PlatformStatus::Reserved, false,
             "Recognised by CNA's build but not implemented; selecting it is a hard error."},
            {"EMSCRIPTEN", "emscripten", "Emscripten", PlatformStatus::Reserved, false,
             "Recognised by CNA's build but not implemented; selecting it is a hard error."},
        };
        return platforms;
    }

    const PlatformInfo* findPlatform(std::string_view name)
    {
        for (const PlatformInfo& platform : getKnownPlatforms())
        {
            if (equalsIgnoreCase(platform.cnaIdentity, name)
                || equalsIgnoreCase(platform.commandLineName, name))
            {
                return &platform;
            }
        }
        return nullptr;
    }

    const std::vector<RendererAlias>& getLegacyRendererAliases()
    {
        // Every entry here was a renderer name in the CNA revision the CNA Editor prototype
        // targeted, and is not one at the audited commit. They are migrated rather than rejected,
        // because a `.cnaproject` written by the prototype is a real file someone still has.
        static const std::vector<RendererAlias> aliases{
            {"easygl", "OPENGLES3",
             "EasyGL is now a renderer *family* serving several GL profiles rather than a renderer "
             "identity of its own, and its GL profile became a runtime value. OPENGLES3 is the "
             "profile that matches what 'easygl' used to select."},
            {"d3d9", "DIRECTX9", "Direct3D renderers were renamed to the DIRECTXnn form."},
            {"sdl_gpu", "SDLGPU", "CNA 0.3.0 spells it without the underscore."},
            {"d3d11", "", kGone},
            {"d3d12", "", kGone},
            {"dx3", "", kGone},
            {"ascii", "",
             "ASCII is no longer a renderer. The equivalent presentation is now a CNAEXT "
             "post-process effect applied on top of an ordinary renderer."},
            // What CNA had until 0.3.0. No replacement: which renderer a game ships on is its author's choice.
            {"sdl_renderer", "", kGone}, {"sdlrenderer", "", kGone}, {"opengles2", "", kGone}, {"webgl1", "", kGone},
            {"bgfx", "", kGone}, {"vulkan", "", kGone}, {"magnum", "", kGone}, {"portablegl", "", kGone},
            {"directx11", "", kGone}, {"directx12", "", kGone}, {"direct2d", "", kGone}, {"canvas", "", kGone},
            {"html_dom", "", kGone}, {"htmldom", "", kGone}, {"svg_dom", "", kGone}, {"svgdom", "", kGone},
            {"blend2d", "", kGone}, {"freedirect", "", kGone}, {"directx1", "", kGone}, {"directx2", "", kGone},
            {"directx3", "", kGone}, {"directx5", "", kGone}, {"directx6", "", kGone}, {"directx7", "", kGone},
            {"directx8", "", kGone}, {"directx10", "", kGone}, {"opengles1", "", kGone}, {"opengl4", "", kGone},
            {"opengl1", "", kGone}, {"opengl2", "", kGone}, {"wicked", "", kGone}, {"sokol", "", kGone},
            {"diligent", "", kGone}, {"glide", "", kGone}, {"gdi", "", kGone}, {"llgl", "", kGone},
            {"metal", "", kGone}, {"openvg", "", kGone}, {"tinygl", "", kGone}, {"igl", "", kGone},
            {"pixijs", "", kGone}, {"nanovg", "", kGone}, {"rlgl", "", kGone},
        };
        return aliases;
    }

    const RendererAlias* findLegacyRendererAlias(std::string_view name)
    {
        for (const RendererAlias& alias : getLegacyRendererAliases())
        {
            if (equalsIgnoreCase(alias.legacyName, name)) { return &alias; }
        }
        return nullptr;
    }

    const std::vector<std::string_view>& getAuditedCnaRendererIdentities()
    {
        // Transcribed from cmake/RendererRegistry.cmake's identity map at the audited commit, in
        // its declaration order. This is a snapshot, not a derivation: the point is that it can
        // disagree with CNA, and that STUDIO-02030's test says so when it does.
        static const std::vector<std::string_view> identities{
            "OPENGLES3", "OPENGL33", "WEBGL2", "WEBGPU", "HEADLESS", "SOFTWARE", "STUB", "DIRECTX9", "SDLGPU", "FNA3D",
        };
        return identities;
    }
} // namespace CNA::Studio
