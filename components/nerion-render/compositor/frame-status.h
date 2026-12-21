/**
 * @file frame-status.h
 * @brief Result of submitting a frame to an on-screen surface.
 */

#ifndef NXR_RENDER_FRAME_STATUS_H
#define NXR_RENDER_FRAME_STATUS_H

namespace XOS::Nerion {

/**
 * @brief Result of submitting a frame to an on-screen surface.
 */
enum class FrameStatus {
    /**
     * @brief Frame submitted to the graphics device.
     */
    RENDERED,

    /**
     * @brief No drawable was available, or the surface was detached or empty.
     */
    SKIPPED,

    /**
     * @brief The system invalidated the native surface. Attach the next available window to resume.
     * @details The graphics device and View tree remain available for offscreen work.
     */
    SURFACE_LOST,
};

}  // namespace XOS::Nerion
#endif
