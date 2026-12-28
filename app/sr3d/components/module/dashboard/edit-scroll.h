/**
 * @file edit-scroll.h
 * @brief Keep a continuous scroll gesture on its original camera or mesh tool.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_EDIT_SCROLL_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_EDIT_SCROLL_H

#include "components/ui/backend/pointer-event.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace XOS::Sr3d::Detail {

/**
 * @brief Quantize a stream of trackpad samples without passing its tail to zoom.
 */
class EditScroll final {
public:

    /** @brief Consume the rest of a tool contact after changing the tool or target. */
    void Interrupt() noexcept {
        interrupted_ = captured_ && contact_;
        remainder_   = 0;
    }

    /**
     * @brief Route one scroll event according to the initial hit.
     * @param event Wheel, touch or momentum sample in logical coordinates.
     * @param hit Whether a new gesture here should adjust an edge tool.
     * @return Null for navigation, zero for consumed input, or signed step count.
     */
    [[nodiscard]] std::optional<int> Step(const UI::PointerEvent& event, bool hit) noexcept {
        using Phase  = UI::PointerEvent::ScrollPhase;
        using Source = UI::PointerEvent::ScrollSource;
        const auto source = event.scroll_source_;
        const auto phase  = event.scroll_phase_;
        if (source == Source::MOMENTUM || source == Source::FINGER_END ||
            phase == Phase::CANCELLED || phase == Phase::ENDED) {
            /*
             * Momentum may have its own BEGAN after a finger release. Consume
             * it without applying more cuts even if the tool was dismissed.
             */
            contact_ = false;
            return captured_ ? std::optional(0) : std::nullopt;
        }
        const bool continuous = phase != Phase::NONE || source == Source::FINGER;
        if (phase == Phase::BEGAN || !contact_ || !continuous) {
            if (phase == Phase::BEGAN || captured_ != hit || source == Source::FINGER) {
                remainder_ = 0;
            }
            captured_    = hit;
            interrupted_ = false;
        }
        contact_ = continuous;
        if (!captured_) {
            return std::nullopt;
        }
        if (interrupted_) {
            return 0;
        }

        /*
         * A reversal starts from rest. A wheel detent always moves one notch.
         */
        const float delta = event.scroll_y_ != 0 ? event.scroll_y_ : event.scroll_x_;
        if (!std::isfinite(delta) || delta == 0) {
            return 0;
        }
        if (delta * remainder_ < 0) {
            remainder_ = 0;
        }
        const bool fine = source == Source::PRECISE || source == Source::FINGER ||
                          source == Source::WHEEL_FRACTION;
        remainder_ += fine ? delta / 32.f : std::copysign(1.f, delta);
        const int steps = -static_cast<int>(std::clamp(remainder_, -16.f, 16.f));
        remainder_ = std::fmod(remainder_, 1.f);
        return steps;
    }

private:

    /**
     * @brief Physical contact, ownership through momentum and fractional steps.
     */
    bool  contact_     = false;
    bool  captured_    = false;
    bool  interrupted_ = false;
    float remainder_   = 0;
};

}

#endif
