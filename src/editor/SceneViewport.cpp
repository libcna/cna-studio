// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Editor/SceneViewport.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>
#include <string>

#include "CNA/Gameplay/PrimitiveMesh.hpp"
#include "CNA/Gameplay/SceneInstance.hpp"
#include "CNA/Gameplay/Ui.hpp"
#include "CNA/Studio/Scene/BuiltinComponents.hpp"
#include "CNA/Studio/Scene/SceneCommands.hpp"
#include "CNA/Studio/Scene/SceneLock.hpp"

namespace CNA::Studio::Editor
{
    using namespace Gameplay;

    namespace
    {
        constexpr float kFieldOfView = 50.0f;
        constexpr float kClickSlack = 4.0f;    ///< Pixels a click may wander.
        constexpr float kGizmoPixels = 90.0f;
        constexpr float kHandlePixels = 8.0f;
        constexpr float kIconPixels = 12.0f;
        constexpr float kMaximumPitch = 1.553f;
        constexpr int kCircleSegments = 48;

        constexpr Color kAxisX{226, 72, 72, 255};
        constexpr Color kAxisY{104, 196, 92, 255};
        constexpr Color kAxisZ{84, 140, 240, 255};
        constexpr Color kFree{230, 224, 120, 255};
        constexpr Color kHovered{255, 255, 255, 255};
        constexpr Color kSelected{255, 170, 40, 255};
        constexpr Color kBox{92, 176, 168, 255};
        constexpr Color kCollider{120, 230, 110, 255};
        constexpr Color kTrigger{110, 210, 240, 255};
        constexpr Color kJoint{250, 200, 90, 255};
        constexpr Color kEdge{20, 24, 30, 255};
        constexpr Color kNormal{110, 190, 255, 255};
        constexpr Color kAlsoSelected{200, 130, 40, 255};
        constexpr Color kIcon{190, 200, 215, 255};
        constexpr Color kGrid{96, 102, 112, 90};
        constexpr Color kGridStrong{120, 128, 140, 170};

        float distanceToSegment(Vector2 point, Vector2 a, Vector2 b)
        {
            const Vector2 along = b - a;
            const float squared = along.x * along.x + along.y * along.y;
            const Vector2 from = point - a;
            const float t = squared > 0.0f ? std::clamp((from.x * along.x + from.y * along.y) / squared, 0.0f, 1.0f) : 0.0f;
            return length(point - (a + along * t));
        }

        float snapped(float value, float step, bool snap) { return snap && step > 0.0f ? std::round(value / step) * step : value; }

        /** @brief 1, 2 or 5 times a power of ten, at least @p wanted. */
        float niceStep(float wanted)
        {
            const float power = std::pow(10.0f, std::floor(std::log10(std::max(wanted, 1e-6f))));
            for (const float factor : {1.0f, 2.0f, 5.0f}) { if (power * factor >= wanted) { return power * factor; } }
            return power * 10.0f;
        }

        /** @brief Two directions that stand upright on @p axis and on each other. */
        std::pair<Vector3, Vector3> across(Vector3 axis)
        {
            const Vector3 first = normalize(cross(axis, std::fabs(axis.y) < 0.9f ? Vector3{0, 1, 0} : Vector3{1, 0, 0}));
            return {first, cross(axis, first)};
        }

        void addCircle(std::vector<GuideLine>& lines, Vector3 centre, Vector3 axis, float radius, Color color, bool inFront)
        {
            const auto [u, v] = across(axis);
            Vector3 before = centre + u * radius;
            for (int i = 1; i <= kCircleSegments; ++i)
            {
                const float angle = 2.0f * kPi * static_cast<float>(i) / kCircleSegments;
                const Vector3 next = centre + u * (radius * std::cos(angle)) + v * (radius * std::sin(angle));
                lines.push_back({before, next, color, inFront});
                before = next;
            }
        }

        void addBox(std::vector<GuideLine>& lines, const std::array<Vector3, 8>& corners, Color color)
        {
            for (int i = 0; i < 8; ++i)
            {
                for (const int bit : {1, 2, 4})
                {
                    if ((i & bit) == 0) { lines.push_back({corners[static_cast<std::size_t>(i)], corners[static_cast<std::size_t>(i | bit)], color, false}); }
                }
            }
        }

        std::array<Vector3, 8> cornersOf(const Matrix& matrix, Vector3 low, Vector3 high)
        {
            std::array<Vector3, 8> corners;
            for (int i = 0; i < 8; ++i)
            {
                corners[static_cast<std::size_t>(i)] = Studio::transformPosition(
                    matrix, {(i & 1) != 0 ? high.x : low.x, (i & 2) != 0 ? high.y : low.y, (i & 4) != 0 ? high.z : low.z});
            }
            return corners;
        }
    }

    void SceneViewport::Box::add(Vector3 p)
    {
        if (empty) { low = high = p; empty = false; return; }
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }

    SceneViewport::SceneViewport(EditorSession& session)
        : session_(session), types_(std::make_shared<ComponentTypes>()), meshes_([](const Uuid&) { return nullptr; }),
          textures_([](const Uuid&) { return Vector2{}; })
    {
        refresh();
    }

    void SceneViewport::setAssets(MeshProvider meshes, TextureSizeProvider textures, TextLayoutProvider texts)
    {
        meshes_ = std::move(meshes);
        textures_ = std::move(textures);
        texts_ = std::move(texts);
    }

    void SceneViewport::setMode(ViewMode mode)
    {
        (void)cancelDrag();
        mode_ = mode;
        hovered_ = Handle::None;
    }

    void SceneViewport::setTool(Tool tool)
    {
        (void)cancelDrag();
        tool_ = tool;
        hovered_ = Handle::None;
    }

    void SceneViewport::refresh()
    {
        if (world_ != nullptr && seenRevision_ == session_.revision()) { return; }
        const bool otherScene = seenScene_ != session_.sceneRevision();
        seenRevision_ = session_.revision();
        seenScene_ = session_.sceneRevision();
        world_ = std::make_unique<World>(types_, session_.scene().getCoordinates(), WorldMode::Preview);
        world_->setPrefabFactory(prefabFactoryFor(session_.studio().getAssets()));
        if (otherScene || !scenes_) { scenes_ = sceneReaderFor(session_.studio().getProject().getRootPath(), types_); }
        world_->setSceneReader(scenes_);
        world_->setModelProvider([this](const Uuid& id) { return meshes_ ? meshes_(id) : nullptr; });
        // Types that only the game has are missing here by design; the Problems panel reports others.
        (void)instantiateScene(*world_, session_.scene());
        // At the beginning of the animation.
        world_->each<ModelAnimation>([](ModelAnimation& animation) { animation.advance(0.0f); });
        world_->each<FollowJoint>([](FollowJoint& follower) { follower.follow(); });
        // As if they had been there for a while: a changed value is seen at once.
        world_->each<ParticleEmitter>([&](ParticleEmitter& emitter) {
            if (!animated_ && !session_.studio().isSelected(emitter.entity().id())) { return; }
            constexpr float kStep = 1.0f / 30.0f;
            for (float t = 0.0f; t < std::min(emitter.lifetime, 3.0f) && !emitter.isDone(); t += kStep) { emitter.advance(kStep); }
        });
        if (!otherScene) { return; }
        (void)cancelDrag();
        // A 2D scene opens as it is played; a 3D one where most of it can be seen.
        mode_ = session_.scene().getCoordinates() == SceneCoordinates::YUp ? ViewMode::ThreeD : ViewMode::TwoD;
        const ViewCamera game = gameView(*world_, 1.0f);
        height_ = 720.0f;
        centre_ = {};
        world_->each<Camera>([&](Camera& camera) {
            if (camera.projection != ProjectionKind::Orthographic || !camera.isPrimary) { return; }
            height_ = std::max(camera.orthographicSize, 0.01f) * 1.1f;
            centre_ = game.position;
        });
        pivot_ = centre_;
        distance_ = mode_ == ViewMode::ThreeD ? 12.0f : height_;
        yaw_ = mode_ == ViewMode::ThreeD ? 0.6f : 0.0f;
        pitch_ = mode_ == ViewMode::ThreeD ? -0.45f : 0.0f;
    }

    bool SceneViewport::animate(float seconds)
    {
        if (world_ == nullptr) { return false; }
        bool any = false;
        if (animated_) { world_->each<SpriteAnimation>([&](SpriteAnimation& animation) { animation.advance(seconds); any = true; }); }
        // Models and particles are only judged when they move, so those of what is selected always do.
        bool models = false;
        world_->each<ModelAnimation>([&](ModelAnimation& animation) {
            if (!animated_ && !session_.studio().isSelected(animation.entity().id())) { return; }
            animation.advance(seconds);
            models = true;
        });
        if (models) { world_->each<FollowJoint>([](FollowJoint& follower) { follower.follow(); }); any = true; }
        world_->each<ParticleEmitter>([&](ParticleEmitter& emitter) {
            if (!animated_ && !session_.studio().isSelected(emitter.entity().id())) { return; }
            if (emitter.isDone()) { emitter.restart(); }
            emitter.advance(seconds);
            any = true;
        });
        return any;
    }

    Vector3 SceneViewport::forward() const
    {
        return {-std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_), -std::cos(yaw_) * std::cos(pitch_)};
    }

    float SceneViewport::parallelHeight() const { return 2.0f * distance_ * std::tan(degreesToRadians(kFieldOfView) * 0.5f); }

    void SceneViewport::lookFrom(StandardView side)
    {
        constexpr float kQuarter = 1.57079633f;
        yaw_ = pitch_ = 0.0f;
        switch (side)
        {
            case StandardView::Front: break;
            case StandardView::Back: yaw_ = 2.0f * kQuarter; break;
            case StandardView::Left: yaw_ = -kQuarter; break;
            case StandardView::Right: yaw_ = kQuarter; break;
            case StandardView::Top: pitch_ = -kQuarter; break;
            case StandardView::Bottom: pitch_ = kQuarter; break;
        }
    }

    ViewCamera SceneViewport::camera() const
    {
        const float aspect = size_.y > 0.0f ? size_.x / size_.y : 1.0f;
        if (mode_ == ViewMode::Game) { return gameView(*world_, aspect); }
        ViewCamera camera;
        camera.clearColor = {58, 62, 70, 255};
        if (mode_ == ViewMode::TwoD)
        {
            // A 2D scene may put its layers at any depth.
            const float reach = std::max(10000.0f, height_ * 10.0f);
            camera.position = centre_;
            camera.view = lookAlong(centre_, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f});
            camera.projection = createOrthographic(height_ * aspect, height_, -reach, reach);
            camera.orthographic = true;
            return camera;
        }
        camera.position = pivot_ - forward() * distance_;
        camera.view = lookAlong(camera.position, forward(), {0.0f, 1.0f, 0.0f});
        if (parallel_)
        {
            const float reach = std::max(distance_ * 100.0f, 1000.0f);
            camera.projection = createOrthographic(parallelHeight() * aspect, parallelHeight(), -reach, reach);
            camera.orthographic = true;
            return camera;
        }
        camera.projection = createPerspectiveFieldOfView(degreesToRadians(kFieldOfView), aspect, std::max(distance_ * 0.01f, 0.01f),
                                                         std::max(distance_ * 100.0f, 1000.0f));
        return camera;
    }

    Ray SceneViewport::ray(StudioVector2 at) const { return pointerRay(camera(), at, size_); }

    float SceneViewport::unitsPerPixel(Vector3 at) const
    {
        const float pixels = std::max(size_.y, 1.0f);
        if (mode_ == ViewMode::TwoD) { return height_ / pixels; }
        if (mode_ == ViewMode::ThreeD && parallel_) { return parallelHeight() / pixels; }
        const float depth = std::max(dot(at - camera().position, forward()), 0.01f);
        return 2.0f * depth * std::tan(degreesToRadians(kFieldOfView) * 0.5f) / pixels;
    }

    Uuid SceneViewport::pick(StudioVector2 at) const
    {
        const ViewCamera view = camera();
        const SceneDocument& scene = session_.scene();
        // Icons first: they lie over the picture, and nothing else can be clicked to reach their entity.
        if (mode_ != ViewMode::Game)
        {
            Uuid nearest;
            float best = kIconPixels;
            for (const Entity* entity : world_->entities())
            {
                if (entity->get<Light>() == nullptr && entity->get<Camera>() == nullptr) { continue; }
                const auto pixel = project(view, toRender(*world_, entity->transform().worldPosition()), size_);
                if (pixel && length(*pixel - at) < best && !isEntityLocked(scene, entity->id())) { best = length(*pixel - at); nearest = entity->id(); }
            }
            if (nearest.isValid()) { return nearest; }
        }
        // What is on the window lies over everything in the scene.
        const float aspect = size_.x / std::max(size_.y, 1.0f);
        std::vector<PickHit> hits = pickQuads(screenQuads(*world_, aspect, textures_, texts_), pointerRay(screenCamera(aspect), at, size_));
        const std::vector<PickHit> behind = Gameplay::pick(*world_, view, ray(at), meshes_, textures_, texts_);
        hits.insert(hits.end(), behind.begin(), behind.end());
        for (const PickHit& hit : hits)
        {
            // What a prefab brought along is not in the document; its nearest ancestor there is.
            const Entity* entity = hit.entity;
            while (entity != nullptr && scene.findEntity(entity->id()) == nullptr) { entity = entity->parent(); }
            if (entity != nullptr && !isEntityLocked(scene, entity->id())) { return entity->id(); }
        }
        return {};
    }

    // --- the pointer ------------------------------------------------------------------------------

    SceneViewport::Action SceneViewport::navigationOf(PointerButton button, Modifiers modifiers) const
    {
        const bool flat = mode_ == ViewMode::TwoD;
        const StudioNavigationStyle style = session_.preferences().navigation;
        if (button == PointerButton::Middle)
        {
            if (style != StudioNavigationStyle::Blender) { return Action::Pan; }
            return modifiers.control ? Action::Dolly : modifiers.shift || flat ? Action::Pan : Action::Orbit;
        }
        if (button == PointerButton::Right)
        {
            if (style == StudioNavigationStyle::Maya && modifiers.alt) { return Action::Dolly; }
            return flat ? Action::Pan : Action::Look;
        }
        // In the 2D view Alt takes a tile.
        return modifiers.alt && !flat ? Action::Orbit : Action::None;
    }

    void SceneViewport::press(PointerButton button, StudioVector2 at, Modifiers modifiers)
    {
        if (action_ != Action::None || mode_ == ViewMode::Game) { return; }
        refresh();
        button_ = button;
        pressedAt_ = last_ = at;
        edited_ = false;
        if (action_ = navigationOf(button, modifiers); action_ != Action::None || button != PointerButton::Left) { return; }
        if (tool_ == Tool::Tiles && canPaint())
        {
            const std::optional<TileCoordinate> cell = cellAt(at);
            if (!cell) { return; }
            if (modifiers.alt)
            {
                // An empty place is no brush.
                if (const std::int64_t found = tilemap()->at(cell->x, cell->y); found != kEmptyTile) { tile = found; }
                return;
            }
            ++stroke_;
            strokeTile_ = modifiers.control ? kEmptyTile : tile;
            lastCell_ = *cell;
            action_ = modifiers.shift ? Action::Fill : Action::Paint;
            if (action_ == Action::Paint) { paintTo(*cell); }
            return;
        }
        if (const Handle handle = handleAt(at); handle != Handle::None) { beginGizmo(handle, at); return; }
        action_ = beginWindowDrag(at) ? Action::Window : Action::Click;
    }

    void SceneViewport::drag(StudioVector2 at, Modifiers modifiers)
    {
        const StudioVector2 by = at - last_;
        last_ = pointer_ = at;
        constexpr float kTurn = 0.005f;
        switch (action_)
        {
            case Action::Look:
            {
                // The eye stays, the pivot swings round it.
                const Vector3 eye = pivot_ - forward() * distance_;
                yaw_ -= by.x * kTurn;
                pitch_ = std::clamp(pitch_ - by.y * kTurn, -kMaximumPitch, kMaximumPitch);
                pivot_ = eye + forward() * distance_;
                break;
            }
            case Action::Orbit:
                yaw_ -= by.x * kTurn;
                pitch_ = std::clamp(pitch_ - by.y * kTurn, -kMaximumPitch, kMaximumPitch);
                break;
            case Action::Pan: pan(by); break;
            case Action::Dolly: zoom(pressedAt_, by.y * -0.03f); break;
            case Action::Gizmo: dragGizmo(at, snapping != modifiers.control); break;
            case Action::Window: if (edited_ || length(at - pressedAt_) > kClickSlack) { dragOnWindow(at, snapping != modifiers.control); } break;
            case Action::Paint: if (const auto cell = cellAt(at)) { paintTo(*cell); } break;
            case Action::Fill:
            case Action::Click:
            case Action::None: break;
        }
    }

    void SceneViewport::release(PointerButton button, StudioVector2 at, Modifiers modifiers)
    {
        if (action_ == Action::None || button != button_) { return; }
        const Action action = std::exchange(action_, Action::None);
        if ((action == Action::Click || (action == Action::Window && !edited_)) && length(at - pressedAt_) <= kClickSlack)
        {
            session_.select(pick(at), modifiers.control || modifiers.shift);
        }
        if (action == Action::Fill)
        {
            const std::optional<TileCoordinate> cell = cellAt(at);
            auto command = std::make_unique<PaintTilesCommand>(session_.studio().getScene(), session_.studio().getComponentRegistry(), session_.studio().getPrimarySelection(), stroke_);
            if (cell && command->paintRectangle(lastCell_, *cell, strokeTile_)) { session_.execute(std::move(command)); }
        }
        if (action == Action::Paint || action == Action::Window) { session_.endInteraction(); }
        if (action == Action::Gizmo)
        {
            session_.endInteraction();
            handle_ = Handle::None;
            starts_.clear();
        }
    }

    void SceneViewport::hover(StudioVector2 at)
    {
        pointer_ = at;
        if (action_ == Action::None) { hovered_ = mode_ == ViewMode::Game ? Handle::None : handleAt(at); }
    }

    void SceneViewport::wheel(StudioVector2 at, float notches) { zoom(at, session_.preferences().invertZoom ? -notches : notches); }

    void SceneViewport::zoom(StudioVector2 at, float notches)
    {
        const float factor = std::pow(0.85f, notches);
        if (mode_ == ViewMode::TwoD)
        {
            // What is under the pointer stays there.
            const Vector3 before = onViewPlane(at, centre_);
            height_ = std::clamp(height_ * factor, 0.001f, 1e7f);
            centre_ += before - onViewPlane(at, centre_);
        }
        else if (mode_ == ViewMode::ThreeD) { distance_ = std::clamp(distance_ * factor, 0.05f, 1e6f); }
    }

    bool SceneViewport::cancelDrag()
    {
        const Action action = std::exchange(action_, Action::None);
        if (action == Action::Gizmo)
        {
            session_.endInteraction();
            handle_ = Handle::None;
            starts_.clear();
            if (std::exchange(edited_, false)) { (void)session_.undo(); }
        }
        if (action == Action::Window)
        {
            session_.endInteraction();
            if (std::exchange(edited_, false)) { (void)session_.undo(); }
        }
        if (action == Action::Paint)
        {
            session_.endInteraction();
            if (std::exchange(edited_, false)) { (void)session_.undo(); }
        }
        return action != Action::None;
    }

    void SceneViewport::fly(float seconds, const std::set<char>& keys, bool fast)
    {
        if (action_ != Action::Look || keys.empty()) { return; }
        const Vector3 right{std::cos(yaw_), 0.0f, -std::sin(yaw_)};
        Vector3 way;
        const auto held = [&keys](char key) { return keys.contains(key) ? 1.0f : 0.0f; };
        way += forward() * (held('W') - held('S'));
        way += right * (held('D') - held('A'));
        way += Vector3{0.0f, 1.0f, 0.0f} * (held('E') - held('Q'));
        pivot_ += normalize(way) * (distance_ * (fast ? 2.5f : 0.8f) * session_.preferences().cameraSpeed * seconds);
    }

    void SceneViewport::pan(StudioVector2 by)
    {
        if (mode_ == ViewMode::TwoD)
        {
            const float unit = unitsPerPixel(centre_);
            centre_ += Vector3{-by.x * unit, by.y * unit, 0.0f};
            return;
        }
        const Vector3 right{std::cos(yaw_), 0.0f, -std::sin(yaw_)};
        const Vector3 up = cross(right, forward());
        const float unit = unitsPerPixel(pivot_);
        pivot_ += right * (-by.x * unit) + up * (by.y * unit);
    }

    Vector3 SceneViewport::onViewPlane(StudioVector2 at, Vector3 through) const
    {
        const Ray from = ray(at);
        const Vector3 normal = mode_ == ViewMode::TwoD ? Vector3{0.0f, 0.0f, -1.0f} : forward();
        const float slope = dot(from.direction, normal);
        return std::fabs(slope) < 1e-6f ? through : from.origin + from.direction * (dot(through - from.origin, normal) / slope);
    }

    // --- the gizmo --------------------------------------------------------------------------------

    std::optional<Vector3> SceneViewport::gizmoOrigin() const
    {
        if (mode_ == ViewMode::Game || tool_ == Tool::Select || tool_ == Tool::Tiles || session_.selectedRoots().empty()) { return std::nullopt; }
        const Entity* entity = world_->find(session_.studio().getPrimarySelection());
        if (entity == nullptr || isEntityLocked(session_.scene(), entity->id())) { entity = world_->find(session_.selectedRoots().front()); }
        // What is on the window is not where its position would be in the scene.
        if (entity == nullptr || onScreen(*entity) != nullptr || entity->get<Gameplay::UiElement>() != nullptr) { return std::nullopt; }
        if (const std::vector<Uuid> roots = session_.selectedRoots(); gizmoInMiddle && roots.size() > 1)
        {
            Vector3 middle;
            for (const Uuid& id : roots) { middle = middle + toRender(*world_, world_->find(id)->transform().worldPosition()) * (1.0f / static_cast<float>(roots.size())); }
            return middle;
        }
        return toRender(*world_, entity->transform().worldPosition());
    }

    std::vector<SceneViewport::Handle> SceneViewport::handles() const
    {
        const bool flat = mode_ == ViewMode::TwoD;
        if (tool_ == Tool::Rotate) { return flat ? std::vector{Handle::Z} : std::vector{Handle::X, Handle::Y, Handle::Z}; }
        return flat ? std::vector{Handle::Free, Handle::X, Handle::Y} : std::vector{Handle::Free, Handle::X, Handle::Y, Handle::Z};
    }

    Vector3 SceneViewport::axisOf(Handle handle) const
    {
        const Vector3 axis = handle == Handle::X ? Vector3{1, 0, 0} : handle == Handle::Y ? Vector3{0, 1, 0} : Vector3{0, 0, 1};
        if (tool_ != Tool::Scale && !ownAxes) { return axis; }
        const Entity* entity = world_->find(session_.studio().getPrimarySelection());
        return entity == nullptr ? axis : rotate(toRender(*world_, entity->transform().world().rotation), axis);
    }

    std::vector<GuideLine> SceneViewport::handleLines(Handle handle) const
    {
        std::vector<GuideLine> lines;
        const std::optional<Vector3> origin = gizmoOrigin();
        if (!origin) { return lines; }
        const float unit = unitsPerPixel(*origin);
        const float reach = kGizmoPixels * unit;
        const bool lit = handle == (action_ == Action::Gizmo ? handle_ : hovered_);
        if (handle == Handle::Free)
        {
            const Vector3 right = mode_ == ViewMode::TwoD ? Vector3{1, 0, 0} : Vector3{std::cos(yaw_), 0.0f, -std::sin(yaw_)};
            const Vector3 up = mode_ == ViewMode::TwoD ? Vector3{0, 1, 0} : cross(right, forward());
            const float half = 9.0f * unit;
            const Color color = lit ? kHovered : kFree;
            const std::array<Vector3, 4> corners{*origin - right * half - up * half, *origin + right * half - up * half,
                                                 *origin + right * half + up * half, *origin - right * half + up * half};
            for (std::size_t i = 0; i < 4; ++i) { lines.push_back({corners[i], corners[(i + 1) % 4], color, true}); }
            return lines;
        }
        const Vector3 axis = axisOf(handle);
        const Color color = lit ? kHovered : handle == Handle::X ? kAxisX : handle == Handle::Y ? kAxisY : kAxisZ;
        if (tool_ == Tool::Rotate) { addCircle(lines, *origin, axis, reach, color, true); return lines; }
        const Vector3 tip = *origin + axis * reach;
        const float head = 7.0f * unit;
        const auto [u, v] = across(axis);
        lines.push_back({*origin + axis * (12.0f * unit), tip, color, true});
        if (tool_ == Tool::Move)
        {
            for (const Vector3 side : {u, v, -u, -v}) { lines.push_back({tip + axis * (2.0f * head), tip + side * (head * 0.7f), color, true}); }
            for (const auto& [a, b] : {std::pair{u, v}, std::pair{v, -u}, std::pair{-u, -v}, std::pair{-v, u}})
            {
                lines.push_back({tip + a * (head * 0.7f), tip + b * (head * 0.7f), color, true});
            }
        }
        else
        {
            for (const float end : {-1.0f, 1.0f})
            {
                const Vector3 at = tip + axis * (end * head * 0.6f);
                const std::array<Vector3, 4> square{at + (u + v) * (head * 0.6f), at + (v - u) * (head * 0.6f), at - (u + v) * (head * 0.6f), at + (u - v) * (head * 0.6f)};
                for (std::size_t i = 0; i < 4; ++i) { lines.push_back({square[i], square[(i + 1) % 4], color, true}); }
            }
        }
        return lines;
    }

    SceneViewport::Handle SceneViewport::handleAt(StudioVector2 at) const
    {
        const ViewCamera view = camera();
        Handle found = Handle::None;
        float best = kHandlePixels;
        for (const Handle handle : handles())
        {
            for (const GuideLine& line : handleLines(handle))
            {
                const auto a = project(view, line.from, size_);
                const auto b = project(view, line.to, size_);
                if (!a || !b) { continue; }
                const float away = distanceToSegment(at, *a, *b);
                if (away < best) { best = away; found = handle; }
            }
            // Its inside counts too, and it is offered before the axes that begin there.
            if (handle == Handle::Free)
            {
                const auto middle = gizmoOrigin() ? project(view, *gizmoOrigin(), size_) : std::nullopt;
                if (middle && length(at - *middle) < 11.0f) { return Handle::Free; }
            }
        }
        return found;
    }

    float SceneViewport::alongAxis(StudioVector2 at) const
    {
        // Where the axis comes nearest to the line of sight through the pointer.
        const Ray sight = ray(at);
        const Vector3 between = sight.origin - dragOrigin_;
        const float slant = dot(dragAxis_, sight.direction);
        const float spread = 1.0f - slant * slant;
        if (spread < 1e-4f) { return dragStart_; }
        return (dot(between, dragAxis_) - slant * dot(between, sight.direction)) / spread;
    }

    float SceneViewport::angleAt(StudioVector2 at) const
    {
        const Ray sight = ray(at);
        const float facing = dot(sight.direction, dragAxis_);
        const auto [u, v] = across(dragAxis_);
        if (std::fabs(facing) > 0.12f)
        {
            const Vector3 arm = sight.origin + sight.direction * (dot(dragOrigin_ - sight.origin, dragAxis_) / facing) - dragOrigin_;
            return std::atan2(dot(arm, v), dot(arm, u));
        }
        // Seen from the side the ring is a line, and the way along it is the angle.
        const ViewCamera view = camera();
        const auto centre = project(view, dragOrigin_, size_);
        const Vector3 along = cross(dragAxis_, mode_ == ViewMode::TwoD ? Vector3{0, 0, 1} : -forward());
        const auto end = project(view, dragOrigin_ + along * (unitsPerPixel(dragOrigin_) * kGizmoPixels), size_);
        if (!centre || !end) { return 0.0f; }
        const Vector2 way = normalize(*end - *centre);
        const Vector2 moved = at - pressedAt_;
        return (moved.x * way.x + moved.y * way.y) / kGizmoPixels;
    }

    void SceneViewport::beginGizmo(Handle handle, StudioVector2 at)
    {
        const std::optional<Vector3> origin = gizmoOrigin();
        if (!origin) { return; }
        starts_.clear();
        for (const Uuid& id : session_.selectedRoots())
        {
            const Entity* entity = world_->find(id);
            if (entity == nullptr) { continue; }
            const Studio::WorldTransform world = entity->transform().world();
            Start start{id, toRender(*world_, world.position), toRender(*world_, world.rotation), entity->transform().scale, {}, false};
            if (entity->parent() != nullptr) { start.parent = entity->parent()->transform().world(); start.hasParent = true; }
            starts_.push_back(start);
        }
        action_ = Action::Gizmo;
        handle_ = handle;
        dragOrigin_ = *origin;
        dragAxis_ = axisOf(handle);
        dragStart_ = 0.0f;
        dragFrom_ = onViewPlane(at, dragOrigin_);
        dragStart_ = tool_ == Tool::Rotate ? angleAt(at) : handle == Handle::Free ? 0.0f : alongAxis(at);
        ++dragCount_;
    }

    void SceneViewport::dragGizmo(StudioVector2 at, bool snap)
    {
        // Always from where the drag began, never from the last step: rounding does not add up, and
        // going back to the start restores it.
        std::vector<EntityTransformEdit> edits;
        const auto local = [this](const Start& start, Vector3 position, const Quaternion& rotation) {
            Studio::WorldTransform world{toRender(*world_, position), toRender(*world_, rotation), {1.0f, 1.0f, 1.0f}};
            return start.hasParent ? localTransformUnder(world, start.parent) : world;
        };
        if (tool_ == Tool::Move)
        {
            Vector3 by;
            if (handle_ == Handle::Free)
            {
                by = onViewPlane(at, dragOrigin_) - dragFrom_;
                by = {snapped(by.x, moveStep, snap), snapped(by.y, moveStep, snap), snapped(by.z, moveStep, snap)};
            }
            else { by = dragAxis_ * snapped(alongAxis(at) - dragStart_, moveStep, snap); }
            for (const Start& start : starts_) { edits.push_back({start.entity, local(start, start.position + by, start.rotation).position, {}, {}}); }
        }
        else if (tool_ == Tool::Rotate)
        {
            const float angle = snapped(angleAt(at) - dragStart_, degreesToRadians(turnStep), snap);
            const Quaternion turn = axisAngle(dragAxis_, angle);
            for (const Start& start : starts_)
            {
                const Vector3 position = dragOrigin_ + rotate(turn, start.position - dragOrigin_);
                const Studio::WorldTransform there = local(start, position, normalizeRotation(combine(start.rotation, turn)));
                EntityTransformEdit edit{start.entity, {}, normalizeRotation(there.rotation), {}};
                if (starts_.size() > 1) { edit.position = there.position; }
                edits.push_back(edit);
            }
        }
        else if (tool_ == Tool::Scale)
        {
            const float moved = handle_ == Handle::Free ? (at.x - pressedAt_.x - (at.y - pressedAt_.y)) / kGizmoPixels
                                                        : (std::fabs(dragStart_) > 1e-6f ? alongAxis(at) / dragStart_ - 1.0f : 0.0f);
            const float factor = std::max(1.0f + snapped(moved, scaleStep, snap), 0.001f);
            for (const Start& start : starts_)
            {
                StudioVector3 size = start.localScale;
                if (handle_ == Handle::X || handle_ == Handle::Free) { size.x *= factor; }
                if (handle_ == Handle::Y || handle_ == Handle::Free) { size.y *= factor; }
                if (handle_ == Handle::Z || (handle_ == Handle::Free && mode_ != ViewMode::TwoD)) { size.z *= factor; }
                edits.push_back({start.entity, {}, {}, size});
            }
        }
        auto command = std::make_unique<TransformEntitiesCommand>(session_.studio().getScene(), std::move(edits), "gizmo-" + std::to_string(dragCount_));
        if (!command->isValid()) { return; }
        session_.execute(std::move(command), true);
        edited_ = true;
        refresh();
    }

    // --- what lies on the window ------------------------------------------------------------------

    std::optional<SceneViewport::Frame> SceneViewport::frameOnWindow(const Entity& entity) const
    {
        const float aspect = size_.x / std::max(size_.y, 1.0f), unit = size_.y / Gameplay::OnScreen::kScreenHeight;
        if (entity.get<Gameplay::UiElement>() != nullptr)
        {
            for (const Gameplay::UiPlace& place : Gameplay::placeUi(*world_, aspect))
            {
                if (place.entity == &entity) { return Frame{{place.box.x * unit, place.box.y * unit}, {(place.box.x + place.box.width) * unit, (place.box.y + place.box.height) * unit}}; }
            }
            return std::nullopt;
        }
        std::optional<Frame> frame;
        for (const SpriteQuad& quad : screenQuads(*world_, aspect, textures_, texts_))
        {
            if (quad.entity != &entity) { continue; }
            for (const Vector3& corner : quad.corners)
            {
                const Vector2 at = project(screenCamera(aspect), corner, size_).value_or(Vector2{});
                if (!frame) { frame = Frame{at, at}; }
                frame->low = {std::min(frame->low.x, at.x), std::min(frame->low.y, at.y)};
                frame->high = {std::max(frame->high.x, at.x), std::max(frame->high.y, at.y)};
            }
        }
        return frame;
    }

    bool SceneViewport::beginWindowDrag(StudioVector2 at)
    {
        constexpr float kEdge = 6.0f;
        if (tool_ != Tool::Move && tool_ != Tool::Scale) { return false; }
        const Entity* entity = world_->find(session_.studio().getPrimarySelection());
        if (entity == nullptr || isEntityLocked(session_.scene(), entity->id()) || session_.scene().findEntity(entity->id()) == nullptr) { return false; }
        const std::optional<Frame> frame = frameOnWindow(*entity);
        if (!frame || at.x < frame->low.x - kEdge || at.y < frame->low.y - kEdge || at.x > frame->high.x + kEdge || at.y > frame->high.y + kEdge) { return false; }
        const auto edge = [&](float value, float low, float high) { return std::fabs(value - high) <= kEdge ? 1.0f : std::fabs(value - low) <= kEdge ? -1.0f : 0.0f; };
        edge_ = {};
        const Gameplay::UiElement* element = entity->get<Gameplay::UiElement>();
        if (element != nullptr) { edge_ = {edge(at.x, frame->low.x, frame->high.x), edge(at.y, frame->low.y, frame->high.y)}; windowSize_ = element->size; }
        // Something on the window that lies over it is meant by the click, but not by a hand on the edge. What is in the
        // scene behind is not: a label is held by all of its box, not only by its letters.
        if (edge_ == StudioVector2{})
        {
            const Entity* other = world_->find(pick(at));
            if (other != nullptr && other != entity && frameOnWindow(*other)) { return false; }
        }
        // In a layout only the size is the element's own.
        const bool placed = element != nullptr && entity->parent() != nullptr && entity->parent()->get<Gameplay::UiLayout>() != nullptr;
        if (placed && edge_ == StudioVector2{}) { return false; }
        windowStart_ = entity->transform().position;
        ++dragCount_;
        return true;
    }

    void SceneViewport::dragOnWindow(StudioVector2 at, bool snap)
    {
        const Uuid id = session_.studio().getPrimarySelection();
        const float unit = Gameplay::OnScreen::kScreenHeight / std::max(size_.y, 1.0f);
        // Whole units: an interface is not placed by thousandths.
        const auto rounded = [&](float value) { return snap ? snapped(value, 10.0f, true) : std::round(value); };
        const Vector2 by{(at.x - pressedAt_.x) * unit, (at.y - pressedAt_.y) * unit};
        const Entity* entity = world_->find(id);
        if (entity == nullptr) { return; }
        const float up = world_->isYUp() ? -1.0f : 1.0f;
        StudioVector3 position = windowStart_;
        auto change = std::make_unique<CompositeCommand>(edge_ == StudioVector2{} ? "Move on the window" : "Resize on the window", "window-" + std::to_string(dragCount_));
        const Gameplay::UiElement* element = entity->get<Gameplay::UiElement>();
        if (edge_ == StudioVector2{} || element == nullptr)
        {
            position.x = rounded(position.x + by.x);
            position.y = rounded(position.y + by.y * up);
        }
        else
        {
            // The edge follows the pointer and the one across from it stays: what the box grows by on the side of
            // its anchor, its position makes up for.
            const int anchor = static_cast<int>(element->anchor);
            const Vector2 side{static_cast<float>(anchor % 3 - 1), static_cast<float>(anchor / 3 - 1)};
            Vector2 size{std::max(edge_.x != 0.0f ? rounded(windowSize_.x + by.x * edge_.x) : windowSize_.x, 1.0f), std::max(edge_.y != 0.0f ? rounded(windowSize_.y + by.y * edge_.y) : windowSize_.y, 1.0f)};
            position.x += (size.x - windowSize_.x) * edge_.x * (1.0f + side.x * edge_.x) * 0.5f;
            position.y += (size.y - windowSize_.y) * edge_.y * (1.0f + side.y * edge_.y) * 0.5f * up;
            change->add(std::make_unique<SetPropertyCommand>(session_.studio().getScene(), id, BuiltinComponentIds::kUiElement, "size", PropertyValue{size}));
        }
        // In a layout only the size is the element's own.
        if (entity->parent() == nullptr || entity->parent()->get<Gameplay::UiLayout>() == nullptr) { change->add(std::make_unique<SetPropertyCommand>(session_.studio().getScene(), id, BuiltinComponentIds::kTransform, "position", PropertyValue{position})); }
        session_.execute(std::move(change), true);
        edited_ = true;
        refresh();
    }

    // --- what is drawn over the scene -------------------------------------------------------------

    SceneViewport::Box SceneViewport::boundsOf(const Entity& entity) const
    {
        Box box;
        const Matrix matrix = renderMatrix(entity);
        const auto addMesh = [&](const MeshData& mesh, bool imported) {
            for (const MeshPart& part : mesh.parts)
            {
                for (const MeshVertex& vertex : part.vertices)
                {
                    box.add(Studio::transformPosition(matrix, {vertex.position.x, imported ? -vertex.position.y : vertex.position.y, vertex.position.z}));
                }
            }
        };
        if (const MeshRenderer* mesh = entity.get<MeshRenderer>()) { addMesh(primitiveMesh(mesh->shape), false); }
        if (const ModelRenderer* model = entity.get<ModelRenderer>()) { if (const MeshData* mesh = meshes_(model->model.id)) { addMesh(*mesh, true); } }
        return box;
    }

    void SceneViewport::addEdges(std::vector<GuideLine>& lines) const
    {
        // More would be a solid colour, and slow.
        constexpr std::size_t kMost = 60000;
        const auto add = [&](const Entity& entity, const MeshData& mesh, bool imported) {
            const Matrix matrix = renderMatrix(entity);
            const float normals = 12.0f * unitsPerPixel(toRender(*world_, entity.transform().worldPosition()));
            const auto place = [imported](const Vector3& p) { return Vector3{p.x, imported ? -p.y : p.y, p.z}; };
            for (const MeshPart& part : mesh.parts)
            {
                std::vector<Vector3> points;
                points.reserve(part.vertices.size());
                for (const MeshVertex& vertex : part.vertices) { points.push_back(Studio::transformPosition(matrix, place(vertex.position))); }
                if (edges != Edges::None)
                {
                    const Color color = edges == Edges::Only && session_.studio().isSelected(entity.id()) ? kSelected : kEdge;
                    std::set<std::pair<std::uint32_t, std::uint32_t>> drawn;
                    for (std::size_t i = 0; i + 2 < part.indices.size() && lines.size() < kMost; i += 3)
                    {
                        for (std::size_t k = 0; k < 3; ++k)
                        {
                            const auto [a, b] = std::minmax(part.indices[i + k], part.indices[i + (k + 1) % 3]);
                            if (drawn.emplace(a, b).second) { lines.push_back({points[a], points[b], color, false}); }
                        }
                    }
                }
                for (std::size_t i = 0; showNormals && i < points.size() && lines.size() < kMost; ++i)
                {
                    // Through a point beside it, so that a mirrored or stretched entity shows where it really points.
                    const Vector3 normal = place(part.vertices[i].normal);
                    const Vector3 away = Studio::transformPosition(matrix, place(part.vertices[i].position) + normal) - points[i];
                    if (length(away) > 1e-9f) { lines.push_back({points[i], points[i] + normalize(away) * normals, kNormal, false}); }
                }
            }
        };
        for (const Entity* entity : world_->entities())
        {
            if (const MeshRenderer* mesh = entity->get<MeshRenderer>()) { add(*entity, primitiveMesh(mesh->shape), false); }
            if (const ModelRenderer* model = entity->get<ModelRenderer>()) { if (const MeshData* mesh = meshes_(model->model.id)) { add(*entity, *mesh, true); } }
        }
    }

    void SceneViewport::addOutline(const Entity& entity, std::vector<GuideLine>& lines) const
    {
        const Color color = !session_.studio().isSelected(entity.id()) ? kBox : entity.id() == session_.studio().getPrimarySelection() ? kSelected : kAlsoSelected;
        const Matrix matrix = renderMatrix(entity);
        const auto outline = [&](const MeshData& mesh, bool imported) {
            Box box;
            for (const MeshPart& part : mesh.parts)
            {
                for (const MeshVertex& vertex : part.vertices) { box.add({vertex.position.x, imported ? -vertex.position.y : vertex.position.y, vertex.position.z}); }
            }
            if (!box.empty) { addBox(lines, cornersOf(matrix, box.low, box.high), color); }
        };
        if (const MeshRenderer* mesh = entity.get<MeshRenderer>()) { outline(primitiveMesh(mesh->shape), false); }
        if (const ModelRenderer* model = entity.get<ModelRenderer>()) { if (const MeshData* mesh = meshes_(model->model.id)) { outline(*mesh, true); } }
    }

    std::optional<std::pair<StudioVector3, StudioVector3>> SceneViewport::extentOf(const Uuid& id) const
    {
        const Entity* entity = world_->find(id);
        if (entity == nullptr) { return std::nullopt; }
        Box box;
        const auto mirrored = [&](Vector3 p) { return world_->isYUp() ? p : Vector3{p.x, -p.y, p.z}; };
        const auto addMesh = [&](const MeshData& mesh, bool imported) {
            for (const MeshPart& part : mesh.parts)
            {
                for (const MeshVertex& vertex : part.vertices) { box.add(mirrored({vertex.position.x, imported ? -vertex.position.y : vertex.position.y, vertex.position.z})); }
            }
        };
        if (const MeshRenderer* mesh = entity->get<MeshRenderer>()) { addMesh(primitiveMesh(mesh->shape), false); }
        if (const ModelRenderer* model = entity->get<ModelRenderer>()) { if (const MeshData* mesh = meshes_ ? meshes_(model->model.id) : nullptr) { addMesh(*mesh, true); } }
        const std::optional<Matrix> back = Studio::invert(Studio::toWorldMatrix(entity->transform().world()));
        for (const SpriteQuad& quad : spriteQuads(*world_, textures_, texts_))
        {
            if (quad.entity != entity || quad.missing || quad.emitter != nullptr || !back) { continue; }
            for (const Vector3& corner : quad.corners) { box.add(Studio::transformPosition(*back, mirrored(corner))); }
        }
        if (box.empty) { return std::nullopt; }
        return std::pair{box.low, box.high};
    }

    void SceneViewport::addColliders(const Entity& entity, std::vector<GuideLine>& lines) const
    {
        const Studio::WorldTransform at = entity.transform().world();
        const Vector3 scale{std::fabs(at.scale.x), std::fabs(at.scale.y), std::fabs(at.scale.z)};
        const bool flat = !world_->isYUp();
        for (const std::unique_ptr<Component>& component : entity.components())
        {
            if (const auto* joint = dynamic_cast<const Joint*>(component.get()))
            {
                const auto spot = [](const Studio::WorldTransform& of, const Vector3& p) { return of.position + rotate(of.rotation, {p.x * of.scale.x, p.y * of.scale.y, p.z * of.scale.z}); };
                const Vector3 held = spot(at, joint->anchor);
                const float size = flat ? 24.0f : 0.5f;
                const auto line = [&](const Vector3& from, const Vector3& to) { lines.push_back({toRender(*world_, from), toRender(*world_, to), kJoint, true}); };
                const Entity* other = joint->other.get();
                if (joint->kind == JointKind::Distance)
                {
                    line(held, other != nullptr ? spot(other->transform().world(), joint->otherAnchor) : spot(at, joint->otherAnchor));
                    continue;
                }
                if (joint->kind == JointKind::Slider || (joint->kind == JointKind::Hinge && !flat))
                {
                    const Vector3 along = normalize(rotate(at.rotation, joint->axis)) * size;
                    line(held - along, held + along);
                }
                for (const Vector3& way : {Vector3{1, 0, 0}, Vector3{0, 1, 0}, Vector3{0, 0, 1}}) { line(held - way * (size * 0.2f), held + way * (size * 0.2f)); }
                if (other != nullptr) { line(held, other->transform().world().position); }
                continue;
            }
            if (const auto* wheel = dynamic_cast<const Wheel*>(component.get()))
            {
                const Wheel::Size size = wheel->size();
                const Vector3 up{0.0f, flat ? -1.0f : 1.0f, 0.0f};
                const Vector3 ahead = normalize(cross(up, size.axle)), high = normalize(cross(size.axle, ahead));
                const auto line = [&](const Vector3& from, const Vector3& to) { lines.push_back({toRender(*world_, at.position + from), toRender(*world_, at.position + to), kJoint, true}); };
                for (const float side : flat ? std::vector<float>{0.0f} : std::vector<float>{-0.5f, 0.5f})
                {
                    const auto point = [&](int i) { const float angle = 2.0f * kPi * static_cast<float>(i) / kCircleSegments; return size.axle * (side * size.width) + ahead * (size.radius * std::cos(angle)) + high * (size.radius * std::sin(angle)); };
                    for (int i = 0; i < kCircleSegments; ++i) { line(point(i), point(i + 1)); }
                }
                line(up * -wheel->travel, up * wheel->travel);
                for (const float end : {-1.0f, 1.0f}) { line(up * (end * wheel->travel) - ahead * (size.radius * 0.2f), up * (end * wheel->travel) + ahead * (size.radius * 0.2f)); }
                continue;
            }
            // As gameplay/src/Physics.cpp makes the shapes: what is round stays round.
            const auto* collider = dynamic_cast<const Collider*>(component.get());
            if (collider == nullptr) { continue; }
            const Color color = collider->trigger ? kTrigger : kCollider;
            const Vector3 centre{collider->center.x * at.scale.x, collider->center.y * at.scale.y, collider->center.z * at.scale.z};
            const auto place = [&](Vector3 p) { return toRender(*world_, at.position + rotate(at.rotation, centre + p)); };
            if (const auto* tiles = dynamic_cast<const TilemapCollider*>(collider))
            {
                for (const Rectangle& area : tiles->solidAreas())
                {
                    const auto corner = [&](int x, int y) {
                        return place({static_cast<float>(x) * at.scale.x, static_cast<float>(flat ? y : -y) * at.scale.y, 0.0f});
                    };
                    const std::array<Vector3, 4> around{corner(area.x, area.y), corner(area.x + area.width, area.y), corner(area.x + area.width, area.y + area.height), corner(area.x, area.y + area.height)};
                    for (std::size_t i = 0; i < 4; ++i) { lines.push_back({around[i], around[(i + 1) % 4], color, true}); }
                }
                continue;
            }
            if (const auto* model = dynamic_cast<const ModelCollider*>(collider))
            {
                const auto sized = [&](const Vector3& p) { return Vector3{p.x * at.scale.x, p.y * at.scale.y, flat ? 0.0f : p.z * at.scale.z}; };
                for (const auto& [from, to] : model->outline()) { lines.push_back({place(sized(from)), place(sized(to)), color, false}); }
                continue;
            }
            if (const auto* box = dynamic_cast<const BoxCollider*>(collider))
            {
                const Vector3 half{box->size.x * scale.x * 0.5f, box->size.y * scale.y * 0.5f, box->size.z * scale.z * 0.5f};
                std::array<Vector3, 8> corners;
                for (std::size_t i = 0; i < 8; ++i) { corners[i] = place({(i & 1) != 0 ? half.x : -half.x, (i & 2) != 0 ? half.y : -half.y, (i & 4) != 0 ? half.z : -half.z}); }
                addBox(lines, corners, color);
                continue;
            }
            float radius = 0.0f;
            float straight = 0.0f;  // Half of what is between the round ends.
            if (const auto* sphere = dynamic_cast<const SphereCollider*>(collider)) { radius = sphere->radius * (flat ? std::max(scale.x, scale.y) : std::max({scale.x, scale.y, scale.z})); }
            else if (const auto* capsule = dynamic_cast<const CapsuleCollider*>(collider))
            {
                radius = capsule->radius * (flat ? scale.x : std::max(scale.x, scale.z));
                straight = std::max(0.0f, capsule->height * scale.y * 0.5f - radius);
            }
            // Three circles, two of them drawn apart along Y.
            const auto ring = [&](Vector3 u, Vector3 v, float apart) {
                const auto point = [&](int i) {
                    const float angle = 2.0f * kPi * static_cast<float>(i) / kCircleSegments;
                    const float side = std::sin(angle);
                    return u * (radius * std::cos(angle)) + v * (radius * side) + Vector3{0, side > 1e-5f ? apart : side < -1e-5f ? -apart : 0.0f, 0};
                };
                for (int i = 0; i < kCircleSegments; ++i) { lines.push_back({place(point(i)), place(point(i + 1)), color, false}); }
            };
            ring({1, 0, 0}, {0, 1, 0}, straight);
            ring({0, 0, 1}, {0, 1, 0}, straight);
            for (const float end : straight > 0.0f ? std::vector<float>{-straight, straight} : std::vector<float>{0.0f})
            {
                for (int i = 0; i < kCircleSegments; ++i)
                {
                    const auto point = [&](int k) { const float angle = 2.0f * kPi * static_cast<float>(k) / kCircleSegments; return Vector3{radius * std::cos(angle), end, radius * std::sin(angle)}; };
                    lines.push_back({place(point(i)), place(point(i + 1)), color, false});
                }
            }
        }
    }

    void SceneViewport::addIcon(const Entity& entity, bool selected, std::vector<GuideLine>& lines) const
    {
        const Vector3 at = toRender(*world_, entity.transform().worldPosition());
        const float unit = unitsPerPixel(at);
        const float size = kIconPixels * unit;
        const Quaternion turn = toRender(*world_, entity.transform().world().rotation);
        const Vector3 along = rotate(turn, {0.0f, 0.0f, world_->isYUp() ? -1.0f : 1.0f});
        const Color color = selected ? kSelected : kIcon;
        const Vector3 facing = mode_ == ViewMode::TwoD ? Vector3{0, 0, 1} : forward();
        if (const Light* light = entity.get<Light>())
        {
            const Color shown = selected ? kSelected : Color{light->color.r, light->color.g, light->color.b, 255};
            addCircle(lines, at, facing, size * 0.6f, shown, true);
            if (light->kind == LightKind::Point)
            {
                if (selected) { for (const Vector3 axis : {Vector3{1, 0, 0}, Vector3{0, 1, 0}, Vector3{0, 0, 1}}) { addCircle(lines, at, axis, light->range, kAlsoSelected, false); } }
                return;
            }
            lines.push_back({at, at + along * (size * 3.0f), shown, true});
            if (light->kind == LightKind::Spot && selected)
            {
                const float radius = light->range * std::tan(degreesToRadians(std::clamp(light->outerAngle, 0.1f, 85.0f)));
                const Vector3 end = at + along * light->range;
                const auto [u, v] = across(along);
                addCircle(lines, end, along, radius, kAlsoSelected, false);
                for (const Vector3 side : {u, v, -u, -v}) { lines.push_back({at, end + side * radius, kAlsoSelected, false}); }
            }
            return;
        }
        if (entity.get<ParticleEmitter>() != nullptr)
        {
            // A fan, to where they fly.
            const Vector3 up = rotate(turn, {0, 1, 0}), side = rotate(turn, {1, 0, 0});
            for (const float lean : {-0.5f, 0.0f, 0.5f}) { lines.push_back({at, at + normalize(up + side * lean) * (size * 1.6f), color, true}); }
            addCircle(lines, at, facing, size * 0.3f, color, true);
            return;
        }
        if (const Camera* camera = entity.get<Camera>())
        {
            // What it will show, as far as it sees or as far as is useful to draw.
            const float aspect = 16.0f / 9.0f;
            const ViewCamera view = viewFrom(*camera, aspect);
            const std::optional<Matrix> back = Studio::invert(Studio::multiply(view.view, view.projection));
            addCircle(lines, at, facing, size * 0.6f, color, true);
            if (!back) { return; }
            const float reach = selected ? distance_ * 0.5f : size * 2.5f;
            std::array<Vector3, 4> far;
            for (std::size_t i = 0; i < 4; ++i)
            {
                const float x = i == 0 || i == 3 ? -1.0f : 1.0f;
                const float y = i < 2 ? -1.0f : 1.0f;
                float w = 1.0f;
                const Vector3 nearPoint = Studio::transformWithPerspective(*back, {x, y, 0.0f}, w);
                const Vector3 farPoint = Studio::transformWithPerspective(*back, {x, y, 1.0f}, w);
                if (view.orthographic) { far[i] = Vector3{nearPoint.x, nearPoint.y, at.z}; continue; }
                far[i] = at + normalize(farPoint - nearPoint) * reach;
                lines.push_back({at, far[i], color, false});
            }
            if (view.orthographic && !selected) { return; }
            for (std::size_t i = 0; i < 4; ++i) { lines.push_back({far[i], far[(i + 1) % 4], color, false}); }
            return;
        }
        if (selected)
        {
            for (const Vector3 axis : {Vector3{1, 0, 0}, Vector3{0, 1, 0}, Vector3{0, 0, 1}}) { lines.push_back({at - axis * size, at + axis * size, color, true}); }
        }
    }

    void SceneViewport::addGrid(std::vector<GuideLine>& lines) const
    {
        const bool flat = mode_ == ViewMode::TwoD;
        const float across = flat ? height_ * std::max(size_.x / std::max(size_.y, 1.0f), 1.0f) : distance_ * 6.0f;
        const float step = niceStep((flat ? height_ : distance_ * 1.5f) / 24.0f);
        const Vector3 middle = flat ? centre_ : pivot_;
        const int half = static_cast<int>(std::ceil(across * 0.5f / step)) + 1;
        const float x0 = std::round(middle.x / step) * step;
        const float y0 = std::round((flat ? middle.y : middle.z) / step) * step;
        const float extent = static_cast<float>(half) * step;
        const auto point = [flat](float a, float b) { return flat ? Vector3{a, b, 0.0f} : Vector3{a, 0.0f, b}; };
        for (int i = -half; i <= half; ++i)
        {
            const float x = x0 + static_cast<float>(i) * step;
            const float y = y0 + static_cast<float>(i) * step;
            const auto colorOf = [step](float at, Color axis) {
                const long line = std::lround(at / step);
                return line == 0 ? axis : line % 10 == 0 ? kGridStrong : kGrid;
            };
            lines.push_back({point(x, y0 - extent), point(x, y0 + extent), colorOf(x, flat ? kAxisY : kAxisZ), false});
            lines.push_back({point(x0 - extent, y), point(x0 + extent, y), colorOf(y, kAxisX), false});
        }
    }

    // --- tiles --------------------------------------------------------------------------------------

    std::optional<TilemapGrid> SceneViewport::tilemap() const
    {
        const StudioEntity* entity = session_.scene().findEntity(session_.studio().getPrimarySelection());
        const StudioComponent* map = entity != nullptr ? entity->findComponent(BuiltinComponentIds::kTilemap) : nullptr;
        if (map == nullptr) { return std::nullopt; }
        return readTilemapGrid(*map, session_.studio().getComponentRegistry().find(BuiltinComponentIds::kTilemap));
    }

    bool SceneViewport::canPaint() const
    {
        const StudioEntity* entity = session_.scene().findEntity(session_.studio().getPrimarySelection());
        return mode_ == ViewMode::TwoD && entity != nullptr && entity->findComponent(BuiltinComponentIds::kTilemap) != nullptr && !isEntityLocked(session_.scene(), entity->getId());
    }

    std::optional<TileCoordinate> SceneViewport::cellAt(StudioVector2 at) const
    {
        const Entity* entity = world_->find(session_.studio().getPrimarySelection());
        const Gameplay::Tilemap* map = entity != nullptr ? entity->get<Gameplay::Tilemap>() : nullptr;
        if (map == nullptr || map->tileWidth <= 0 || map->tileHeight <= 0) { return std::nullopt; }
        const Matrix matrix = Gameplay::renderMatrix(*entity);
        const std::optional<Matrix> back = Studio::invert(matrix);
        if (!back) { return std::nullopt; }
        // In the map's own space it hangs down from its origin, whichever way the scene's Y points.
        const Vector3 local = Studio::transformPosition(*back, onViewPlane(at, toRender(*world_, entity->transform().worldPosition())));
        return TileCoordinate{static_cast<int>(std::floor(local.x / static_cast<float>(map->tileWidth))), static_cast<int>(std::floor(-local.y / static_cast<float>(map->tileHeight)))};
    }

    void SceneViewport::paintTo(TileCoordinate cell)
    {
        auto command = std::make_unique<PaintTilesCommand>(session_.studio().getScene(), session_.studio().getComponentRegistry(), session_.studio().getPrimarySelection(), stroke_);
        const int steps = std::min(std::max({std::abs(cell.x - lastCell_.x), std::abs(cell.y - lastCell_.y), 1}), 4096);
        for (int i = 0; i <= steps; ++i)
        {
            const float part = static_cast<float>(i) / static_cast<float>(steps);
            const auto between = [part](int from, int to) { return static_cast<int>(std::lround(static_cast<float>(from) + static_cast<float>(to - from) * part)); };
            (void)command->paint(between(lastCell_.x, cell.x), between(lastCell_.y, cell.y), strokeTile_);
        }
        lastCell_ = cell;
        if (!command->isValid()) { return; }
        session_.execute(std::move(command), edited_);
        edited_ = true;
    }

    void SceneViewport::addTileGuides(std::vector<GuideLine>& lines) const
    {
        const Entity* entity = world_->find(session_.studio().getPrimarySelection());
        const Gameplay::Tilemap* map = entity != nullptr ? entity->get<Gameplay::Tilemap>() : nullptr;
        if (map == nullptr) { return; }
        const Matrix matrix = Gameplay::renderMatrix(*entity);
        const auto frame = [&](int left, int top, int right, int bottom, StudioColor color) {
            const auto corner = [&](int x, int y) { return Studio::transformPosition(matrix, Vector3{static_cast<float>(x * map->tileWidth), static_cast<float>(-y * map->tileHeight), 0.0f}); };
            const std::array corners{corner(left, top), corner(right, top), corner(right, bottom), corner(left, bottom)};
            for (std::size_t i = 0; i < 4; ++i) { lines.push_back({corners[i], corners[(i + 1) % 4], color, true}); }
        };
        frame(0, 0, map->columns, map->rows, kSelected);
        if (tool_ != Tool::Tiles) { return; }
        const std::optional<TileCoordinate> cell = cellAt(pointer_);
        if (!cell) { return; }
        const TileCoordinate from = action_ == Action::Fill ? lastCell_ : *cell;
        const TileCoordinate low{std::max(std::min(from.x, cell->x), 0), std::max(std::min(from.y, cell->y), 0)};
        const TileCoordinate high{std::min(std::max(from.x, cell->x), map->columns - 1), std::min(std::max(from.y, cell->y), map->rows - 1)};
        if (low.x <= high.x && low.y <= high.y) { frame(low.x, low.y, high.x + 1, high.y + 1, {255, 255, 255, 255}); }
    }

    std::vector<GuideLine> SceneViewport::guides() const
    {
        std::vector<GuideLine> lines;
        if (mode_ == ViewMode::Game) { return lines; }
        if (showGrid) { addGrid(lines); }
        if (edges != Edges::None || showNormals) { addEdges(lines); }
        for (const SpriteQuad& quad : spriteQuads(*world_, textures_, texts_))
        {
            // Of a tilemap the frame is shown, not every tile's.
            if (quad.entity == nullptr || quad.emitter != nullptr || !session_.studio().isSelected(quad.entity->id()) || quad.entity->get<Gameplay::Tilemap>() != nullptr) { continue; }
            for (std::size_t i = 0; i < 4; ++i) { lines.push_back({quad.corners[i], quad.corners[(i + 1) % 4], kSelected, true}); }
        }
        const float aspect = size_.x / std::max(size_.y, 1.0f);
        const ViewCamera seen = camera();
        const auto outline = [&](const std::array<Vector2, 4>& pixels) {
            // Guides are drawn in the scene: at the points that are seen where the corners are.
            std::array<Vector3, 4> corners;
            for (std::size_t i = 0; i < 4; ++i)
            {
                const Ray through = pointerRay(seen, pixels[i], size_);
                corners[i] = through.origin + through.direction;
            }
            for (std::size_t i = 0; i < 4; ++i) { lines.push_back({corners[i], corners[(i + 1) % 4], kSelected, true}); }
        };
        for (const SpriteQuad& quad : screenQuads(*world_, aspect, textures_, texts_))
        {
            if (quad.entity == nullptr || !session_.studio().isSelected(quad.entity->id()) || quad.entity->get<Gameplay::Tilemap>() != nullptr || quad.entity->get<Gameplay::UiElement>() != nullptr) { continue; }
            outline({project(screenCamera(aspect), quad.corners[0], size_).value_or(Vector2{}), project(screenCamera(aspect), quad.corners[1], size_).value_or(Vector2{}),
                     project(screenCamera(aspect), quad.corners[2], size_).value_or(Vector2{}), project(screenCamera(aspect), quad.corners[3], size_).value_or(Vector2{})});
        }
        // An element is shown by its box, whether anything is to be seen in it or not.
        for (const Uuid& id : session_.studio().getSelection())
        {
            const Entity* entity = world_->find(id);
            if (entity == nullptr || entity->get<Gameplay::UiElement>() == nullptr) { continue; }
            if (const std::optional<Frame> frame = frameOnWindow(*entity)) { outline({frame->low, {frame->high.x, frame->low.y}, frame->high, {frame->low.x, frame->high.y}}); }
        }
        for (const Entity* entity : world_->entities())
        {
            const bool selected = session_.studio().isSelected(entity->id());
            if (selected || showBoxes) { addOutline(*entity, lines); }
            if (selected || showColliders) { addColliders(*entity, lines); }
            if (onScreen(*entity) == nullptr) { addIcon(*entity, selected, lines); }
        }
        if (canPaint()) { addTileGuides(lines); }
        if (gizmoOrigin())
        {
            for (const Handle handle : handles())
            {
                const std::vector<GuideLine> part = handleLines(handle);
                lines.insert(lines.end(), part.begin(), part.end());
            }
        }
        return lines;
    }

    void SceneViewport::focus()
    {
        refresh();
        Box box;
        const auto include = [&](const Entity& entity, const auto& self) -> void {
            const Box own = boundsOf(entity);
            if (!own.empty) { box.add(own.low); box.add(own.high); }
            else { box.add(toRender(*world_, entity.transform().worldPosition())); }
            for (const Entity* child : entity.children()) { self(*child, self); }
        };
        const std::vector<Uuid>& chosen = session_.studio().getSelection();
        for (const Entity* entity : world_->entities())
        {
            if (chosen.empty() ? entity->parent() == nullptr : session_.studio().isSelected(entity->id())) { include(*entity, include); }
        }
        for (const SpriteQuad& quad : spriteQuads(*world_, textures_, texts_))
        {
            if (quad.entity == nullptr || (!chosen.empty() && !session_.studio().isSelected(quad.entity->id()))) { continue; }
            for (const Vector3& corner : quad.corners) { box.add(corner); }
        }
        if (box.empty) { return; }
        const float radius = std::max(length(box.high - box.low) * 0.5f, 0.0f);
        const bool flat = mode_ == ViewMode::TwoD;
        pivot_ = centre_ = (box.low + box.high) * 0.5f;
        if (radius <= 1e-4f) { return; }  // A single point: only turn to it.
        if (flat) { height_ = std::max(radius * 2.6f, 0.01f); }
        else { distance_ = std::max(radius / std::sin(degreesToRadians(kFieldOfView) * 0.5f) * 1.1f, 0.1f); }
    }

    StudioVector3 SceneViewport::placeForNew() const
    {
        const bool flat = mode_ == ViewMode::TwoD;
        const Vector3 at = flat ? Vector3{centre_.x, centre_.y, 0.0f} : Vector3{pivot_.x, std::max(pivot_.y, 0.0f), pivot_.z};
        const auto round = [](float value) { return std::round(value * 2.0f) / 2.0f + 0.0f; };
        const Vector3 placed = toRender(*world_, Vector3{round(at.x), round(at.y), round(at.z)});
        return {placed.x + 0.0f, placed.y + 0.0f, placed.z + 0.0f};
    }

    StudioVector3 SceneViewport::placeAt(StudioVector2 at) const
    {
        const Ray sight = ray(at);
        const bool flat = mode_ == ViewMode::TwoD;
        const float height = flat ? sight.origin.z : sight.origin.y;
        const float falling = flat ? sight.direction.z : sight.direction.y;
        const float way = std::fabs(falling) > 1e-4f ? -height / falling : -1.0f;
        // Towards the sky, or so far that nobody would find it again: as far as what is looked at.
        const bool lands = way > 0.0f && (flat || way < std::max(distance_, 1.0f) * 20.0f);
        Vector3 point = lands ? sight.origin + sight.direction * way : onViewPlane(at, flat ? centre_ : pivot_);
        if (lands) { (flat ? point.z : point.y) = 0.0f; }
        const auto tidy = [this](float value) { return (snapping && moveStep > 0.0f ? std::round(value / moveStep) * moveStep : std::round(value * 100.0f) / 100.0f) + 0.0f; };
        const Vector3 placed = toRender(*world_, Vector3{tidy(point.x), tidy(point.y), tidy(point.z)});
        return {placed.x + 0.0f, placed.y + 0.0f, placed.z + 0.0f};
    }
}
