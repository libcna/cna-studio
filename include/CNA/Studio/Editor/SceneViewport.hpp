// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file SceneViewport.hpp
 * @brief The scene as the editor sees it: cameras of the editor's own, picking, gizmos and guide lines.
 *
 * The scene is instantiated with the runtime's own code into a preview world, in which nothing
 * runs, and is drawn by the runtime's renderer. What this class adds to it is never part of a
 * scene: the lines are given to the caller, who draws them over the picture. Positions here are in
 * render space, +Y up, whichever way the scene's axis points (docs/COORDINATES.md).
 *
 * It draws nothing itself and needs no graphics device.
 */

#include <set>

#include "CNA/Gameplay/SceneView.hpp"
#include "CNA/Studio/Editor/EditorSession.hpp"
#include "CNA/Studio/Scene/Tilemap.hpp"

namespace CNA::Studio::Editor
{
    enum class ViewMode { TwoD, ThreeD, Game };
    enum class Tool { Select, Move, Rotate, Scale, Tiles };
    enum class PointerButton { Left, Middle, Right };

    struct GuideLine
    {
        StudioVector3 from;
        StudioVector3 to;
        StudioColor color;
        bool inFront = false;  ///< Seen through what stands before it.
        friend bool operator==(const GuideLine&, const GuideLine&) = default;
    };

    /** @brief Where the 3D view looks from. */
    enum class StandardView { Front, Back, Left, Right, Top, Bottom };

    struct Modifiers
    {
        bool shift = false;
        bool control = false;
        bool alt = false;
    };

    class SceneViewport
    {
    public:
        explicit SceneViewport(EditorSession& session);

        /** @brief Where models and textures come from; without them neither is picked. */
        void setAssets(MeshProvider meshes, Gameplay::TextureSizeProvider textures, Gameplay::TextLayoutProvider texts = {});
        void setSize(StudioVector2 pixels) { size_ = pixels; }
        [[nodiscard]] StudioVector2 size() const { return size_; }
        void setMode(ViewMode mode);
        [[nodiscard]] ViewMode mode() const { return mode_; }
        void setTool(Tool tool);
        [[nodiscard]] Tool tool() const { return tool_; }
        /** @brief The edges of the triangles: not, over the picture, or instead of it. */
        enum class Edges { None, Over, Only };
        Edges edges = Edges::None;
        bool showNormals = false;
        /** @brief A box round every mesh, not only round the selected ones. */
        bool showBoxes = false;
        /** @brief The colliders of all entities, not only of the selected ones. */
        bool showColliders = false;
        /** @brief The gizmo of several entities is in their middle, not at the one selected last. */
        bool gizmoInMiddle = false;
        /** @brief Moving and turning go along the entity's own axes, not the world's. Scaling always does. */
        bool ownAxes = false;
        bool showGrid = true;
        /** @brief Steps for moving in units, turning in degrees and scaling; holding Ctrl swaps on and off. */
        bool snapping = false;
        float moveStep = 0.5f;
        float turnStep = 15.0f;
        float scaleStep = 0.1f;
        /**
         * @brief What Tool::Tiles paints with, counted through the sheet row by row.
         *
         * The tool works on the selected entity's tilemap in the 2D view: dragging paints, with Ctrl it
         * erases, with Shift it fills a rectangle; Alt takes the tile under the pointer.
         */
        std::int64_t tile = 0;
        /** @brief Whether there is a tilemap to paint on. */
        [[nodiscard]] bool canPaint() const;

        /** @brief Takes over changes of the scene. Before anything of a frame is asked for. */
        void refresh();
        /** @brief Shows sprite animations as they play, from their first frame after every change. The scene is not changed by it. */
        void setAnimated(bool animated) { animated_ = animated; seenRevision_ = 0; }
        [[nodiscard]] bool isAnimated() const { return animated_; }
        /** @brief Lets the animations go on. Once per frame. @return Whether anything did. */
        bool animate(float seconds);
        [[nodiscard]] const Gameplay::World& world() const { return *world_; }
        [[nodiscard]] Gameplay::ViewCamera camera() const;
        /** @brief Grid, selection, icons of what has no picture, and the gizmo. Nothing in Game mode. */
        [[nodiscard]] std::vector<GuideLine> guides() const;

        /** @brief How large an entity's meshes and pictures are together, from corner to corner, before its own transform. */
        [[nodiscard]] std::optional<std::pair<StudioVector3, StudioVector3>> extentOf(const Uuid& entity) const;

        void press(PointerButton button, StudioVector2 at, Modifiers modifiers);
        void drag(StudioVector2 at, Modifiers modifiers);
        void release(PointerButton button, StudioVector2 at, Modifiers modifiers);
        void hover(StudioVector2 at);
        void wheel(StudioVector2 at, float notches);
        /** @brief Takes back what is being dragged. @return False when nothing is. */
        bool cancelDrag();
        [[nodiscard]] bool isDragging() const { return action_ != Action::None; }
        /** @brief Flies while the right button is held. @param keys Of W, A, S, D, Q, E. */
        void fly(float seconds, const std::set<char>& keys, bool fast);

        /** @brief The nearest entity under @p at, or an invalid identifier. */
        [[nodiscard]] Uuid pick(StudioVector2 at) const;
        /** @brief Shows the selection, or everything when nothing is selected. */
        void focus();
        /** @brief Looks at the same place from one side; of a scene, whose front is where +Z points. */
        void lookFrom(StandardView side);
        /** @brief Whether the 3D view shows things as large far away as near by. */
        void setParallel(bool parallel) { parallel_ = parallel; }
        [[nodiscard]] bool isParallel() const { return parallel_; }
        /** @brief A place for a new entity, in the scene's own coordinates: what the view is centred on. */
        [[nodiscard]] StudioVector3 placeForNew() const;
        /** @brief The place under the pointer for something dropped there: on the ground, or on the plane of a 2D scene. */
        [[nodiscard]] StudioVector3 placeAt(StudioVector2 at) const;

    private:
        enum class Action { None, Click, Look, Orbit, Pan, Dolly, Gizmo, Paint, Fill, Window };
        /** @brief What a button moves the camera by, in the way the user is used to; None when it does not. */
        [[nodiscard]] Action navigationOf(PointerButton button, Modifiers modifiers) const;
        enum class Handle { None, X, Y, Z, Free };

        struct Start
        {
            Uuid entity;
            Gameplay::Vector3 position;     ///< Of the entity in render space.
            Gameplay::Quaternion rotation;  ///< The same.
            StudioVector3 localScale;
            WorldTransform parent;          ///< In the scene's own space.
            bool hasParent = false;
        };

        struct Box { Gameplay::Vector3 low, high; bool empty = true; void add(Gameplay::Vector3 p); };

        [[nodiscard]] Gameplay::Vector3 forward() const;
        [[nodiscard]] Gameplay::Ray ray(StudioVector2 at) const;
        [[nodiscard]] float unitsPerPixel(Gameplay::Vector3 at) const;
        [[nodiscard]] std::optional<Gameplay::Vector3> gizmoOrigin() const;
        [[nodiscard]] Gameplay::Vector3 axisOf(Handle handle) const;
        [[nodiscard]] std::vector<Handle> handles() const;
        [[nodiscard]] std::vector<GuideLine> handleLines(Handle handle) const;
        [[nodiscard]] Handle handleAt(StudioVector2 at) const;
        void beginGizmo(Handle handle, StudioVector2 at);
        void dragGizmo(StudioVector2 at, bool snap);
        /** @brief A corner in pixels of the view and a size, of what the selected entity shows on the window. */
        struct Frame { StudioVector2 low, high; };
        [[nodiscard]] std::optional<Frame> frameOnWindow(const Gameplay::Entity& entity) const;
        /** @brief Begins to move or, at an edge of an interface element, to resize what is selected on the window. */
        bool beginWindowDrag(StudioVector2 at);
        void dragOnWindow(StudioVector2 at, bool snap);
        /** @brief How far along the dragged axis, from its origin, the pointer is. */
        [[nodiscard]] float alongAxis(StudioVector2 at) const;
        [[nodiscard]] float angleAt(StudioVector2 at) const;
        [[nodiscard]] Gameplay::Vector3 onViewPlane(StudioVector2 at, Gameplay::Vector3 through) const;
        [[nodiscard]] Box boundsOf(const Gameplay::Entity& entity) const;
        void addOutline(const Gameplay::Entity& entity, std::vector<GuideLine>& lines) const;
        void addColliders(const Gameplay::Entity& entity, std::vector<GuideLine>& lines) const;
        void addIcon(const Gameplay::Entity& entity, bool selected, std::vector<GuideLine>& lines) const;
        void addGrid(std::vector<GuideLine>& lines) const;
        void pan(StudioVector2 by);
        void zoom(StudioVector2 at, float notches);
        /** @brief The cell of the selected tilemap under @p at, also outside its edges. */
        [[nodiscard]] std::optional<TileCoordinate> cellAt(StudioVector2 at) const;
        [[nodiscard]] std::optional<TilemapGrid> tilemap() const;
        /** @brief Paints from the cell painted last to this one, so that a fast stroke has no gaps. */
        void paintTo(TileCoordinate cell);
        void addTileGuides(std::vector<GuideLine>& lines) const;
        void addEdges(std::vector<GuideLine>& lines) const;

        EditorSession& session_;
        std::shared_ptr<const Gameplay::ComponentTypes> types_;
        std::unique_ptr<Gameplay::World> world_;
        std::function<std::shared_ptr<const SceneDocument>(const std::string&)> scenes_;  ///< Of the project, for what a scene includes.
        bool animated_ = false;
        std::uint64_t seenRevision_ = 0;
        std::uint64_t seenScene_ = 0;
        MeshProvider meshes_;
        Gameplay::TextureSizeProvider textures_;
        Gameplay::TextLayoutProvider texts_;

        ViewMode mode_ = ViewMode::ThreeD;
        Tool tool_ = Tool::Move;
        StudioVector2 size_{1.0f, 1.0f};

        Gameplay::Vector3 pivot_;
        float distance_ = 12.0f;
        float yaw_ = 0.6f;
        float pitch_ = -0.45f;
        bool parallel_ = false;
        /** @brief How much the parallel 3D view shows from top to bottom: at the pivot, as much as the other one. */
        [[nodiscard]] float parallelHeight() const;
        Gameplay::Vector3 centre_;     ///< Of the 2D view.
        float height_ = 720.0f;        ///< Units the 2D view shows from top to bottom.

        Action action_ = Action::None;
        PointerButton button_ = PointerButton::Left;
        StudioVector2 pressedAt_, last_;
        Handle handle_ = Handle::None;
        Handle hovered_ = Handle::None;
        std::vector<Start> starts_;
        Gameplay::Vector3 dragOrigin_, dragAxis_, dragFrom_;
        float dragStart_ = 0.0f;
        bool edited_ = false;
        int dragCount_ = 0;
        StudioVector2 edge_;           ///< Which edge of the element is dragged, -1 or 1 each way; 0 when it is moved.
        StudioVector3 windowStart_;    ///< Its position,
        StudioVector2 windowSize_;     ///< and its size, when the drag began.
        std::uint64_t stroke_ = 0;
        std::int64_t strokeTile_ = 0;
        TileCoordinate lastCell_;
        StudioVector2 pointer_;
    };
}
