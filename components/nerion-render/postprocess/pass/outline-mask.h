/**
 * @file outline-mask.h
 * @brief Retains an outline's full-resolution silhouette and its selection with a painted View.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_OUTLINE_MASK_H
#define NXR_RENDER_POSTPROCESS_PASS_OUTLINE_MASK_H

#include "../outline-options.h"
#include "../../adapter/frame-target.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Stores one accepted selection mask that can be sampled during compose-only work.
 */
struct OutlineMask {
    /**
     * @brief Selection whose projected silhouette and occlusion are stored in the image.
     */
    std::shared_ptr<const OutlineOptions> options_;

    /**
     * @brief Red is outside coverage, green is occlusion. An empty key is an empty silhouette.
     */
    FrameTarget target_;

    /**
     * @brief Check whether the retained geometry mask represents the requested selection.
     * @param options Requested effect, whose color and blur may change without a new paint.
     * @return True if the selection has the same node owners.
     */
    [[nodiscard]] bool Matches(const OutlineOptions& options) const noexcept;
};

}  // namespace XOS::Nerion::Detail
#endif
