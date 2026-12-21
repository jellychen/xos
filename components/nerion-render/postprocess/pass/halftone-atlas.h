/**
 * @file halftone-atlas.h
 * @brief Frame operation that integrates source color once per halftone grid point.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_HALFTONE_ATLAS_H
#define NXR_RENDER_POSTPROCESS_PASS_HALFTONE_ATLAS_H

#include <array>

namespace XOS::Nerion::Detail {

/**
 * @brief Cache packed high-precision dot radii in two regions of one RGBA8 attachment.
 */
struct HalftoneAtlasPass {
    /**
     * @brief Sampled source and separate atlas destination in the frame.
     */
    unsigned source_;
    unsigned target_;

    /**
     * @brief Image and plate geometry in the same order as the resolve constants.
     */
    std::array<float, 28> controls_;
};

}  // namespace XOS::Nerion::Detail
#endif
