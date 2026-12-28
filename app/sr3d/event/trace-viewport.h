/**
 * @file trace-viewport.h
 * @brief Invalidate a progressive frame after the dashboard updates its scene or camera.
 */
#ifndef APP_SR3D_EVENT_TRACE_VIEWPORT_H
#define APP_SR3D_EVENT_TRACE_VIEWPORT_H

namespace XOS::Sr3d::Detail {

/** @brief Use independent sampling budgets for interactive and final rendering. */
struct TraceViewport {
    int  samples_ = 0;
    int  bounces_ = 0;
    bool denoise_ = false;
    /** @brief A nonzero output budget permits full-size work even when previews are disabled. */
    int  output_samples_ = 0;
    bool full_hd_        = false;
    bool animate_        = true;
    /** @brief A sampling-only change can leave the other budget's accumulation untouched. */
    bool controls_only_ = false;

    bool operator==(const TraceViewport&) const = default;
};

}
#endif
