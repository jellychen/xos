/**
 * @file output-transform.h
 * @brief Output color configuration for the composited frame.
 */

#ifndef NXR_OUTPUT_TRANSFORM_H
#define NXR_OUTPUT_TRANSFORM_H

#include "tone-mapping.h"

namespace XOS::Nerion {

/**
 * @brief Configure HDR tone mapping and optional display sRGB on the finished scene.
 */
struct OutputTransform {
    /**
     * @brief Tone-mapping curve. Selecting a curve enables floating-point intermediates.
     */
    ToneMapping tone_mapping_{ToneMapping::NONE};

    /**
     * @brief Nonnegative brightness multiplier passed to the curve. NONE bypasses exposure.
     */
    float exposure_{1};

    /**
     * @brief Encode final RGB with the sRGB transfer function. Alpha remains linear.
     */
    bool srgb_{};

    /**
     * @brief Preserve scene-linear highlights between passes even with tone mapping disabled.
     */
    bool linear_hdr_{};

    /**
     * @brief Resolve an opaque, directly presented multisampled scene in display sRGB.
     * @details Use with srgb_ to match a WebGL canvas. Scenes that need a linear intermediate,
     * including HDR, transmission and post effects, keep the linear resolve path.
     */
    bool srgb_before_resolve_{};

    /**
     * @brief Return whether scene and composite intermediates need floating-point color.
     */
    [[nodiscard]] bool RequiresHdr() const noexcept {
        return linear_hdr_ || tone_mapping_ != ToneMapping::NONE;
    }
};

}  // namespace XOS::Nerion
#endif
