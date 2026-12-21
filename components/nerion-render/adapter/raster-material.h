/**
 * @file raster-material.h
 * @brief Material state shared by the forward raster and shadow fragment stages.
 */

#ifndef NXR_RENDER_ADAPTER_RASTER_MATERIAL_H
#define NXR_RENDER_ADAPTER_RASTER_MATERIAL_H

#include "raster-clipping.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Immutable fragment state shared by draws with the same planes and coverage policy.
 */
struct alignas(16) RasterMaterial {
    /**
     * @brief Local planes projected for the current camera or shadow face.
     */
    RasterClipping clipping_{};

    /**
     * @brief Enable coverage smoothing in X, blending in Y and hashed alpha in Z.
     */
    glm::vec4 coverage_{};
};

static_assert(sizeof(RasterMaterial) == sizeof(RasterClipping) + 16);

}  // namespace XOS::Nerion::Detail
#endif
