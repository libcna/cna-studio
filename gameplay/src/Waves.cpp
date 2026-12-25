// SPDX-License-Identifier: MS-PL
#include "CNA/Gameplay/Waves.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace CNA::Gameplay
{
    Waves::Waves() : x_(static_cast<std::size_t>(kSide) * kSide), z_(x_.size())
    {
        constexpr int kWaves = 24;
        constexpr double kTurn = 2.0 * std::numbers::pi;
        // The same water in every game: the numbers are taken from a row, not from chance.
        std::uint32_t row = 20260914u;
        const auto next = [&row] {
            row = row * 1664525u + 1013904223u;
            return static_cast<double>(row >> 8) / 16777216.0;
        };
        for (int i = 0; i < kWaves; ++i)
        {
            // From half the square down to what four points can still show, the lengths evenly spread by their ratio;
            // a whole number of waves fits into the square each way, or it would not join.
            const double count = 2.0 * std::pow(14.0, (i + next()) / kWaves), way = 0.5 + (next() - 0.5) * 2.4;
            const int nx = static_cast<int>(std::lround(count * std::cos(way))), nz = static_cast<int>(std::lround(count * std::sin(way)));
            if (nx == 0 && nz == 0) { continue; }
            const double kx = kTurn * nx / kMetres, kz = kTurn * nz / kMetres, k = std::hypot(kx, kz);
            // Long ones are high but not steep; the shortest are mere ripples.
            const double steep = 0.034 * std::pow(count / 6.0, count < 6.0 ? 0.5 : -0.35);
            Wave wave{};
            wave.acrossX = static_cast<float>(steep * kx / k);
            wave.acrossZ = static_cast<float>(steep * kz / k);
            wave.speed = -std::sqrt(9.81 * k);
            wave.phase = kTurn * next();
            for (std::size_t p = 0; p < static_cast<std::size_t>(kSide); ++p)
            {
                const double at = kTurn * static_cast<double>(p) / kSide;
                wave.cosineX[p] = static_cast<float>(std::cos(at * nx));
                wave.sineX[p] = static_cast<float>(std::sin(at * nx));
                wave.cosineZ[p] = static_cast<float>(std::cos(at * nz));
                wave.sineZ[p] = static_cast<float>(std::sin(at * nz));
            }
            waves_.push_back(wave);
        }
        moveTo(0.0);
    }

    void Waves::moveTo(double seconds)
    {
        std::ranges::fill(x_, 0.0f);
        std::ranges::fill(z_, 0.0f);
        for (const Wave& wave : waves_)
        {
            const double now = std::fmod(wave.phase + wave.speed * seconds, 2.0 * std::numbers::pi);
            const auto cosine = static_cast<float>(std::cos(now)), sine = static_cast<float>(std::sin(now));
            for (std::size_t j = 0; j < static_cast<std::size_t>(kSide); ++j)
            {
                // cos(a + b) from what is known of a and of b: no cosine is worked out for a point.
                const float c = cosine * wave.cosineZ[j] - sine * wave.sineZ[j], s = sine * wave.cosineZ[j] + cosine * wave.sineZ[j];
                float* const x = x_.data() + j * kSide;
                float* const z = z_.data() + j * kSide;
                for (std::size_t i = 0; i < static_cast<std::size_t>(kSide); ++i)
                {
                    const float here = c * wave.cosineX[i] - s * wave.sineX[i];
                    x[i] += wave.acrossX * here;
                    z[i] += wave.acrossZ * here;
                }
            }
        }
    }

    std::array<float, 2> Waves::leaning(float x, float z) const
    {
        const auto point = [](float at) {
            const float share = at / kMetres;
            return static_cast<std::size_t>(std::clamp(static_cast<int>((share - std::floor(share)) * kSide), 0, kSide - 1));
        };
        const std::size_t at = point(z) * kSide + point(x);
        return {x_[at], z_[at]};
    }

    std::vector<std::uint8_t> Waves::picture(int level) const
    {
        const int side = std::max(kSide >> level, 1), step = kSide / side;
        std::vector<std::uint8_t> made;
        made.reserve(static_cast<std::size_t>(side) * static_cast<std::size_t>(side) * 4);
        const auto byte = [](float value) { return static_cast<std::uint8_t>(std::clamp(value * 127.5f + 128.0f, 0.0f, 255.0f)); };
        for (int row = 0; row < side; ++row)
        {
            for (int column = 0; column < side; ++column)
            {
                // What is far away is as level as the middle of what it covers.
                float x = 0.0f, z = 0.0f;
                for (int j = row * step; j < (row + 1) * step; ++j)
                {
                    for (int i = column * step; i < (column + 1) * step; ++i)
                    {
                        const std::size_t at = static_cast<std::size_t>(j) * kSide + static_cast<std::size_t>(i);
                        x += x_[at];
                        z += z_[at];
                    }
                }
                const float share = 1.0f / static_cast<float>(step * step);
                x *= share;
                z *= share;
                const float up = 1.0f / std::sqrt(x * x + z * z + 1.0f);
                for (const std::uint8_t value : {byte(-x * up), byte(z * up), byte(up), std::uint8_t{255}}) { made.push_back(value); }
            }
        }
        return made;
    }
}
