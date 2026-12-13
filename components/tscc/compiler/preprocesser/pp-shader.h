/**
 * @file pp-shader.h
 * @brief Groups the standalone include protocol without depending on the shader compiler.
 */

#ifndef TSCC_PP_SHADER_H
#define TSCC_PP_SHADER_H

#include "pp-includer.h"

namespace XOS::TSCC::PP {

/**
 * @brief Groups the standalone include protocol without depending on the shader compiler.
 */
class TShader {
public:

    using Includer = XOS::TSCC::PP::Includer;
};

}  // namespace XOS::TSCC::PP

#endif
