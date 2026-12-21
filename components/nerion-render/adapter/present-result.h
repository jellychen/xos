/**
 * @file present-result.h
 * @brief Distinguishes a skipped present from a rejected drawable after writes were queued.
 */

#ifndef NXR_RENDER_ADAPTER_PRESENT_RESULT_H
#define NXR_RENDER_ADAPTER_PRESENT_RESULT_H

#include "../compositor/frame-status.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Native surface result and the information needed to publish retained images safely.
 */
struct PresentResult {
    /**
     * @brief Public result returned by Isolated.
     */
    FrameStatus status_;

    /**
     * @brief Whether a skipped present may still have modified retained targets.
     */
    bool may_have_failed_writes_{};
};

}  // namespace XOS::Nerion::Detail
#endif
