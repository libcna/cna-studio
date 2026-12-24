// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Navigation.hpp"

#include "CNA/Gameplay/Components.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <queue>

namespace CNA::Gameplay
{
    namespace
    {
        constexpr int kLargest = 4'000'000;  ///< Squares. More is a wrong unit, not a large scene.
        constexpr std::array<std::array<int, 2>, 8> kAround{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}}};

        bool moves(const Entity& entity) { return entity.get<RigidBody>() != nullptr || entity.get<Character>() != nullptr; }

        /** @brief What @p ray meets first that stays where it is. */
        std::optional<RayHit> groundBelow(World& world, Vector3 from, float reach, const QueryFilter& filter)
        {
            for (int tries = 0; tries < 8 && reach > 0.0f; ++tries)
            {
                std::optional<RayHit> hit = raycast(world, from, {0.0f, -1.0f, 0.0f}, reach, filter);
                if (!hit || !moves(*hit->entity)) { return hit; }
                const float past = hit->distance + 0.05f;
                from.y -= past;
                reach -= past;
            }
            return std::nullopt;
        }
        bool isBlocked(World& world, const Vector3& at, float radius, const QueryFilter& filter)
        {
            return std::ranges::any_of(overlapSphere(world, at, radius, filter), [](const Entity* entity) { return !moves(*entity); });
        }
    }

    NavigationMap::NavigationMap(World& world, const Vector3& center, const Vector3& size, float cell, const NavigationWalker& walker, const QueryFilter& filter)
        : yUp_(world.isYUp()), cell_(cell)
    {
        const float wide = std::fabs(size.x), deep = std::fabs(yUp_ ? size.z : size.y), high = std::fabs(size.y);
        if (!(cell > 0.0f) || !(wide / cell * (deep / cell) < static_cast<float>(kLargest))) { return; }
        columns_ = static_cast<int>(std::ceil(wide / cell));
        rows_ = static_cast<int>(std::ceil(deep / cell));
        corner_ = yUp_ ? Vector3{center.x - wide * 0.5f, center.y, center.z - deep * 0.5f} : Vector3{center.x - wide * 0.5f, center.y - deep * 0.5f, center.z};
        // A slope rises from square to square by more than a stair where the squares are large.
        step_ = std::max(walker.stepHeight, cell * std::tan(degreesToRadians(std::clamp(walker.steepest, 0.0f, 80.0f))));
        free_.assign(static_cast<std::size_t>(columns_) * static_cast<std::size_t>(rows_), 0);
        ground_.assign(free_.size(), center.y);
        const float level = std::cos(degreesToRadians(walker.steepest));
        for (std::size_t i = 0; i < free_.size(); ++i)
        {
            Vector3 at = middle(static_cast<int>(i));
            if (!yUp_) { free_[i] = isBlocked(world, at, walker.radius, filter) ? 0 : 1; continue; }
            at.y = center.y + high * 0.5f;
            const std::optional<RayHit> hit = groundBelow(world, at, high, filter);
            if (!hit || hit->normal.y < level) { continue; }
            ground_[i] = hit->point.y;
            // From above what it steps over to its head.
            const float low = hit->point.y + walker.stepHeight + walker.radius, top = std::max(low, hit->point.y + walker.height - walker.radius);
            free_[i] = !isBlocked(world, {at.x, low, at.z}, walker.radius, filter) && !isBlocked(world, {at.x, top, at.z}, walker.radius, filter) ? 1 : 0;
        }
    }

    int NavigationMap::cellAt(const Vector3& at) const
    {
        const float across = (at.x - corner_.x) / cell_, along = ((yUp_ ? at.z : at.y) - (yUp_ ? corner_.z : corner_.y)) / cell_;
        if (free_.empty() || !(across >= 0.0f) || !(along >= 0.0f) || across >= static_cast<float>(columns_) || along >= static_cast<float>(rows_)) { return -1; }
        return static_cast<int>(along) * columns_ + static_cast<int>(across);
    }

    Vector3 NavigationMap::middle(int cell) const
    {
        const float across = (static_cast<float>(cell % columns_) + 0.5f) * cell_, along = (static_cast<float>(cell / columns_) + 0.5f) * cell_;
        return yUp_ ? Vector3{corner_.x + across, ground_[static_cast<std::size_t>(cell)], corner_.z + along} : Vector3{corner_.x + across, corner_.y + along, corner_.z};
    }

    bool NavigationMap::isFree(const Vector3& at) const
    {
        const int cell = cellAt(at);
        return cell >= 0 && free_[static_cast<std::size_t>(cell)] != 0;
    }

    int NavigationMap::nearestFree(const Vector3& at) const
    {
        if (free_.empty()) { return -1; }
        if (const int here = cellAt(at); here >= 0 && free_[static_cast<std::size_t>(here)] != 0) { return here; }
        int best = -1;
        float distance = 0.0f;
        for (std::size_t i = 0; i < free_.size(); ++i)
        {
            if (free_[i] == 0) { continue; }
            const Vector3 way = middle(static_cast<int>(i)) - at;
            const float away = way.x * way.x + (yUp_ ? way.z * way.z : way.y * way.y);
            if (best < 0 || away < distance) { best = static_cast<int>(i); distance = away; }
        }
        return best;
    }

    bool NavigationMap::passes(int from, int to) const
    {
        const auto open = [this, from](int cell) {
            const auto i = static_cast<std::size_t>(cell);
            return free_[i] != 0 && std::fabs(ground_[i] - ground_[static_cast<std::size_t>(from)]) <= step_;
        };
        if (!open(to)) { return false; }
        // Slantwise only where both squares beside it are open too: nobody cuts a corner of a wall.
        const int column = to % columns_ - from % columns_, row = to / columns_ - from / columns_;
        return column == 0 || row == 0 || (open(from + column) && open(from + row * columns_));
    }

    bool NavigationMap::sees(int from, int to) const
    {
        // From square to square along the line; each next one is a neighbour.
        const int columns = to % columns_ - from % columns_, rows = to / columns_ - from / columns_, count = std::max(std::abs(columns), std::abs(rows));
        int before = from;
        for (int i = 1; i <= count; ++i)
        {
            const float part = static_cast<float>(i) / static_cast<float>(count);
            const int column = from % columns_ + static_cast<int>(std::lround(static_cast<float>(columns) * part)), row = from / columns_ + static_cast<int>(std::lround(static_cast<float>(rows) * part));
            const int here = row * columns_ + column;
            if (!passes(before, here)) { return false; }
            before = here;
        }
        return true;
    }

    std::vector<Vector3> NavigationMap::path(const Vector3& from, const Vector3& to) const
    {
        const int start = nearestFree(from), goal = nearestFree(to);
        if (start < 0 || goal < 0) { return {}; }
        const auto guess = [this, goal](int cell) {
            const float columns = static_cast<float>(std::abs(cell % columns_ - goal % columns_)), rows = static_cast<float>(std::abs(cell / columns_ - goal / columns_));
            return std::max(columns, rows) + 0.41421356f * std::min(columns, rows);
        };
        struct Open { float whole; int cell; bool operator<(const Open& other) const { return whole != other.whole ? whole > other.whole : cell > other.cell; } };
        std::vector<float> cost(free_.size(), -1.0f);
        std::vector<int> before(free_.size(), -1);
        std::vector<std::uint8_t> done(free_.size(), 0);
        std::priority_queue<Open> open;
        cost[static_cast<std::size_t>(start)] = 0.0f;
        open.push({guess(start), start});
        while (!open.empty() && done[static_cast<std::size_t>(goal)] == 0)
        {
            const int here = open.top().cell;
            open.pop();
            if (std::exchange(done[static_cast<std::size_t>(here)], 1) != 0) { continue; }
            for (const auto& [column, row] : kAround)
            {
                if (here % columns_ + column < 0 || here % columns_ + column >= columns_ || here / columns_ + row < 0 || here / columns_ + row >= rows_) { continue; }
                const int there = here + row * columns_ + column;
                const auto i = static_cast<std::size_t>(there);
                const float whole = cost[static_cast<std::size_t>(here)] + (column != 0 && row != 0 ? 1.41421356f : 1.0f);
                if (done[i] != 0 || (cost[i] >= 0.0f && cost[i] <= whole) || !passes(here, there)) { continue; }
                cost[i] = whole;
                before[i] = here;
                open.push({whole + guess(there), there});
            }
        }
        if (done[static_cast<std::size_t>(goal)] == 0) { return {}; }

        std::vector<int> cells;
        for (int cell = goal; cell >= 0; cell = before[static_cast<std::size_t>(cell)]) { cells.push_back(cell); }
        std::ranges::reverse(cells);
        // Straight to the last square that can be seen.
        std::vector<Vector3> corners;
        for (std::size_t here = 0; here + 1 < cells.size();)
        {
            std::size_t next = here + 1;
            while (next + 1 < cells.size() && sees(cells[here], cells[next + 1])) { ++next; }
            corners.push_back(middle(cells[next]));
            here = next;
        }
        const bool stands = cellAt(to) == goal;
        if (corners.empty()) { corners.push_back(stands ? to : middle(goal)); }
        else if (stands) { corners.back() = to; }
        return corners;
    }

    Vector3 PathWalk::direction(const Entity& walker, float near)
    {
        const Vector3 at = walker.transform().worldPosition();
        const bool yUp = walker.world().isYUp();
        while (isWalking())
        {
            Vector3 way = path_[next_] - at;
            (yUp ? way.y : way.z) = 0.0f;
            if (length(way) > near) { return normalize(way); }
            ++next_;
        }
        return {};
    }
}
