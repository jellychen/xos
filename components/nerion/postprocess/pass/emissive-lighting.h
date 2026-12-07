/**
 * @file emissive-lighting.h
 * @brief Packs uniform emissive triangles and rigid occluders for the diffuse gather.
 */

#ifndef NXR_POSTPROCESS_EMISSIVE_LIGHTING_H
#define NXR_POSTPROCESS_EMISSIVE_LIGHTING_H

#include "../../adapter/draw.h"

#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Build a bounded world-space light and visibility list from the view's opaque draws.
 */
class EmissiveLighting final {
public:

    /**
     * @brief Collect complete eligible emitters, then the rigid geometry used for visibility.
     */
    explicit EmissiveLighting(std::span<const Draw> opaque);

    /**
     * @brief Return whether this draw's emission is being integrated in world space.
     */
    [[nodiscard]] bool Contains(std::size_t draw) const noexcept {
        return !packed_.empty() && emitter_draws_[draw] != 0;
    }

    /**
     * @brief Borrow the GPU records. An empty list enables the screen-only path.
     */
    [[nodiscard]] std::span<const glm::vec4> Packed() const noexcept {
        return packed_;
    }

private:

    /**
     * @brief Whether each draw in the opaque prefix participates as a world-space source.
     */
    std::vector<unsigned char> emitter_draws_;

    /**
     * @brief Header, emitter triangles, visibility hierarchy and occluder triangles, in that order.
     */
    std::vector<glm::vec4> packed_;
};

}  // namespace XOS::Nerion::Detail
#endif
