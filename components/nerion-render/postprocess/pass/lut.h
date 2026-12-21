/**
 * @file lut.h
 * @brief Backend-neutral color grading pass with a retained volume.
 */

#ifndef NXR_RENDER_POSTPROCESS_LUT_PASS_H
#define NXR_RENDER_POSTPROCESS_LUT_PASS_H

#include "../color-lut.h"

#include <array>

namespace XOS::Nerion::Detail {

/**
 * @brief Sample an immutable LUT and interpolate with the previous color image.
 */
struct LutPass {
    /**
     * @brief Source and distinct destination indices in the frame's attachment table.
     */
    unsigned source_;
    unsigned target_;

    /**
     * @brief Shared table retained until the backend has submitted or cached it.
     */
    std::shared_ptr<const ColorLut> lookup_;

    /**
     * @brief Interpolation factor in the working stack's color space.
     */
    float intensity_;

    /**
     * @brief RGB domain origin and blend factor, followed by reciprocal range and lattice size.
     */
    [[nodiscard]] std::array<float, 8> Controls() const noexcept {
        const auto min     = lookup_->DomainMinimum();
        const auto inverse = lookup_->InverseDomain();
        return {
            min.x_,
            min.y_,
            min.z_,
            intensity_,
            inverse.x_,
            inverse.y_,
            inverse.z_,
            static_cast<float>(lookup_->Size())};
    }
};

}  // namespace XOS::Nerion::Detail
#endif
