/**
 * @file vertex-color-outputs.h
 * @brief Expose the separate RGB and alpha outputs of a mesh color attribute.
 */

#ifndef NXR_NERION_RENDER_SHADER_VERTEX_COLOR_OUTPUTS_H
#define NXR_NERION_RENDER_SHADER_VERTEX_COLOR_OUTPUTS_H

#include "shader-node.h"

namespace XOS::Nerion {

/**
 * @brief Links into one node in the originating graph.
 */
struct VertexColorOutputs {
    /**
     * @brief Interpolated linear color, independent of the stored alpha.
     */
    ShaderLink color_;

    /**
     * @brief Interpolated alpha without applying it to surface coverage.
     */
    ShaderLink alpha_;
};

}

#endif
