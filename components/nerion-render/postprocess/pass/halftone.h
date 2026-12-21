/**
 * @file halftone.h
 * @brief Fullscreen RGB halftone operation over one borrowed color image.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_HALFTONE_H
#define NXR_RENDER_POSTPROCESS_PASS_HALFTONE_H

#include "../halftone-options.h"

#include <optional>

namespace XOS::Nerion::Detail {

struct Frame;

/**
 * @brief Screen the source into the target, optionally borrowing a prepared plate atlas.
 */
struct HalftonePass {
    /**
     * @brief Sampled color image, which must differ from the destination.
     */
    unsigned source_;

    /**
     * @brief Destination attachment of the same extent as the source.
     */
    unsigned target_;

    /**
     * @brief Image, grid, style, basis vectors and atlas origins in shader order.
     */
    std::array<float, 28> controls_;

    /**
     * @brief Transient packed dot radii, absent for direct filtering.
     */
    std::optional<unsigned> atlas_{};
};

/**
 * @brief Schedule an optional atlas prepass followed by the full-resolution color resolve.
 * @param frame Frame and scratch attachments being planned.
 * @param source Completed input image to screen.
 * @param target Destination color image, distinct from the source.
 * @param options Validated shape, grid and blend controls.
 */
void AppendHalftone(Frame& frame, unsigned source, unsigned target, const HalftoneOptions& options);

}  // namespace XOS::Nerion::Detail
#endif
