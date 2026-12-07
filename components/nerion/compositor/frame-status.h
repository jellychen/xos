/**
 * @file frame-status.h
 * @brief Result of submitting a frame to an on-screen surface.
 */

#ifndef NXR_FRAME_STATUS_H
#define NXR_FRAME_STATUS_H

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
};

}  // namespace XOS::Nerion
#endif
