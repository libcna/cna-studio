// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/GameProfile.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace CNA::Studio
{
    float FrameCost::work() const { return std::accumulate(parts.begin(), parts.end(), 0.0f); }

    void GameProfile::add(const JsonValue& report)
    {
        const auto number = [](const JsonValue& value) {
            const double read = value.asNumber();
            return std::isfinite(read) ? std::max(read, 0.0) : 0.0;
        };
        Report kept;
        for (const JsonValue& one : report["frames"].getElements())
        {
            const JsonValue::Array& numbers = one.getElements();
            if (numbers.size() < FrameCost::kParts + 1) { continue; }
            FrameCost frame;
            for (std::size_t i = 0; i < FrameCost::kParts; ++i) { frame.parts[i] = static_cast<float>(number(numbers[i])); }
            frame.whole = static_cast<float>(number(numbers[FrameCost::kParts]));
            frames_.push_back(frame);
            ++kept.frames;
        }
        while (frames_.size() > kFrames) { frames_.pop_front(); }
        if (kept.frames == 0) { return; }
        for (const JsonValue& one : report["behaviours"].getElements())
        {
            kept.behaviours.push_back({one["type"].asString(), number(one["milliseconds"]), number(one["calls"])});
        }
        reports_.push_back(std::move(kept));
        while (reports_.size() > kReports) { reports_.pop_front(); }
        ++revision_;
    }

    void GameProfile::clear()
    {
        frames_.clear();
        reports_.clear();
        ++revision_;
    }

    std::vector<BehaviourCost> GameProfile::behaviours() const
    {
        std::map<std::string, BehaviourCost> sums;
        double frames = 0.0;
        for (const Report& report : reports_)
        {
            frames += static_cast<double>(report.frames);
            for (const BehaviourCost& one : report.behaviours)
            {
                BehaviourCost& sum = sums[one.type];
                sum.type = one.type;
                sum.milliseconds += one.milliseconds;
                sum.calls += one.calls;
            }
        }
        std::vector<BehaviourCost> result;
        for (auto& [type, sum] : sums)
        {
            sum.milliseconds /= frames;
            sum.calls /= frames;
            result.push_back(sum);
        }
        std::ranges::stable_sort(result, std::greater{}, &BehaviourCost::milliseconds);
        return result;
    }

    double GameProfile::framesPerSecond() const
    {
        double time = 0.0;
        std::size_t count = 0;
        for (auto frame = frames_.rbegin(); frame != frames_.rend() && time < 1000.0; ++frame, ++count) { time += frame->whole; }
        return time > 0.0 ? static_cast<double>(count) * 1000.0 / time : 0.0;
    }
}
