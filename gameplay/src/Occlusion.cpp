// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Occlusion.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace CNA::Gameplay
{
    namespace
    {
        constexpr float kNearest = 0.05f;  ///< In front of the eye by so much, or it cannot be divided by its distance.
        constexpr int kTilesWide = Occlusion::kWide / Occlusion::kTile, kTilesHigh = Occlusion::kHigh / Occlusion::kTile;

        /** @brief What is left of a polygon where @p inside is not negative. */
        template <class P, class Inside, class Between>
        int cut(const std::array<P, 8>& from, int count, std::array<P, 8>& to, const Inside& inside, const Between& between)
        {
            int left = 0;
            for (int i = 0; i < count; ++i)
            {
                const P &here = from[static_cast<std::size_t>(i)], &next = from[static_cast<std::size_t>((i + 1) % count)];
                const float a = inside(here), b = inside(next);
                if (a >= 0.0f) { to[static_cast<std::size_t>(left++)] = here; }
                if ((a >= 0.0f) != (b >= 0.0f)) { to[static_cast<std::size_t>(left++)] = between(here, next, a / (a - b)); }
            }
            return left;
        }
    }

    void Occlusion::begin(const Matrix& viewProjection, const Vector3& eye, std::optional<float> floor)
    {
        matrix_ = viewProjection;
        eye_ = eye;
        floor_ = floor;
        walls_ = 0;
        near_.assign(static_cast<std::size_t>(kWide) * kHigh, 0.0f);
        weakest_.assign(static_cast<std::size_t>(kTilesWide) * kTilesHigh, 0.0f);
    }

    void Occlusion::add(const Vector3& a, const Vector3& b, const Vector3& c, const Vector3& normal)
    {
        if (dot(eye_ - a, normal) <= 0.0f) { return; }
        std::array<Vector3, 8> solid{a, b, c}, above;
        int count = 3;
        if (floor_)
        {
            count = cut(solid, count, above, [this](const Vector3& p) { return p.y - *floor_; }, [](const Vector3& p, const Vector3& q, float t) { return p + (q - p) * t; });
            solid = above;
        }
        if (count < 3) { return; }
        std::array<Point, 8> seen{}, front{};
        bool left = true, right = true, below = true, over = true;
        for (int i = 0; i < count; ++i)
        {
            const Vector3& p = solid[static_cast<std::size_t>(i)];
            const Point q{p.x * matrix_.m11 + p.y * matrix_.m21 + p.z * matrix_.m31 + matrix_.m41, p.x * matrix_.m12 + p.y * matrix_.m22 + p.z * matrix_.m32 + matrix_.m42,
                          p.x * matrix_.m14 + p.y * matrix_.m24 + p.z * matrix_.m34 + matrix_.m44};
            seen[static_cast<std::size_t>(i)] = q;
            left = left && q.x < -q.w;
            right = right && q.x > q.w;
            below = below && q.y < -q.w;
            over = over && q.y > q.w;
        }
        if (left || right || below || over) { return; }
        count = cut(seen, count, front, [](const Point& p) { return p.w - kNearest; }, [](const Point& p, const Point& q, float t) { return Point{p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.w + (q.w - p.w) * t}; });
        if (count < 3) { return; }

        // On the picture one over the distance changes evenly, as the distance itself does not.
        struct Corner { float x, y, z; };
        std::array<Corner, 8> at{};
        float top = 1e9f, bottom = -1e9f;
        for (int i = 0; i < count; ++i)
        {
            const Point& p = front[static_cast<std::size_t>(i)];
            const float z = 1.0f / p.w;
            at[static_cast<std::size_t>(i)] = {(p.x * z * 0.5f + 0.5f) * kWide, (0.5f - p.y * z * 0.5f) * kHigh, z};
            top = std::min(top, at[static_cast<std::size_t>(i)].y);
            bottom = std::max(bottom, at[static_cast<std::size_t>(i)].y);
        }
        // The plane z = z0 + dx x + dy y, from the widest of the triangles that the corners make with the first.
        float widest = 0.0f, dx = 0.0f, dy = 0.0f;
        for (int i = 1; i + 1 < count; ++i)
        {
            const Corner &p = at[0], &q = at[static_cast<std::size_t>(i)], &r = at[static_cast<std::size_t>(i + 1)];
            const float area = (q.x - p.x) * (r.y - p.y) - (r.x - p.x) * (q.y - p.y);
            if (std::fabs(area) <= widest) { continue; }
            widest = std::fabs(area);
            dx = ((q.z - p.z) * (r.y - p.y) - (r.z - p.z) * (q.y - p.y)) / area;
            dy = ((r.z - p.z) * (q.x - p.x) - (q.z - p.z) * (r.x - p.x)) / area;
        }
        if (widest < 0.5f) { return; }
        float furthest = at[0].z, closest = at[0].z;
        for (int i = 1; i < count; ++i) { furthest = std::min(furthest, at[static_cast<std::size_t>(i)].z); closest = std::max(closest, at[static_cast<std::size_t>(i)].z); }

        ++walls_;
        const int first = std::max(0, static_cast<int>(std::ceil(std::max(top, -1.0f) - 0.5f))), last = std::min(kHigh - 1, static_cast<int>(std::floor(std::min(bottom, static_cast<float>(kHigh) + 1.0f) - 0.5f)));
        for (int row = first; row <= last; ++row)
        {
            const float y = static_cast<float>(row) + 0.5f;
            float from = 1e9f, to = -1e9f;
            for (int i = 0; i < count; ++i)
            {
                const Corner &p = at[static_cast<std::size_t>(i)], &q = at[static_cast<std::size_t>((i + 1) % count)];
                if ((p.y <= y) == (q.y <= y)) { continue; }
                const float x = p.x + (q.x - p.x) * (y - p.y) / (q.y - p.y);
                from = std::min(from, x);
                to = std::max(to, x);
            }
            const int begin = std::max(0, static_cast<int>(std::ceil(std::max(from, -1.0f) - 0.5f))), end = std::min(kWide, static_cast<int>(std::floor(std::min(to, static_cast<float>(kWide) + 1.0f) - 0.5f)) + 1);
            float* line = near_.data() + static_cast<std::size_t>(row) * kWide;
            const float start = at[0].z + (y - at[0].y) * dy + (0.5f - at[0].x) * dx;
            for (int x = begin; x < end; ++x)
            {
                const float z = std::clamp(start + static_cast<float>(x) * dx, furthest, closest);
                line[x] = std::max(line[x], z);
            }
        }
    }

    void Occlusion::finish()
    {
        for (int row = 0; row < kTilesHigh; ++row)
        {
            for (int column = 0; column < kTilesWide; ++column)
            {
                float least = 1e9f;
                for (int y = 0; y < kTile; ++y)
                {
                    const float* line = near_.data() + static_cast<std::size_t>(row * kTile + y) * kWide + column * kTile;
                    for (int x = 0; x < kTile; ++x) { least = std::min(least, line[x]); }
                }
                weakest_[static_cast<std::size_t>(row * kTilesWide + column)] = least;
            }
        }
    }

    bool Occlusion::hides(const Vector3& low, const Vector3& high) const { return !weakest_.empty() && hidesInPieces(low, high, 6); }

    bool Occlusion::hidesInPieces(const Vector3& low, const Vector3& high, int deeper) const
    {
        if (hidesAsOne(low, high)) { return true; }
        // A river is as near as its nearest bank and as wide as the picture, or even passes beside the eye. Piece by piece it may be hidden all the same.
        constexpr float kSmall = 16.0f;
        const Vector3 size = high - low;
        const float longest = std::max({size.x, size.y, size.z});
        if (deeper == 0 || longest < kSmall) { return false; }
        Vector3 until = high, from = low;
        if (size.x == longest) { until.x = from.x = (low.x + high.x) * 0.5f; }
        else if (size.y == longest) { until.y = from.y = (low.y + high.y) * 0.5f; }
        else { until.z = from.z = (low.z + high.z) * 0.5f; }
        return hidesInPieces(low, until, deeper - 1) && hidesInPieces(from, high, deeper - 1);
    }

    bool Occlusion::hidesAsOne(const Vector3& low, const Vector3& high) const
    {
        float left = 1e9f, right = -1e9f, top = 1e9f, bottom = -1e9f, closest = 0.0f;
        int behind = 0;
        bool allLeft = true, allRight = true, allBelow = true, allOver = true;  // Of one side of the picture, wherever they are: also beside the eye.
        for (int i = 0; i < 8; ++i)
        {
            const Vector3 p{(i & 1) != 0 ? high.x : low.x, (i & 2) != 0 ? high.y : low.y, (i & 4) != 0 ? high.z : low.z};
            const float w = p.x * matrix_.m14 + p.y * matrix_.m24 + p.z * matrix_.m34 + matrix_.m44;
            const float aside = p.x * matrix_.m11 + p.y * matrix_.m21 + p.z * matrix_.m31 + matrix_.m41, up = p.x * matrix_.m12 + p.y * matrix_.m22 + p.z * matrix_.m32 + matrix_.m42;
            allLeft = allLeft && aside < -w;
            allRight = allRight && aside > w;
            allBelow = allBelow && up < -w;
            allOver = allOver && up > w;
            if (w < kNearest) { ++behind; continue; }
            const float z = 1.0f / w, x = aside * z, y = up * z;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, -y);
            bottom = std::max(bottom, -y);
            closest = std::max(closest, z);
        }
        if (behind == 8 || allLeft || allRight || allBelow || allOver) { return true; }
        if (behind > 0) { return false; }  // Beside the eye, or round it.
        // A point more on every side: a wall was asked for the middle of a point only, and what looks out from behind it by less than one shall count as seen.
        const auto column = [](float x) { return static_cast<int>(std::floor((std::clamp(x, -1.0f, 1.0f) * 0.5f + 0.5f) * kWide)); };
        const auto row = [](float y) { return static_cast<int>(std::floor((std::clamp(y, -1.0f, 1.0f) * 0.5f + 0.5f) * kHigh)); };
        const int x0 = std::max(column(left) - 1, 0), x1 = std::min(column(right) + 1, kWide - 1), y0 = std::max(row(top) - 1, 0), y1 = std::min(row(bottom) + 1, kHigh - 1);
        for (int ty = y0 / kTile; ty <= y1 / kTile; ++ty)
        {
            for (int tx = x0 / kTile; tx <= x1 / kTile; ++tx)
            {
                if (weakest_[static_cast<std::size_t>(ty * kTilesWide + tx)] > closest) { continue; }
                for (int y = std::max(y0, ty * kTile); y <= std::min(y1, ty * kTile + kTile - 1); ++y)
                {
                    const float* line = near_.data() + static_cast<std::size_t>(y) * kWide;
                    for (int x = std::max(x0, tx * kTile); x <= std::min(x1, tx * kTile + kTile - 1); ++x)
                    {
                        if (line[x] <= closest) { return false; }
                    }
                }
            }
        }
        return true;
    }
}
