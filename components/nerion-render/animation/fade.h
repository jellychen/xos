/**
 * @file fade.h
 * @brief Linear action weight multiplier over an interval of mixer time.
 */

#ifndef NXR_RENDER_ANIMATION_FADE_H
#define NXR_RENDER_ANIMATION_FADE_H

#include <algorithm>
#include <cmath>

namespace XOS::Nerion::Detail {

/**
 * @brief Retain a crossfade interval so deterministic seeks can revisit its weights.
 */
struct Fade {
    /**
     * @brief Inclusive start time in the mixer clock, in seconds.
     */
    double start_{};
    /**
     * @brief Length of the transition in seconds. Zero switches at the start time.
     */
    double duration_{};
    /**
     * @brief Multiplier at the start of the interval.
     */
    float from_{1};
    /**
     * @brief Multiplier at the end of the interval.
     */
    float to_{1};

    /**
     * @brief Resolve the multiplier while holding the endpoints outside the interval.
     * @param time Current finite mixer time in seconds.
     * @return Weight multiplier, independent of the action's authored weight.
     */
    [[nodiscard]] float At(double time) const noexcept {
        if (duration_ == 0) {
            return time < start_ ? from_ : to_;
        }
        return std::lerp(
            from_, to_, static_cast<float>(std::clamp((time - start_) / duration_, 0.0, 1.0)));
    }
};

}  // namespace XOS::Nerion::Detail
#endif
