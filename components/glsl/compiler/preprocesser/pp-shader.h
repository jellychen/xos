/**
 * @file pp-shader.h
 * @brief Groups the standalone include protocol without depending on the shader compiler.
 */

#ifndef GLSL_PP_SHADER_H
#define GLSL_PP_SHADER_H

#include "pp-includer.h"

namespace GLSL {

/**
 * @brief Groups the standalone include protocol without depending on the shader compiler.
 */
class TShader {
public:
    using Includer = GLSL::Includer;
};

}  // namespace GLSL

#endif
