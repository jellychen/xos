/**
 * @file taa-history.h
 * @brief Keeps progressive sampling resources near the View that owns them.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_TAA_HISTORY_H
#define NXR_RENDER_POSTPROCESS_PASS_TAA_HISTORY_H

#include "taa-input.h"

#include <cstddef>
#include <memory>

namespace XOS::Nerion::Detail {

/**
 * @brief State staged for a View update and published only when that update succeeds.
 */
struct TaaHistory {
    /**
     * @brief Reference pattern size. Each collected sample has weight 1/32.
     */
    static constexpr unsigned sample_limit_ = 32;

    /**
     * @brief Camera and clear color to which this sample series belongs.
     */
    TaaInput input_;

    /**
     * @brief Number of samples included in the published image.
     */
    unsigned completed_{};

    /**
     * @brief Keys for the current weighted sum and the first frame's SSAA image.
     * @details Both may be released once the resolved View color is complete.
     */
    std::shared_ptr<const std::byte> sum_;
    std::shared_ptr<const std::byte> hold_;
};

}  // namespace XOS::Nerion::Detail
#endif
