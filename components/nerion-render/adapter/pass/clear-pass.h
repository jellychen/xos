/**
 * @file clear-pass.h
 * @brief Initialize or reuse a target before drawing into it.
 */

#ifndef NXR_RENDER_ADAPTER_CLEAR_PASS_H
#define NXR_RENDER_ADAPTER_CLEAR_PASS_H

#include "../../core/color.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Initialize or reuse a target before drawing into it.
 */
struct ClearPass {
    /**
     * @brief Destination index in the frame target list.
     */
    unsigned target_;

    /**
     * @brief Linear clear value, premultiplied by the backend on write.
     */
    Color color_;
};

}  // namespace XOS::Nerion::Detail
#endif
