// SPDX-License-Identifier: MS-PL
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace CNA::Gameplay
{
    /**
     * @brief The surface of water: a square of it that joins to itself on every side, at any moment.
     *
     * Two dozen waves of different lengths run over it, most of them with the wind, and each as fast as
     * waves of its length are on deep water: long ones overtake short ones, and no moment comes again
     * soon. Nothing rises. What is known of each place is which way it leans, and that is what light
     * and mirror images take from it.
     */
    class Waves
    {
    public:
        static constexpr int kSide = 128;          ///< Points across the square.
        static constexpr float kMetres = 12.0f;    ///< How wide it is.

        Waves();
        /** @brief Lets the water be as it is @p seconds after the beginning. */
        void moveTo(double seconds);
        /** @brief How much the water rises in one metre along X and along Z at a place, both in metres. */
        [[nodiscard]] std::array<float, 2> leaning(float x, float z) const;
        /** @brief A normal map of it as glTF has them, green up the picture, in RGBA; level 0 is `kSide` wide, and each next one half as wide. */
        [[nodiscard]] std::vector<std::uint8_t> picture(int level) const;

    private:
        struct Wave
        {
            float acrossX, acrossZ;                ///< How steep it is each way, at its steepest.
            double speed, phase;                   ///< Of its turning, in a second; and where it begins.
            std::array<float, kSide> cosineX, sineX, cosineZ, sineZ;
        };
        std::vector<Wave> waves_;
        std::vector<float> x_, z_;                 ///< Which way each point leans.
    };
}
