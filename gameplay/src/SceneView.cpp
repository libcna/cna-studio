// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/SceneView.hpp"

#include "CNA/Gameplay/PrimitiveMesh.hpp"
#include "CNA/Gameplay/Ui.hpp"

#include <algorithm>
#include <limits>

namespace CNA::Gameplay
{
    Matrix renderMatrix(const Entity& entity)
    {
        const Studio::WorldTransform world = entity.transform().world();
        // Scale is along the model's own axes, so mirroring leaves it alone.
        return Studio::toWorldMatrix({toRender(entity.world(), world.position),
                                      toRender(entity.world(), world.rotation), world.scale});
    }

    Matrix lookAlong(const Vector3& eye, const Vector3& direction, const Vector3& up)
    {
        const Vector3 forward = normalize(direction);
        Vector3 hint = up;
        if (length(cross(forward, hint)) < 1e-4f)
        {
            hint = std::fabs(forward.y) > 0.5f ? Vector3{0.0f, 0.0f, forward.y > 0.0f ? 1.0f : -1.0f} : Vector3{0.0f, 1.0f, 0.0f};
        }
        return Studio::createLookAt(eye, eye + forward, hint);
    }

    ViewCamera viewFrom(const Camera& camera, float aspectRatio)
    {
        const Entity& entity = camera.entity();
        const World& world = entity.world();
        const Studio::WorldTransform at = entity.transform().world();
        const float aspect = aspectRatio > 0.0f ? aspectRatio : 1.0f;

        ViewCamera view;
        view.entity = &entity;
        view.clearColor = camera.clearColor;
        view.position = toRender(world, at.position);
        view.orthographic = camera.projection == ProjectionKind::Orthographic;

        const float farPlane = std::max(camera.farPlane, 0.002f);
        const float nearPlane = std::clamp(camera.nearPlane, 0.001f, farPlane * 0.5f);
        if (world.isYUp())
        {
            view.view = Studio::createLookAt(view.position, view.position + Studio::rotate(at.rotation, {0.0f, 0.0f, -1.0f}),
                                             Studio::rotate(at.rotation, {0.0f, 1.0f, 0.0f}));
        }
        else if (view.orthographic)
        {
            // The 2D view Studio 1.0 drew: centred on the camera, never rotated.
            view.view = lookAlong(view.position, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f});
        }
        else
        {
            // Studio 1.0 looked along +Z of the camera and ignored its roll.
            view.view = lookAlong(view.position, toRender(world, Studio::rotate(at.rotation, {0.0f, 0.0f, 1.0f})), {0.0f, 1.0f, 0.0f});
        }

        if (view.orthographic)
        {
            const float height = std::max(camera.orthographicSize, 0.001f);
            // A 2D scene keeps its layers at any Z, so depth reaches the same way behind the camera.
            view.projection = Studio::createOrthographic(height * aspect, height, world.isYUp() ? nearPlane : -farPlane, farPlane);
        }
        else
        {
            const float angle = degreesToRadians(std::clamp(camera.fieldOfView, 1.0f, 179.0f));
            view.projection = Studio::createPerspectiveFieldOfView(angle, aspect, nearPlane, farPlane);
        }
        return view;
    }

    ViewCamera gameView(const World& world, float aspectRatio)
    {
        const Camera* chosen = nullptr;
        world.each<Camera>([&](Camera& camera) {
            if (chosen == nullptr || (camera.isPrimary && !chosen->isPrimary)) { chosen = &camera; }
        });
        if (chosen != nullptr) { return viewFrom(*chosen, aspectRatio); }

        const float aspect = aspectRatio > 0.0f ? aspectRatio : 1.0f;
        ViewCamera view;
        if (world.isYUp())
        {
            view.position = {0.0f, 4.0f, 10.0f};
            view.view = lookAlong(view.position, {0.0f, -0.4f, -1.0f}, {0.0f, 1.0f, 0.0f});
            view.projection = Studio::createPerspectiveFieldOfView(degreesToRadians(45.0f), aspect, 0.1f, 1000.0f);
        }
        else
        {
            view.orthographic = true;
            view.view = lookAlong({}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f});
            view.projection = Studio::createOrthographic(600.0f * aspect, 600.0f, -1000.0f, 1000.0f);
        }
        return view;
    }

    Ray pointerRay(const ViewCamera& camera, Vector2 pointer, Vector2 size)
    {
        if (!(size.x > 0.0f) || !(size.y > 0.0f)) { return {camera.position, {0.0f, 0.0f, -1.0f}}; }
        const std::optional<Matrix> inverse = Studio::invert(Studio::multiply(camera.view, camera.projection));
        if (!inverse) { return {camera.position, {0.0f, 0.0f, -1.0f}}; }
        const float x = pointer.x / size.x * 2.0f - 1.0f;
        const float y = 1.0f - pointer.y / size.y * 2.0f;
        const auto unproject = [&](float depth) {
            float w = 1.0f;
            return Studio::transformWithPerspective(*inverse, {x, y, depth}, w);  // Already divided by w.
        };
        const Vector3 nearPoint = unproject(0.0f);
        // Half way, not the far plane: with a distant far plane its w is lost in float precision.
        return {nearPoint, normalize(unproject(0.5f) - nearPoint)};
    }

    std::optional<Vector2> project(const ViewCamera& camera, const Vector3& point, Vector2 size)
    {
        float w = 1.0f;
        const Vector3 clip = Studio::transformWithPerspective(Studio::multiply(camera.view, camera.projection), point, w);
        if (!(w > 1e-6f)) { return std::nullopt; }
        return Vector2{(clip.x + 1.0f) * 0.5f * size.x, (1.0f - clip.y) * 0.5f * size.y};
    }

    namespace
    {
        struct QuadShape
        {
            Rectangle source;  ///< In texels.
            Vector2 corner;    ///< Of the top left, in units, +Y down.
            Vector2 extent;
            SpriteFlip flip = SpriteFlip::None;
        };

        SpriteQuad makeQuad(Entity& entity, const Matrix& matrix, const QuadShape& shape, Vector2 texture)
        {
            SpriteQuad quad;
            quad.entity = &entity;
            const float left = shape.corner.x;
            const float top = -shape.corner.y;
            const float right = left + shape.extent.x;
            const float bottom = top - shape.extent.y;
            const std::array<Vector3, 4> local{{{left, top, 0}, {right, top, 0}, {right, bottom, 0}, {left, bottom, 0}}};
            for (std::size_t i = 0; i < 4; ++i) { quad.corners[i] = Studio::transformPosition(matrix, local[i]); }

            float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
            if (texture.x > 0.0f && texture.y > 0.0f)
            {
                u0 = static_cast<float>(shape.source.x) / texture.x;
                v0 = static_cast<float>(shape.source.y) / texture.y;
                u1 = static_cast<float>(shape.source.x + shape.source.width) / texture.x;
                v1 = static_cast<float>(shape.source.y + shape.source.height) / texture.y;
            }
            if (shape.flip == SpriteFlip::Horizontal || shape.flip == SpriteFlip::Both) { std::swap(u0, u1); }
            if (shape.flip == SpriteFlip::Vertical || shape.flip == SpriteFlip::Both) { std::swap(v0, v1); }
            quad.uv = {{{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}}};
            return quad;
        }

        Vector2 sizeOf(const TextureSizeProvider& sizes, const Uuid& texture)
        {
            return texture.isValid() && sizes ? sizes(texture) : Vector2{};
        }
    }

    const OnScreen* onScreen(const Entity& entity)
    {
        for (const Entity* one = &entity; one != nullptr; one = one->parent())
        {
            if (const OnScreen* found = one->get<OnScreen>(); found != nullptr && found->isActive()) { return found; }
        }
        return nullptr;
    }

    ViewCamera screenCamera(float aspectRatio)
    {
        ViewCamera view;
        view.orthographic = true;
        view.view = lookAlong({}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f});
        view.projection = Studio::createOrthographic(OnScreen::kScreenHeight * (aspectRatio > 0.0f ? aspectRatio : 1.0f), OnScreen::kScreenHeight, -1000.0f, 1000.0f);
        return view;
    }

    namespace
    {
        std::vector<SpriteQuad> allQuads(const World& world, const TextureSizeProvider& sizes, const TextLayoutProvider& texts)
    {
        std::vector<SpriteQuad> quads;
        world.each<Tilemap>([&](Tilemap& map) {
            if (map.tileWidth <= 0 || map.tileHeight <= 0 || map.columns <= 0 || map.sheetColumns <= 0) { return; }
            const Vector2 texture = sizeOf(sizes, map.tileSet.id);
            const Matrix matrix = renderMatrix(map.entity());
            const std::size_t count = std::min(map.tiles.size(), static_cast<std::size_t>(map.columns) * static_cast<std::size_t>(std::max(map.rows, 0)));
            for (std::size_t i = 0; i < count; ++i)
            {
                const int tile = map.tiles[i];
                if (tile < 0) { continue; }
                const int column = static_cast<int>(i % static_cast<std::size_t>(map.columns));
                const int row = static_cast<int>(i / static_cast<std::size_t>(map.columns));
                QuadShape shape;
                shape.source = {tile % map.sheetColumns * map.tileWidth, tile / map.sheetColumns * map.tileHeight, map.tileWidth, map.tileHeight};
                shape.corner = {static_cast<float>(column * map.tileWidth), static_cast<float>(row * map.tileHeight)};
                shape.extent = {static_cast<float>(map.tileWidth), static_cast<float>(map.tileHeight)};
                SpriteQuad quad = makeQuad(map.entity(), matrix, shape, texture);
                quad.texture = map.tileSet.id;
                quad.missing = !(texture.x > 0.0f);
                quad.layerDepth = 1.0f;  // Behind every sprite that says nothing else.
                quads.push_back(quad);
            }
        });
        world.each<SpriteRenderer>([&](SpriteRenderer& sprite) {
            const SpriteAnimation* animation = sprite.entity().get<SpriteAnimation>();
            const bool animated = animation != nullptr && animation->isActive() && animation->sheet.isSet() && !animation->frames.empty();
            const Uuid image = animated ? animation->sheet.id : sprite.texture.id;
            const Vector2 texture = sizeOf(sizes, image);
            QuadShape shape;
            shape.source = animated ? animation->frameRectangle() : sprite.sourceRectangle;
            if (shape.source.width <= 0 || shape.source.height <= 0)
            {
                shape.source = {0, 0, static_cast<int>(texture.x), static_cast<int>(texture.y)};
            }
            const bool missing = !(texture.x > 0.0f);
            shape.extent = {static_cast<float>(shape.source.width), static_cast<float>(shape.source.height)};
            if (shape.extent.x <= 0.0f || shape.extent.y <= 0.0f)
            {
                shape.extent = {Studio::kUnknownSpriteExtent, Studio::kUnknownSpriteExtent};
            }
            shape.corner = {-sprite.origin.x, -sprite.origin.y};
            shape.flip = sprite.flip;
            SpriteQuad quad = makeQuad(sprite.entity(), renderMatrix(sprite.entity()), shape, texture);
            quad.texture = image;
            quad.missing = missing;
            quad.tint = sprite.tint;
            quad.layerDepth = sprite.layerDepth;
            quads.push_back(quad);
        });
        world.each<Text>([&](Text& text) {
            if (const UiElement* element = text.entity().get<UiElement>(); element != nullptr && element->isActive()) { return; }  // uiQuads() shows it in its box.
            TextLayout layout = texts ? texts(text) : TextLayout{};
            const bool missing = !(layout.size.y > 0.0f);
            if (!missing && layout.glyphs.empty()) { return; }
            QuadShape shape;
            shape.extent = missing ? Vector2{text.size, text.size} : layout.size;
            shape.corner = {-shape.extent.x * 0.5f * static_cast<float>(text.alignment), -shape.extent.y * 0.5f * static_cast<float>(text.origin)};
            SpriteQuad quad = makeQuad(text.entity(), renderMatrix(text.entity()), shape, {});
            quad.missing = missing;
            quad.tint = text.color;
            quad.layerDepth = text.layerDepth;
            if (!missing) { quad.text = &text; }
            quad.layout = std::move(layout);
            quads.push_back(std::move(quad));
        });
        world.each<ParticleEmitter>([&](ParticleEmitter& emitter) {
            if (emitter.particles().empty()) { return; }
            SpriteQuad quad;
            quad.entity = &emitter.entity();
            quad.corners.fill(toRender(world, emitter.transform().worldPosition()));
            quad.uv = {{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
            quad.texture = emitter.texture.id;
            quad.layerDepth = emitter.layerDepth;
            quad.emitter = &emitter;
            quads.push_back(std::move(quad));
        });
        std::ranges::stable_sort(quads, [](const SpriteQuad& a, const SpriteQuad& b) {
            if (a.layerDepth != b.layerDepth) { return a.layerDepth > b.layerDepth; }
            return a.entity->sortOrder() < b.entity->sortOrder();
        });
        return quads;
    }
    }

    std::vector<SpriteQuad> spriteQuads(const World& world, const TextureSizeProvider& sizes, const TextLayoutProvider& texts)
    {
        std::vector<SpriteQuad> quads = allQuads(world, sizes, texts);
        std::erase_if(quads, [](const SpriteQuad& quad) { return onScreen(*quad.entity) != nullptr; });
        return quads;
    }

    std::vector<SpriteQuad> screenQuads(const World& world, float aspectRatio, const TextureSizeProvider& sizes, const TextLayoutProvider& texts)
    {
        bool any = false;
        world.each<OnScreen>([&](OnScreen&) { any = true; });
        std::vector<SpriteQuad> interface_ = uiQuads(world, aspectRatio, sizes, texts);
        if (!any) { return interface_; }
        std::vector<SpriteQuad> quads = allQuads(world, sizes, texts);
        std::erase_if(quads, [](const SpriteQuad& quad) { return onScreen(*quad.entity) == nullptr; });
        const Vector3 half{OnScreen::kScreenHeight * aspectRatio * 0.5f, OnScreen::kScreenHeight * 0.5f, 0.0f};
        for (SpriteQuad& quad : quads)
        {
            const int anchor = static_cast<int>(onScreen(*quad.entity)->anchor);
            const Vector3 from{half.x * static_cast<float>(anchor % 3 - 1), half.y * static_cast<float>(1 - anchor / 3), 0.0f};
            for (Vector3& corner : quad.corners) { corner = Vector3{corner.x + from.x, corner.y + from.y, 0.0f}; }
        }
        quads.insert(quads.end(), std::make_move_iterator(interface_.begin()), std::make_move_iterator(interface_.end()));
        return quads;
    }

    namespace
    {
        /** @brief Distance along @p ray to the triangle, from either side. */
        std::optional<float> hitTriangle(const Ray& ray, const Vector3& a, const Vector3& b, const Vector3& c)
        {
            const Vector3 ab = b - a;
            const Vector3 ac = c - a;
            const Vector3 p = cross(ray.direction, ac);
            const float determinant = dot(ab, p);
            if (std::fabs(determinant) < 1e-12f) { return std::nullopt; }
            const Vector3 offset = ray.origin - a;
            const float u = dot(offset, p) / determinant;
            if (u < 0.0f || u > 1.0f) { return std::nullopt; }
            const Vector3 q = cross(offset, ab);
            const float v = dot(ray.direction, q) / determinant;
            if (v < 0.0f || u + v > 1.0f) { return std::nullopt; }
            const float distance = dot(ac, q) / determinant;
            return distance >= 0.0f ? std::optional{distance} : std::nullopt;
        }

        std::optional<float> hitMesh(const Ray& ray, const Matrix& matrix, const Studio::MeshData& mesh, bool mirrored)
        {
            std::optional<float> nearest;
            for (const Studio::MeshPart& part : mesh.parts)
            {
                std::vector<Vector3> points;
                points.reserve(part.vertices.size());
                for (const Studio::MeshVertex& vertex : part.vertices)
                {
                    const Vector3 local = mirrored ? Vector3{vertex.position.x, -vertex.position.y, vertex.position.z} : vertex.position;
                    points.push_back(Studio::transformPosition(matrix, local));
                }
                for (std::size_t i = 0; i + 2 < part.indices.size(); i += 3)
                {
                    if (std::max({part.indices[i], part.indices[i + 1], part.indices[i + 2]}) >= points.size()) { continue; }
                    const std::optional<float> hit = hitTriangle(ray, points[part.indices[i]], points[part.indices[i + 1]], points[part.indices[i + 2]]);
                    if (hit && (!nearest || *hit < *nearest)) { nearest = hit; }
                }
            }
            return nearest;
        }
    }

    void addParticles(const ParticleEmitter& emitter, const ViewCamera& camera, std::vector<Vector3>& corners, std::vector<Color>& colors)
    {
        const World& world = emitter.world();
        const Matrix place = Studio::toWorldMatrix(emitter.transform().world());
        const Vector3 right{camera.view.m11, camera.view.m21, camera.view.m31}, up{camera.view.m12, camera.view.m22, camera.view.m32},
                      towards{camera.view.m13, camera.view.m23, camera.view.m33};
        struct Seen { Vector3 at; float nearness; const ParticleEmitter::Particle* particle; };
        std::vector<Seen> seen;
        seen.reserve(emitter.particles().size());
        for (const ParticleEmitter::Particle& particle : emitter.particles())
        {
            const Vector3 at = toRender(world, emitter.followEntity ? Studio::transformPosition(place, particle.position) : particle.position);
            seen.push_back({at, dot(at, towards), &particle});
        }
        // Light that is added is the same in any order.
        if (!emitter.additive) { std::ranges::stable_sort(seen, {}, &Seen::nearness); }
        for (const Seen& one : seen)
        {
            const ParticleEmitter::Particle& particle = *one.particle;
            const float t = std::clamp(particle.age / particle.life, 0.0f, 1.0f);
            const float half = (emitter.startSize + (emitter.endSize - emitter.startSize) * t) * particle.size * 0.5f;
            const Vector3 x = (right * std::cos(particle.angle) + up * std::sin(particle.angle)) * half;
            const Vector3 y = (up * std::cos(particle.angle) - right * std::sin(particle.angle)) * half;
            corners.insert(corners.end(), {one.at - x + y, one.at + x + y, one.at + x - y, one.at - x - y});
            const auto mixed = [t](auto from, auto to) { return static_cast<decltype(from)>(std::lround(static_cast<float>(from) + (static_cast<float>(to) - static_cast<float>(from)) * t)); };
            colors.push_back({mixed(emitter.startColor.r, emitter.endColor.r), mixed(emitter.startColor.g, emitter.endColor.g),
                              mixed(emitter.startColor.b, emitter.endColor.b), mixed(emitter.startColor.a, emitter.endColor.a)});
        }
    }

    std::vector<PickHit> pickQuads(const std::vector<SpriteQuad>& quads, const Ray& ray)
    {
        std::vector<PickHit> hits;
        // Last drawn is on top.
        for (auto quad = quads.rbegin(); quad != quads.rend(); ++quad)
        {
            const auto& c = quad->corners;
            std::optional<float> hit = hitTriangle(ray, c[0], c[1], c[2]);
            if (!hit) { hit = hitTriangle(ray, c[0], c[2], c[3]); }
            if (hit && std::ranges::find(hits, quad->entity, &PickHit::entity) == hits.end()) { hits.push_back({quad->entity, *hit, ray.origin + ray.direction * *hit}); }
        }
        return hits;
    }

    std::vector<PickHit> pick(const World& world, const ViewCamera& camera, const Ray& ray,
                              const Studio::MeshProvider& meshes, const TextureSizeProvider& sizes, const TextLayoutProvider& texts)
    {
        std::vector<PickHit> hits;
        const auto add = [&](Entity& entity, float distance) {
            const auto found = std::ranges::find(hits, &entity, &PickHit::entity);
            if (found == hits.end()) { hits.push_back({&entity, distance, ray.origin + ray.direction * distance}); }
            else if (distance < found->distance) { *found = {&entity, distance, ray.origin + ray.direction * distance}; }
        };

        std::vector<PickHit> onSprites = pickQuads(spriteQuads(world, sizes, texts), ray);
        const std::size_t sprites = onSprites.size();

        world.each<MeshRenderer>([&](MeshRenderer& renderer) {
            if (const auto hit = hitMesh(ray, renderMatrix(renderer.entity()), primitiveMesh(renderer.shape), false)) { add(renderer.entity(), *hit); }
        });
        world.each<ModelRenderer>([&](ModelRenderer& renderer) {
            const Studio::MeshData* mesh = renderer.model.isSet() && meshes ? meshes(renderer.model.id) : nullptr;
            // Imported meshes are stored with +Y down.
            if (mesh != nullptr)
            {
                if (const auto hit = hitMesh(ray, renderMatrix(renderer.entity()), *mesh, true)) { add(renderer.entity(), *hit); }
            }
        });
        std::ranges::stable_sort(hits, {}, &PickHit::distance);
        hits.insert(hits.begin(), onSprites.begin(), onSprites.end());
        if (!camera.orthographic && sprites > 0) { std::ranges::stable_sort(hits, {}, &PickHit::distance); }
        return hits;
    }

    std::vector<ViewLight> collectLights(const World& world)
    {
        std::vector<ViewLight> lights;
        world.each<Light>([&](Light& light) {
            const Studio::WorldTransform at = light.entity().transform().world();
            ViewLight result;
            result.kind = light.kind;
            result.position = toRender(world, at.position);
            result.direction = normalize(toRender(world, Studio::rotate(at.rotation, {0.0f, 0.0f, world.isYUp() ? -1.0f : 1.0f})));
            const float scale = std::max(light.intensity, 0.0f) / 255.0f;
            result.color = {static_cast<float>(light.color.r) * scale, static_cast<float>(light.color.g) * scale, static_cast<float>(light.color.b) * scale};
            result.range = std::max(light.range, 0.001f);
            result.outerAngle = degreesToRadians(std::clamp(light.outerAngle, 0.1f, 89.9f));
            result.innerAngle = std::min(degreesToRadians(std::max(light.innerAngle, 0.0f)), result.outerAngle);
            result.drawDistance = light.drawDistance;
            lights.push_back(result);
        });
        return lights;
    }
}
