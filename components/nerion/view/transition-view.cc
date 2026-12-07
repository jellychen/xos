/**
 * @file transition-view.cc
 * @brief Own the transition endpoints and validate the sampled wipe controls.
 */

#include "transition-view.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Retain the start and end of the transition.
 * @param from Starting layer.
 * @param to Ending layer.
 */
TransitionView::TransitionView(std::unique_ptr<View> from, std::unique_ptr<View> to)
    : from_(std::move(from)), to_(std::move(to)) {
    if (!from_ || !to_) {
        throw std::invalid_argument("NXR TransitionView requires two layers");
    }
}

/**
 * @brief Update the blend without repainting either retained View.
 * @param progress Fraction of the ending layer to reveal.
 */
void TransitionView::SetProgress(float progress) {
    if (!std::isfinite(progress) || progress < 0 || progress > 1) {
        throw std::invalid_argument("NXR transition progress must be in [0, 1]");
    }
    progress_ = progress;
}

/**
 * @brief Retain the wipe texture and replace its edge width.
 * @param mask Texture used for the red-channel wipe, or null for a crossfade.
 * @param threshold Fractional width of the transition band.
 */
void TransitionView::SetMask(std::shared_ptr<const Texture> mask, float threshold) {
    if (!std::isfinite(threshold) || threshold < 0 || threshold > 1) {
        throw std::invalid_argument("NXR transition threshold must be in [0, 1]");
    }
    mask_      = std::move(mask);
    threshold_ = threshold;
}

}  // namespace XOS::Nerion
