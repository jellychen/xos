/**
 * @file frame-deadline-probe.h
 * @brief Exposes a view's scheduled invalidation to native frame regressions.
 */

#ifndef NXR_UI_TESTS_FRAME_DEADLINE_PROBE_H
#define NXR_UI_TESTS_FRAME_DEADLINE_PROBE_H

#include "ui/view/base/element.h"

namespace XOS::UI::Detail {

/**
 * @brief A test element that forwards an animation or caret deadline to the frame scheduler.
 */
class FrameDeadlineProbe final : public Element {
public:

    /**
     * @brief Schedule a frame for the hosted view at its requested monotonic deadline.
     * @param due Time when the next drawing update is needed.
     */
    void ScheduleFrame(Window::Clock::time_point due) noexcept {
        InvalidateAt(due);
    }
};

}

#endif
