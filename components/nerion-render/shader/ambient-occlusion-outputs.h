/**
 * @file ambient-occlusion-outputs.h
 * @brief Share one visibility estimate between a color and a scalar in a material graph.
 */

#ifndef NXR_NERION_RENDER_SHADER_AMBIENT_OCCLUSION_OUTPUTS_H
#define NXR_NERION_RENDER_SHADER_AMBIENT_OCCLUSION_OUTPUTS_H

#include "shader-node.h"

namespace XOS::Nerion {

/**
 * @brief Two socket handles owned by the originating node pool.
 */
struct AmbientOcclusionOutputs {
    /**
     * @brief Scene-linear input color multiplied by hemispherical visibility.
     */
    ShaderLink color_;

    /**
     * @brief Unoccluded fraction in the closed interval from zero to one.
     */
    ShaderLink ao_;
};

}

#endif
