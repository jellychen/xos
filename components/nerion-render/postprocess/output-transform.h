/**
 * @file output-transform.h
 * @brief Output color configuration for the composited frame.
 */

#ifndef NXR_RENDER_OUTPUT_TRANSFORM_H
#define NXR_RENDER_OUTPUT_TRANSFORM_H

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
     * @details Use with srgb_ for display-space blending. Render(scene, camera) and
     * RenderToImage(scene, camera, size) support Neutral and ACES filmic with opaque coverage,
     * triangle draws and fog disabled. Both curves can use a linear backdrop for glass over
     * opaque geometry or an HDR sky. With no tone curve, a private canvas with an opaque
     * background can blend unlit triangles and thin lines in display space using
     * ordinary source-over.
     * Composited transparent layers and post effects use the linear path.
     */
    bool srgb_before_resolve_{};

    /**
     * @brief Encode sRGB before multisample resolve when the scene allows it.
     * @param toneMapping Output curve. The default leaves tone mapping disabled.
     * @param exposure Nonnegative brightness multiplier for the curve.
     * @return Ready-to-use output configuration for Isolated::SetOutputTransform.
     * @details A single camera uses display-space MSAA where supported. Scenes that need
     * linear composition, fog, or unsupported passes fall back to the standard color pipeline.
     */
    [[nodiscard]] static constexpr OutputTransform DisplaySrgb(
        ToneMapping toneMapping = ToneMapping::NONE,
        float       exposure    = 1.0f) noexcept {
        return {
            .tone_mapping_        = toneMapping,
            .exposure_            = exposure,
            .srgb_                = true,
            .srgb_before_resolve_ = true};
    }

    /**
     * @brief Return whether scene and composite intermediates need floating-point color.
     */
    [[nodiscard]] bool RequiresHdr() const noexcept {
        return linear_hdr_ || tone_mapping_ != ToneMapping::NONE;
    }
};

}  // namespace XOS::Nerion
#endif
