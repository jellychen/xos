/**
 * @file sliding-pane.cc
 * @brief Drive reversible sidebar and inspector motion from the UI display clock.
 */

#include "sliding-pane.h"
#include "animation/easing.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {

/**
 * @brief Initialize the viewport without animating a page's first layout.
 * @param width Maximum logical width including any divider.
 * @param expanded Initial user preference.
 */
SlidingPane::SlidingPane(int width, bool expanded)
    : width_(std::max(0, width)), expanded_(expanded) {
    SetAttribute("height", "100%");
    SetAttribute("flex-shrink", "0");
    SetAttribute("min-width", "0");
    Settle();
}

/**
 * @brief Publish the initial layout immediately when installing a geometry observer.
 * @param callback Observer of the shared edge in logical units.
 */
void SlidingPane::SetOnExtentChanged(std::function<void(float)> callback) {
    on_extent_ = std::move(callback);
    if (on_extent_) {
        on_extent_(extent_);
    }
}

/**
 * @brief Set up or release content at the endpoints of a visible transition.
 * @param callback Observer receiving the presentation state.
 */
void SlidingPane::SetOnPresentationChanged(std::function<void(bool)> callback) {
    on_present_ = std::move(callback);
}

/**
 * @brief Change geometry once for the pane and its observers.
 * @param extent Width in logical points.
 */
void SlidingPane::Place(float extent) {
    extent = std::clamp(extent, 0.f, static_cast<float>(width_));
    if (extent == extent_) {
        return;
    }
    extent_ = extent;
    EditLayout([extent](YGNodeRef node) { YGNodeStyleSetWidth(node, extent); });
    if (on_extent_) {
        on_extent_(extent);
    }
}

/**
 * @brief Complete the transition, removing hidden controls from keyboard navigation.
 */
void SlidingPane::Settle() {
    track_ = 0;
    Place(expanded_ ? width_ : 0);
    SetVisible(expanded_ && available_);
    if (!expanded_ && on_present_) {
        on_present_(false);
    }
}

/**
 * @brief Suspend this viewport without discarding the requested endpoint.
 * @param available Whether content is available for presentation.
 */
void SlidingPane::SetAvailable(bool available) {
    if (available_ != available) {
        available_ = available;
        if (!available && track_) {
            Show(expanded_, false);
        }
        SetVisible(available && expanded_);
    }
}

/**
 * @brief Retarget an active transition from the current visible edge.
 * @param expanded Desired resting state.
 * @param motion Whether the application and system both allow motion.
 */
void SlidingPane::Show(bool expanded, bool motion) {
    if (expanded_ == expanded) {
        if (!motion && track_) {
            if (auto* row = GetParent()) {
                row->CancelAnimation(track_);
            }
            Settle();
        }
        return;
    }
    expanded_ = expanded;
    auto* row = GetParent();
    if (track_ && row) {
        row->CancelAnimation(track_);
    }
    if (expanded && available_ && on_present_) {
        on_present_(true);
    }

    /*
     * A zero-width element receives no frame ticks. Run the track on its persistent
     * parent and hold only a weak reference so a page switch can discard both.
     */
    const float target   = expanded ? width_ : 0;
    const float distance = std::abs(target - extent_);
    if (!motion || !available_ || !row || distance * GetLayoutScale().width() <= 1) {
        Settle();
        return;
    }
    SetVisible(true);
    // Accelerate gently. A steep ease-out moves a quarter of a pane in one 60 Hz refresh.
    const auto duration = std::chrono::milliseconds(std::lround(85 + 165 * distance / width_));
    const auto curve    = Easing::CubicBezier(.36, .09, .31, 1).value_or(Easing::EaseInOut());
    const auto weak     = std::weak_ptr(std::static_pointer_cast<SlidingPane>(shared_from_this()));
    track_              = row->Animate(
        duration,
        curve,
        [weak, start = extent_, target](UI::Element&, double t) {
            if (auto pane = weak.lock()) {
                // Share one physical edge with observers. Leave endpoints and the
                // extent copied by Resume intact, even before the new tree is hosted.
                const float scale = pane->GetLayoutScale().width();
                const float value = std::lerp(start, target, static_cast<float>(t));
                pane->Place(t > 0 && t < 1 ? std::round(value * scale) / scale : value);
            }
        },
        [weak](UI::Element&) {
            if (auto pane = weak.lock()) {
                pane->Settle();
            }
        });
    if (!track_) {
        Settle();
    }
}

/**
 * @brief Restore the moving edge when the containing layout is replaced.
 * @param previous Viewport whose track belongs to the old parent.
 */
void SlidingPane::Resume(const SlidingPane& previous) {
    if (!previous.track_ || !available_ || !previous.available_ || previous.width_ != width_) {
        return;
    }
    const auto target = expanded_;
    if (!target && on_present_) {
        on_present_(true);
    }
    Place(previous.extent_);
    expanded_ = !target;
    Show(target, true);
}

}  // namespace XOS::UI
