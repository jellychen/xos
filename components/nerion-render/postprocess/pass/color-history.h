/**
 * @file color-history.h
 * @brief GPU history textures retained by a single temporal image effect.
 */

#ifndef NXR_RENDER_POSTPROCESS_COLOR_HISTORY_H
#define NXR_RENDER_POSTPROCESS_COLOR_HISTORY_H

#include "../../adapter/frame-target.h"

namespace XOS::Nerion::Detail {

/**
 * @brief A committed history image and the alternate attachment for the next update.
 */
struct ColorHistory {
    /**
     * @brief Last successfully composed result in the stage's chosen color format.
     */
    FrameTarget previous_{};

    /**
     * @brief Alternate history image kept alive and reused after sampling the previous result.
     */
    FrameTarget alternate_{};

    /**
     * @brief Working input format. A switch between HDR and display input resets the stage.
     */
    bool input_hdr_{};
};

}  // namespace XOS::Nerion::Detail
#endif
