/**
 * @file frame-submission.h
 * @brief Describes a rendered frame handed to a native desktop backend.
 */

#ifndef NXR_UI_BACKEND_FRAME_SUBMISSION_H
#define NXR_UI_BACKEND_FRAME_SUBMISSION_H

#include "display-tick.h"
#include "include/core/SkRect.h"
#include "render-mode.h"
#include "window-metrics.h"

#include <chrono>
#include <optional>

namespace XOS::UI {

/**
 * @brief UI-thread timing and drawable state for a successful native submission.
 * @details A submission may still be pending presentation in the display server.
 */
struct FrameSubmission {
    /**
     * @brief Actual surface dimensions, scale and output rate used by the frame.
     */
    WindowMetrics metrics_;

    /**
     * @brief Time before preparing the surface and drawing the frame.
     */
    std::chrono::steady_clock::time_point draw_started_;

    /**
     * @brief Time after drawing and immediately before handing off the pixels.
     */
    std::chrono::steady_clock::time_point draw_finished_;

    /**
     * @brief Time immediately after the backend accepted or queued the pixels.
     */
    std::chrono::steady_clock::time_point submitted_;

    /**
     * @brief Whether this frame consumed a native display tick.
     */
    bool display_paced_ = false;

    /**
     * @brief Backend that actually drew this frame, independent of OS compositing.
     */
    RenderMode render_mode_ = RenderMode::CPU;

    /**
     * @brief Time when the backend supplied a surface for the requested geometry.
     */
    std::chrono::steady_clock::time_point surface_ready_;

    /**
     * @brief Legacy staging measurement retained for observers. Always zero for UI frames.
     */
    std::chrono::steady_clock::duration gpu_readback_{};

    /**
     * @brief Tick that paced this frame when a submission observer was active at subscription.
     */
    std::optional<DisplayTick> display_tick_;

    /**
     * @brief Local time of the latest native size or scale change included in the frame.
     */
    std::optional<std::chrono::steady_clock::time_point> geometry_changed_;

    /**
     * @brief Actual paint clip in physical pixels. GPU backbuffers may require full redraw.
     */
    SkIRect paint_bounds_ = SkIRect::MakeEmpty();
};

}

#endif
