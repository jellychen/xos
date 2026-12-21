/**
 * @file saved-target.h
 * @brief Tracks the accepted and staged images for one renderer-local capture.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_SAVED_TARGET_H
#define NXR_RENDER_POSTPROCESS_PASS_SAVED_TARGET_H

#include "../../adapter/frame-target.h"

#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Retains two reusable images so a failed submission cannot overwrite published pixels.
 */
struct SavedTarget {
    /**
     * @brief Capture returned by synchronous readback or sampled by a later submission.
     */
    FrameTarget published_;

    /**
     * @brief Previously published image available for the next compatible write.
     */
    FrameTarget spare_;

    /**
     * @brief Last copy destination for this capture in the current frame.
     */
    std::optional<unsigned> staged_;

    /**
     * @brief Whether the published and staged pixels are already sRGB encoded, respectively.
     */
    bool srgb_{};
    bool staged_srgb_{};
};

}  // namespace XOS::Nerion::Detail
#endif
