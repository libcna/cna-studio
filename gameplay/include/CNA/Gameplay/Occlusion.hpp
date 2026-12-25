// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Math.hpp"

#include <optional>
#include <vector>

namespace CNA::Gameplay
{
    /**
     * @brief Finds what stands wholly behind walls, so that it need not be drawn.
     *
     * A small picture of how far the walls are, drawn by the processor. In a town most of what lies before the camera
     * is behind the first row of houses, and to send it to the graphics card costs as much as if it were seen.
     *
     * Of what is hidden it may miss some. What it calls hidden is hidden, but for one case: a gap between two walls
     * that is narrower than a point of the small picture, a five hundredth of the view, may not be seen through.
     */
    class Occlusion
    {
    public:
        static constexpr int kWide = 512, kHigh = 288, kTile = 8;

        /**
         * @brief Begins a picture without walls.
         * @param viewProjection Of a camera with a perspective.
         * @param eye Where that camera is.
         * @param floor Whatever of a wall is lower than this does not count: for the picture in water, whose camera is below it.
         */
        void begin(const Matrix& viewProjection, const Vector3& eye, std::optional<float> floor = std::nullopt);
        /** @brief Adds a triangle one cannot see through. @param normal The side it is seen from: from the other it hides nothing, so that a camera in a wall is not blind. */
        void add(const Vector3& a, const Vector3& b, const Vector3& c, const Vector3& normal);
        /** @brief To be called when all walls are in, before the first question. */
        void finish();

        /** @brief Whether nothing of what this box holds can be in the picture: it is behind walls, or beside the picture. */
        [[nodiscard]] bool hides(const Vector3& low, const Vector3& high) const;
        [[nodiscard]] bool isEmpty() const { return walls_ == 0; }

    private:
        [[nodiscard]] bool hidesAsOne(const Vector3& low, const Vector3& high) const;
        [[nodiscard]] bool hidesInPieces(const Vector3& low, const Vector3& high, int deeper) const;
        struct Point { float x, y, w; };  ///< In the camera's space before the division: both between -w and w in the picture.
        Matrix matrix_;
        Vector3 eye_;
        std::optional<float> floor_;
        int walls_ = 0;
        std::vector<float> near_;    ///< One over the distance of the nearest wall at each point, 0 where there is none.
        std::vector<float> weakest_; ///< The least of each tile.
    };
}
