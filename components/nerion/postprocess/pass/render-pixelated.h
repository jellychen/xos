/**
 * @file render-pixelated.h
 * @brief Resolves low-resolution scene colors and per-pixel depth and normal outlines.
 */

#ifndef NXR_POSTPROCESS_PASS_RENDER_PIXELATED_H
#define NXR_POSTPROCESS_PASS_RENDER_PIXELATED_H

#include "../render-pixelated-options.h"
#include "../../core/pixel-size.h"

#include <array>
#include <optional>

namespace XOS::Nerion::Detail {

struct DrawPass;
struct Frame;

/**
 * @brief One full-View resolve over the low-resolution geometry buffers.
 */
struct RenderPixelatedPass {
    /**
     * @brief Reduced scene color with its corresponding depth attachment.
     */
    unsigned source_;

    /**
     * @brief Full-resolution color image reserved for the View.
     */
    unsigned target_;

    /**
     * @brief Reduced normal image, or the beauty image when normal outlines are disabled.
     */
    unsigned normals_;

    /**
     * @brief Normal edge gain, depth edge gain and two reserved values for GPU alignment.
     */
    std::array<float, 4> controls_;
};

/**
 * @brief Check sample divisor and outline strength ranges.
 * @param options Requested effect, or empty to allow ordinary rendering.
 * @throws std::invalid_argument If size or strength is unsupported.
 */
void ValidateRenderPixelated(const std::optional<RenderPixelatedOptions>& options);

/**
 * @brief Size the receiving raster shared by the scene pass and its conservative culling.
 * @param full Full physical View extent.
 * @param options Validated reduction divisor.
 * @return Reduced size, with at least one texel along each axis.
 */
[[nodiscard]] PixelSize PixelatedRasterSize(
    PixelSize full, const RenderPixelatedOptions& options) noexcept;

/**
 * @brief Record low-resolution color, optional normal guides and one nearest-pixel resolve.
 * @param frame Current submission and its reusable intermediate attachments.
 * @param draw Original scene draw range and full View destination.
 * @param options Validated render pixelation settings.
 * @param retainDepth Whether a later View effect requires the full-resolution depth.
 */
void AppendRenderPixelated(
    Frame&                        frame,
    const DrawPass&               draw,
    const RenderPixelatedOptions& options,
    bool                          retainDepth);

}  // namespace XOS::Nerion::Detail
#endif
