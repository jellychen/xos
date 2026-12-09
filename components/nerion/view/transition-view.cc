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
TransitionView::TransitionView(std::shared_ptr<View> from, std::shared_ptr<View> to)
    : from_(std::move(from)), to_(std::move(to)) {
    if (!from_ || !to_ || from_ == to_ || from_->parent_ || to_->parent_) {
        throw std::invalid_argument("NXR TransitionView requires two distinct detached layers");
    }
    LinkEndpoints(this);
}

/**
 * @brief Transfer a detached transition and publish its new address to both endpoints.
 * @param other Detached source.
 */
TransitionView::TransitionView(TransitionView&& other)
    : View(std::move(other)),
      from_(std::move(other.from_)),
      to_(std::move(other.to_)),
      mask_(std::move(other.mask_)),
      progress_(other.progress_),
      threshold_(other.threshold_) {
    LinkEndpoints(this);
}

/**
 * @brief Transfer a detached transition while clearing the old endpoint parent observers.
 * @param other Detached source.
 * @return This transition after taking ownership of both endpoints.
 */
TransitionView& TransitionView::operator=(TransitionView&& other) {
    if (this != &other) {
        View::operator=(std::move(other));
        LinkEndpoints(nullptr);
        from_      = std::move(other.from_);
        to_        = std::move(other.to_);
        mask_      = std::move(other.mask_);
        progress_  = other.progress_;
        threshold_ = other.threshold_;
        LinkEndpoints(this);
    }
    return *this;
}

/**
 * @brief Clear parent observers before releasing possibly shared endpoint views.
 */
TransitionView::~TransitionView() {
    LinkEndpoints(nullptr);
}

/**
 * @brief Record the owning transition on each available endpoint.
 * @param parent Current transition or null during detachment.
 */
void TransitionView::LinkEndpoints(View* parent) noexcept {
    if (from_) {
        from_->parent_ = parent;
    }
    if (to_) {
        to_->parent_ = parent;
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
