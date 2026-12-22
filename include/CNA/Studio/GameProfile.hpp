// SPDX-License-Identifier: MS-PL
#pragma once

/**
 * @file GameProfile.hpp
 * @brief What the running game told about its time.
 *
 * All of it is time of the processor's main thread. What the graphics card does with what it is given
 * is not known; it only shows as frames that take longer than the work in them.
 */

#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "CNA/Studio/Core/Json.hpp"

namespace CNA::Studio
{
    /** @brief One frame, in milliseconds. */
    struct FrameCost
    {
        enum Part { Behaviours, Physics, Effects, Drawing, Other, kParts };
        std::array<float, kParts> parts{};
        float whole = 0.0f;  ///< From the end of the frame before to the end of this one.
        [[nodiscard]] float work() const;
    };

    struct BehaviourCost
    {
        std::string type;
        double milliseconds = 0.0;  ///< Per frame.
        double calls = 0.0;         ///< Per frame.
        friend bool operator==(const BehaviourCost&, const BehaviourCost&) = default;
    };

    class GameProfile
    {
    public:
        static constexpr std::size_t kFrames = 600;
        /** @brief Reports the numbers per behaviour are taken from: about two seconds. */
        static constexpr std::size_t kReports = 8;

        /** @brief Takes over the payload of a ReportFrameStats. A game built with an older runtime sends less. */
        void add(const JsonValue& report);
        void clear();

        /** @brief The newest last. */
        [[nodiscard]] const std::deque<FrameCost>& frames() const { return frames_; }
        /** @brief The most expensive first. */
        [[nodiscard]] std::vector<BehaviourCost> behaviours() const;
        [[nodiscard]] double framesPerSecond() const;
        /** @brief Grows with every report, and when it is cleared. */
        [[nodiscard]] std::uint64_t revision() const { return revision_; }

    private:
        struct Report { std::size_t frames = 0; std::vector<BehaviourCost> behaviours; };
        std::deque<FrameCost> frames_;
        std::deque<Report> reports_;
        std::uint64_t revision_ = 0;
    };
}
