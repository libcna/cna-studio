// SPDX-License-Identifier: MS-PL
#include "ViewPainter.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "CNA/Gameplay/CnaAccess.hpp"
#include "CnaEngine/Graphics/ScreenCapture.hpp"
#include "CNA/Studio/Assets/AssetDatabase.hpp"
#include "Microsoft/Xna/Framework/Graphics/BasicEffect.hpp"
#include "Microsoft/Xna/Framework/Graphics/BlendState.hpp"
#include "Microsoft/Xna/Framework/Graphics/DepthStencilState.hpp"
#include "Microsoft/Xna/Framework/Graphics/GraphicsDevice.hpp"
#include "Microsoft/Xna/Framework/Graphics/PrimitiveType.hpp"
#include "Microsoft/Xna/Framework/Graphics/RasterizerState.hpp"
#include "Microsoft/Xna/Framework/Graphics/RenderTarget2D.hpp"
#include "Microsoft/Xna/Framework/Graphics/SpriteBatch.hpp"
#include "Microsoft/Xna/Framework/Graphics/VertexPositionColor.hpp"

namespace CNA::Studio::Editor
{
    namespace xna = Microsoft::Xna::Framework;
    namespace gfx = Microsoft::Xna::Framework::Graphics;
    using Gameplay::toXna;

    namespace
    {
        /**
         * @brief Cuts a line to what the camera sees. @return False when nothing of it is left.
         *
         * The device would do it, but Mesa's software rasterizer fills whole tiles for a multisampled
         * line that reaches behind the camera.
         */
        bool cut(const StudioMatrix& toClip, StudioVector3& from, StudioVector3& to)
        {
            float w0 = 1.0f, w1 = 1.0f;
            const auto clipped = [&toClip](const StudioVector3& p, float& w) {
                w = p.x * toClip.m14 + p.y * toClip.m24 + p.z * toClip.m34 + toClip.m44;
                return StudioVector3{p.x * toClip.m11 + p.y * toClip.m21 + p.z * toClip.m31 + toClip.m41,
                                     p.x * toClip.m12 + p.y * toClip.m22 + p.z * toClip.m32 + toClip.m42,
                                     p.x * toClip.m13 + p.y * toClip.m23 + p.z * toClip.m33 + toClip.m43};
            };
            const StudioVector3 a = clipped(from, w0), b = clipped(to, w1);
            float start = 0.0f, end = 1.0f;
            for (const auto& [d0, d1] : {std::pair{w0 + a.x, w1 + b.x}, std::pair{w0 - a.x, w1 - b.x}, std::pair{w0 + a.y, w1 + b.y}, std::pair{w0 - a.y, w1 - b.y},
                                         std::pair{a.z, b.z}, std::pair{w0 - a.z, w1 - b.z}})
            {
                if (d0 < 0.0f && d1 < 0.0f) { return false; }
                if (d0 < 0.0f) { start = std::max(start, d0 / (d0 - d1)); }
                else if (d1 < 0.0f) { end = std::min(end, d0 / (d0 - d1)); }
            }
            if (start >= end) { return false; }
            const StudioVector3 along = subtract(to, from);
            to = add(from, scale(along, end));
            from = add(from, scale(along, start));
            return true;
        }
        /** @brief From -1 to 1 across and up, of a point the camera sees. */
        StudioVector3 onScreen(const StudioMatrix& toClip, const StudioVector3& p)
        {
            const float w = p.x * toClip.m14 + p.y * toClip.m24 + p.z * toClip.m34 + toClip.m44;
            const float by = w > 1.0e-6f ? 1.0f / w : 0.0f;
            return {(p.x * toClip.m11 + p.y * toClip.m21 + p.z * toClip.m31 + toClip.m41) * by, (p.x * toClip.m12 + p.y * toClip.m22 + p.z * toClip.m32 + toClip.m42) * by, 0.0f};
        }
    }

    ViewPainter::ViewPainter(gfx::GraphicsDevice& device, const AssetDatabase& assets)
        : device_(device), scene_(device, assets), lines_(std::make_unique<gfx::BasicEffect>(device)), batch_(std::make_unique<gfx::SpriteBatch>(device))
    {
        lines_->setVertexColorEnabledProperty(true);
        lines_->setLightingEnabledProperty(false);
    }
    ViewPainter::~ViewPainter() = default;

    void ViewPainter::render(const SceneViewport& view, float pixelsPerUnit, std::uint64_t revision)
    {
        const int width = std::max(static_cast<int>(view.size().x * pixelsPerUnit), 1);
        const int height = std::max(static_cast<int>(view.size().y * pixelsPerUnit), 1);
        if (target_ == nullptr || target_->getWidthProperty() != width || target_->getHeightProperty() != height)
        {
            target_ = std::make_unique<gfx::RenderTarget2D>(device_, width, height, false, gfx::SurfaceFormat::Color, gfx::DepthFormat::Depth24Stencil8, 4);
            drawn_ = false;
        }
        const Gameplay::ViewCamera camera = view.camera();
        std::vector<GuideLine> guides = view.guides();
        if (drawn_ && revision_ == revision && view_ == camera.view && projection_ == camera.projection && background_ == camera.clearColor && guides_ == guides) { return; }
        drawn_ = true;
        ++pictures_;
        revision_ = revision;
        view_ = camera.view;
        projection_ = camera.projection;
        background_ = camera.clearColor;
        guides_ = std::move(guides);
        scene_.prepare(view.world(), camera);
        device_.SetRenderTarget(target_.get());
        device_.Clear(toXna(camera.clearColor));
        stats_ = scene_.draw(view.world(), camera);
        drawGuides(camera, std::max(static_cast<int>(std::lround(pixelsPerUnit)), 1));
        device_.SetRenderTarget(static_cast<gfx::RenderTarget2D*>(nullptr));
    }

    std::string ViewPainter::capture(const SceneViewport& view, const std::string& path)
    {
        if (target_ == nullptr) { return "The view is not shown."; }
        const Gameplay::ViewCamera camera = view.camera();
        scene_.prepare(view.world(), camera);
        device_.SetRenderTarget(target_.get());
        device_.Clear(toXna(camera.clearColor));
        (void)scene_.draw(view.world(), camera);
        device_.SetRenderTarget(static_cast<gfx::RenderTarget2D*>(nullptr));
        drawn_ = false;  // What is shown has the lines, and is drawn anew.
        CnaEngine::Graphics::CaptureOptions options;
        options.path = path;
        options.opaque = true;
        const auto result = CnaEngine::Graphics::CaptureRenderTarget(device_, *target_, options);
        return result.success ? std::string{} : result.error.empty() ? "The picture could not be read." : result.error;
    }

    void ViewPainter::setMeshView(Gameplay::MeshView view)
    {
        if (view == meshView_) { return; }
        meshView_ = view;
        scene_.setMeshView(view);
        drawn_ = false;
    }

    void ViewPainter::drawGuides(const Gameplay::ViewCamera& camera, int wide)
    {
        struct Lines { bool inFront, steep; std::vector<gfx::VertexPositionColor> ends; };
        std::array<Lines, 4> all{{{false, false, {}}, {false, true, {}}, {true, false, {}}, {true, true, {}}}};
        const auto width = static_cast<float>(target_->getWidthProperty()), height = static_cast<float>(target_->getHeightProperty());
        const StudioMatrix toClip = multiply(camera.view, camera.projection);
        for (GuideLine line : guides_)
        {
            if (!cut(toClip, line.from, line.to)) { continue; }
            // The device draws lines of one pixel. Several side by side are a wider one, above each other for a flat line.
            const StudioVector3 a = onScreen(toClip, line.from), b = onScreen(toClip, line.to);
            const bool steep = std::fabs(b.y - a.y) * height > std::fabs(b.x - a.x) * width;
            std::vector<gfx::VertexPositionColor>& into = all[(line.inFront ? 2u : 0u) + (steep ? 1u : 0u)].ends;
            const xna::Color color = toXna(line.color);
            into.emplace_back(toXna(line.from), color);
            into.emplace_back(toXna(line.to), color);
        }
        lines_->setWorldProperty(xna::Matrix::getIdentityProperty());
        lines_->setViewProperty(toXna(camera.view));
        device_.setBlendStateProperty(gfx::BlendState::NonPremultiplied);
        device_.setRasterizerStateProperty(gfx::RasterizerState::CullNone);
        for (const Lines& part : all)
        {
            if (part.ends.empty()) { continue; }
            // Only reads the depth: a line hides nothing.
            device_.setDepthStencilStateProperty(part.inFront ? gfx::DepthStencilState::None : gfx::DepthStencilState::DepthRead);
            for (int i = 0; i < wide; ++i)
            {
                const float aside = static_cast<float>(i) - 0.5f * static_cast<float>(wide - 1);
                StudioMatrix moved;
                (part.steep ? moved.m41 : moved.m42) = 2.0f * aside / (part.steep ? width : height);
                lines_->setProjectionProperty(toXna(multiply(camera.projection, moved)));
                for (auto& pass : lines_->getCurrentTechniqueProperty()->getPassesProperty())
                {
                    pass.Apply();
                    device_.DrawUserPrimitives(gfx::PrimitiveType::LineList, part.ends.data(), 0, static_cast<int>(part.ends.size() / 2));
                }
            }
        }
    }

    void ViewPainter::show(int x, int y)
    {
        if (target_ == nullptr) { return; }
        batch_->Begin(gfx::SpriteSortMode::Deferred, gfx::BlendState::Opaque);
        batch_->Draw(*target_, xna::Vector2(static_cast<float>(x), static_cast<float>(y)), xna::Color::White);
        batch_->End();
    }
}
