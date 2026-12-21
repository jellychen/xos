/**
 * @file shadow-parameters.h
 * @brief Face and depth controls for a mesh that displays received shadows.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_SHADOW_PARAMETERS_H
#define NXR_RENDER_SCENE_MATERIAL_SHADOW_PARAMETERS_H

#include "lit-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Configure the raster state of a shadow receiver.
 */
struct ShadowParameters : private MeshLitParameters {
    /**
     * @brief Accept shadows on both faces of the receiver.
     */
    using MeshLitParameters::double_sided_;

    /**
     * @brief Write receiver depth, including where the shadow mask is fully transparent.
     * @details Clear this for an overlay that must not hide other transparent draws.
     */
    bool depth_write_{true};

    /**
     * @brief Borrow the geometry controls used by the forward and shadow vertex shaders.
     * @return Surface controls valid while this receiver's material is alive.
     */
    [[nodiscard]] const MeshLitParameters& Surface() const noexcept {
        return *this;
    }
};

}  // namespace XOS::Nerion
#endif
