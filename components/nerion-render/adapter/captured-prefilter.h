/**
 * @file captured-prefilter.h
 * @brief Plan GPU prefiltering for linear color captured by a CubeCamera.
 */

#ifndef NXR_RENDER_ADAPTER_CAPTURED_PREFILTER_H
#define NXR_RENDER_ADAPTER_CAPTURED_PREFILTER_H

#include "../core/pixel-size.h"

namespace XOS::Nerion::Detail {

struct Frame;

/**
 * @brief Compute the compact final atlas extent for the requested capture resolution.
 * @param capturedFace Interior width of one captured cube face.
 * @return Extent of the atlas sampled by scene materials.
 */
[[nodiscard]] PixelSize CapturedEnvironmentSize(int capturedFace) noexcept;

/**
 * @brief Append a source box pyramid and the final GGX prefilter in queue order.
 * @param frame Capture submission whose faces have already been painted.
 * @param source Target containing the raw six-face capture.
 * @param pyramid Target already allocated for the source pyramid.
 * @param destination Published atlas target filled by the final pass.
 * @param capturedFace Interior width of one captured cube face.
 */
void AppendCapturedPrefilter(
    Frame&   frame,
    unsigned source,
    unsigned pyramid,
    unsigned destination,
    int      capturedFace);

/**
 * @brief Compute the temporary source atlas extent, including a 16-pixel integration level.
 * @param capturedFace Interior width of one captured cube face.
 * @return Extent of the scratch atlas reused between captures.
 */
[[nodiscard]] PixelSize CapturedPyramidSize(int capturedFace) noexcept;

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_CAPTURED_PREFILTER_H
