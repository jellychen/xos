/**
 * @file attribute-outputs.h
 * @brief Expose all four sockets of a named material attribute.
 */

#ifndef NXR_RENDER_SHADER_ATTRIBUTE_OUTPUTS_H
#define NXR_RENDER_SHADER_ATTRIBUTE_OUTPUTS_H

#include "shader-node.h"

namespace XOS::Nerion {

/**
 * @brief Shared node links to the linear color, vector, scalar and alpha.
 */
struct AttributeOutputs {
    /**
     * @brief Linear RGB without premultiplication.
     */
    ShaderLink color_;

    /**
     * @brief Three signed components without a color conversion.
     */
    ShaderLink vector_;

    /**
     * @brief Scalar conversion in the selected shading engine.
     */
    ShaderLink factor_;

    /**
     * @brief Independent fourth channel or attribute default.
     */
    ShaderLink alpha_;
};

}  // namespace XOS::Nerion

#endif
