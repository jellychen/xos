/**
 * @file playback.h
 * @brief Runtime state shared by the mixer and handles for one clip.
 */

#ifndef NXR_RENDER_ANIMATION_PLAYBACK_H
#define NXR_RENDER_ANIMATION_PLAYBACK_H

#include "clip.h"
#include "fade.h"
#include "playback-clock.h"

#include <variant>

namespace XOS::Nerion::Detail {

struct MorphBlend;
struct TransformBlend;

/**
 * @brief Retain a clip's timing and cached target bindings across frames.
 */
struct Playback {
    /**
     * @brief Resolved accumulator for a track. Empty for an expired or empty target.
     */
    using Binding = std::variant<std::monostate, TransformBlend*, MorphBlend*>;

    /**
     * @brief Clip retained while the action or mixer owns this state.
     */
    std::shared_ptr<const AnimationClip> clip_;
    /**
     * @brief Action-local clock and playback policy, independent of the blend weights.
     */
    PlaybackClock clock_;
    /**
     * @brief Effective authored weight before applying a crossfade.
     */
    float weight_{1};
    /**
     * @brief Optional weight interval relative to the mixer's clock.
     */
    std::optional<Fade> fade_;

    /**
     * @brief One stable accumulator pointer per track, precomputed on activation.
     */
    std::vector<Binding> bindings_;
    /**
     * @brief Whether this action is present in the active mixer sequence.
     */
    bool active_{};

    /**
     * @brief Evaluate the fade multiplier at a particular mixer time.
     * @param time Mixer clock in seconds.
     * @return One for a clip without a scheduled crossfade.
     */
    [[nodiscard]] float Multiplier(double time) const noexcept {
        return fade_ ? fade_->At(time) : 1.0f;
    }
};

}  // namespace XOS::Nerion::Detail
#endif
