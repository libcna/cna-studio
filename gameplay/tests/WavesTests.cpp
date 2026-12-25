// SPDX-License-Identifier: MS-PL
#include "TestHarness.hpp"

#include "CNA/Gameplay/Waves.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace CNA::Gameplay;

namespace
{
    float unlike(const Waves& a, const Waves& b)
    {
        float most = 0.0f;
        for (float x = 0.03f; x < Waves::kMetres; x += 0.5f) { for (float z = 0.03f; z < Waves::kMetres; z += 0.5f) { most = std::max(most, std::fabs(a.leaning(x, z)[0] - b.leaning(x, z)[0])); } }
        return most;
    }
}

CNA_STUDIO_TEST(WavesMoveAndJoinToThemselves)
{
    Waves water, later;
    CNA_STUDIO_EXPECT(unlike(water, later) == 0.0f);
    later.moveTo(0.4);
    CNA_STUDIO_EXPECT(unlike(water, later) > 0.05f);
    // A square further on it is the same water, and beyond the edge it goes on without a step.
    CNA_STUDIO_EXPECT(later.leaning(3.0f, 5.0f) == later.leaning(3.0f - Waves::kMetres, 5.0f + 2.0f * Waves::kMetres));
    const float point = Waves::kMetres / Waves::kSide;
    float step = 0.0f, inside = 0.0f;
    for (float z = 0.03f; z < Waves::kMetres; z += 0.25f)
    {
        step = std::max(step, std::fabs(later.leaning(Waves::kMetres - 0.5f * point, z)[0] - later.leaning(0.5f * point, z)[0]));
        inside = std::max(inside, std::fabs(later.leaning(5.0f, z)[0] - later.leaning(5.0f + point, z)[0]));
    }
    CNA_STUDIO_EXPECT(step < inside * 3.0f);
}

CNA_STUDIO_TEST(WavesAreGentleAndLevelFromAfar)
{
    Waves water;
    water.moveTo(12.5);
    double square = 0.0, sum = 0.0;
    int count = 0;
    for (float x = 0.03f; x < Waves::kMetres; x += 0.2f) { for (float z = 0.03f; z < Waves::kMetres; z += 0.2f) { const float lean = water.leaning(x, z)[0]; square += lean * lean; sum += lean; ++count; } }
    const double usual = std::sqrt(square / count);
    CNA_STUDIO_EXPECT(usual > 0.03 && usual < 0.2);
    CNA_STUDIO_EXPECT(std::fabs(sum / count) < 0.01);
    const auto last = water.picture(7);
    CNA_STUDIO_EXPECT(last.size() == 4 && std::abs(last[0] - 128) <= 1 && std::abs(last[1] - 128) <= 1 && last[2] >= 254);
    CNA_STUDIO_EXPECT(water.picture(0).size() == static_cast<std::size_t>(Waves::kSide) * Waves::kSide * 4);
}
