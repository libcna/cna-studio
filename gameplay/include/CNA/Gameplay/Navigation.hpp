// SPDX-License-Identifier: MS-PL
#pragma once

/** @file Navigation.hpp @brief The way from here to there, round what stands between. */

#include "CNA/Gameplay/Collision.hpp"

#include <cstdint>

namespace CNA::Gameplay
{
    /** @brief Who walks, in the units of the scene. As it is, a figure of a man's size in metres. */
    struct NavigationWalker
    {
        float radius = 0.35f;
        float height = 1.75f;
        float stepHeight = 0.4f;
        float steepest = 45.0f;  ///< Degrees. This, the height and the step count for nothing in a flat scene.
    };

    /**
     * @brief A map of where somebody can walk, made of squares, as the scene stood when it was made.
     *
     * In a +Y up scene it lies on the ground, which is the highest collider under each square: a room is mapped with
     * an area that ends below its ceiling, and what lies under a bridge is not found. In a scene whose Y points down
     * it lies in the picture, for a game seen from above. What moves, a `RigidBody` or a `Character`, is not on it.
     *
     * Make it once and keep it: in the first `onUpdate`, as colliders are there after the first fixed step, and
     * again when a door has opened. A square costs a ray and two questions.
     */
    class NavigationMap
    {
    public:
        NavigationMap() = default;
        /**
         * @param center Of the area that is mapped.
         * @param size Of the area; its height says how far up and down the ground is looked for.
         * @param cell The side of a square. About the walker's radius; twice that is four times as fast.
         */
        NavigationMap(World& world, const Vector3& center, const Vector3& size, float cell, const NavigationWalker& walker = {}, const QueryFilter& filter = {});

        /**
         * @brief The corners on the way from @p from to @p to, the last of them the end. Without @p from itself.
         *
         * Who stands beside the map, or in something, begins at the nearest free square; an end that cannot be stood
         * on is replaced the same way. Empty when there is no way.
         */
        [[nodiscard]] std::vector<Vector3> path(const Vector3& from, const Vector3& to) const;
        /** @brief Whether somebody can stand there. */
        [[nodiscard]] bool isFree(const Vector3& at) const;
        [[nodiscard]] bool isEmpty() const { return free_.empty(); }

    private:
        [[nodiscard]] int cellAt(const Vector3& at) const;  ///< -1 outside.
        [[nodiscard]] int nearestFree(const Vector3& at) const;
        [[nodiscard]] Vector3 middle(int cell) const;
        [[nodiscard]] bool passes(int from, int to) const;
        [[nodiscard]] bool sees(int from, int to) const;
        bool yUp_ = true;
        Vector3 corner_;
        float cell_ = 1.0f;
        float step_ = 0.4f;
        int columns_ = 0, rows_ = 0;
        std::vector<std::uint8_t> free_;
        std::vector<float> ground_;
    };

    /** @brief Goes along a path: a behaviour asks each frame which way, and tells its `Character` or moves itself. */
    class PathWalk
    {
    public:
        void begin(std::vector<Vector3> path) { path_ = std::move(path); next_ = 0; }
        void stop() { path_.clear(); next_ = 0; }
        [[nodiscard]] bool isWalking() const { return next_ < path_.size(); }
        /**
         * @brief Of length 1, along the ground or in the picture; zero when it has arrived.
         * @param near How close to a corner is close enough. More than one step of a frame.
         */
        [[nodiscard]] Vector3 direction(const Entity& walker, float near = 0.2f);

    private:
        std::vector<Vector3> path_;
        std::size_t next_ = 0;
    };
}
