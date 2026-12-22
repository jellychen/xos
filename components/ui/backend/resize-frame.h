/**
 * @file resize-frame.h
 * @brief Carries a completed client image across native resize notifications.
 */

#ifndef NXR_UI_BACKEND_RESIZE_FRAME_H
#define NXR_UI_BACKEND_RESIZE_FRAME_H

#include "frame-submission.h"
#include "include/core/SkSurface.h"

#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief UI-thread handoff between proposed and committed client geometry.
 * @details The platform must retire the acquired surface on commit or cancellation.
 */
struct ResizeFrame {
    /**
     * @brief Proposed physical size and scale, validated before presentation.
     */
    WindowMetrics metrics_;

    /**
     * @brief Acquired surface retained only between the two resize notifications.
     */
    sk_sp<SkSurface> surface_;

    /**
     * @brief Original draw timings when a submission observer was installed.
     */
    std::optional<FrameSubmission> timing_;
};

}

#endif
