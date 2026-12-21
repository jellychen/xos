/**
 * @file matcap-parameters.h
 * @brief Surface and texture controls for a view-space material capture.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_MATCAP_PARAMETERS_H
#define NXR_RENDER_SCENE_MATERIAL_MATCAP_PARAMETERS_H

#include "normal-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Sample a lit-sphere texture using the surface's deformed view-space normal.
 */
struct MeshMatcapParameters : MeshNormalParameters {
    /**
     * @brief Optional image with baked shading. An empty image uses a gray vertical gradient.
     * @details Use an sRGB texture for ordinary color images.
     */
    std::shared_ptr<const Texture> matcap_;

    /**
     * @brief Optional linear coverage texture. The green channel controls opacity.
     */
    std::shared_ptr<const Texture> alpha_map_;

    /**
     * @brief Minimum coverage required for a fragment to pass the alpha test.
     */
    using MeshNormalParameters::alpha_test_;
};

}  // namespace XOS::Nerion
#endif
