// SPDX-License-Identifier: MS-PL
#pragma once

#include <algorithm>
#include <cmath>

namespace CNA::Gameplay
{
    /**
     * @brief Finds how large a picture the graphics card draws in time: the player's setting "renderScale" at 0.
     *
     * It is told of every picture how long it took and how much of that the processor worked. Where the rest is what takes
     * too long, the card is behind, and the scene is drawn smaller; where there is time to spare, larger again. A screen that
     * waits for its own beat does not tell how much there is to spare: then it is tried now and then, and what was too much
     * is not tried again for a while. A game whose processor is behind keeps its picture: a smaller one would gain nothing.
     * And where a smaller one has gained next to nothing, whatever the reason, the larger one comes back: nobody is to look at
     * a blurred picture for no more of them.
     */
    class PictureSize
    {
    public:
        static constexpr float kLeast = 0.5f, kStep = 0.05f;

        [[nodiscard]] float scale() const { return scale_; }

        /** @param whole Seconds from picture to picture. @param worked Of them, how many the processor was busy. */
        void took(double whole, double worked)
        {
            // Loading, and a window that was moved, say nothing about the card.
            if (!(whole > 0.0) || whole > 0.25) { return; }
            whole_ += whole;
            worked_ += std::min(worked, whole);
            ++pictures_;
            if (whole_ < 0.5) { return; }
            const double each = whole_ / pictures_, busy = worked_ / pictures_;
            since_ += whole_;
            resting_ = std::max(resting_ - whole_, 0.0);
            whole_ = worked_ = 0.0;
            pictures_ = 0;
            if (each > kGoal * 1.08)
            {
                if (busy > each * 0.7 || resting_ > 0.0) { return; }
                // The time goes with the number of points, which is the square; and not all at once.
                const float wanted = scale_ * static_cast<float>(std::clamp(std::sqrt(kGoal * 0.95 / each), 0.8, 1.0));
                const float next = std::max(std::floor(wanted / kStep + 0.01f) * kStep, kLeast);
                if (next >= scale_)
                {
                    // As small as it gets, and still behind. A screen with a beat shows a gain only in leaps, so it is not
                    // before now that one can tell. A third of what the fewer points promise is enough; less is chance.
                    const double hoped = larger_ > 0.0f ? 1.0 - static_cast<double>(scale_ * scale_) / static_cast<double>(larger_ * larger_) : 0.0;
                    if (larger_ > scale_ && each > before_ * (1.0 - hoped / 3.0))
                    {
                        scale_ = larger_;
                        vain_ = std::min(vain_ * 2.0, 240.0);
                        resting_ = vain_;
                    }
                    else if (larger_ > scale_) { vain_ = 15.0; }
                    larger_ = 0.0f;
                    return;
                }
                // What has just been tried and was too much is left alone for longer each time.
                patience_ = tried_ ? std::min(patience_ * 2.0, 240.0) : 15.0;
                tried_ = false;
                if (larger_ == 0.0f) { larger_ = scale_; before_ = each; }
                scale_ = next;
                since_ = 0.0;
                return;
            }
            larger_ = 0.0f;  // It keeps up: whatever was done for that has helped.
            if (tried_ && since_ > 3.0) { tried_ = false; }
            if (scale_ >= 1.0f) { return; }
            const float next = std::min(scale_ + kStep, 1.0f);
            const double then = std::max(each - busy, 0.0) * (next * next) / (scale_ * scale_) + busy;
            const bool plenty = each < kGoal * 0.85 && then < kGoal * 0.9 && since_ > 2.0;
            if (!plenty && since_ < patience_) { return; }
            scale_ = next;
            tried_ = true;
            since_ = 0.0;
        }

    private:
        static constexpr double kGoal = 1.0 / 60.0;
        double whole_ = 0.0, worked_ = 0.0, since_ = 0.0, patience_ = 15.0;
        int pictures_ = 0;
        float scale_ = 1.0f;
        bool tried_ = false;
        float larger_ = 0.0f;   ///< Of a picture that is being made smaller: how large it was before, until it is known whether that helped.
        double before_ = 0.0;   ///< And how long one took then.
        double vain_ = 15.0;    ///< For how long nothing smaller is tried after it did not help.
        double resting_ = 0.0;  ///< What is left of that.
    };
}
