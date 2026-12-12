/**
 * @file compile-options.h
 * @brief Defines the source language and target for one compilation.
 */

#ifndef GLSL_COMPILE_OPTIONS_H
#define GLSL_COMPILE_OPTIONS_H

#include "ast/ir-shader-stage.h"
#include "common/glsl-target.h"
#include <cstdint>
#include <string_view>

namespace GLSL {

/**
 * @brief Selects per-request frontend settings without owning any source bytes.
 */
struct CompileOptions {
    /**
     * @brief Source profile used when the shader does not specify a version.
     */
    bool essl_ = false;

    /**
     * @brief Fallback version; zero selects desktop 110 or ESSL 100.
     */
    std::uint16_t default_version_ = 0;

    /**
     * @brief Stage of this shader.
     */
    IrShaderStage stage_ = IrShaderStage::EShLangVertex;

    /**
     * @brief Language rules for source, OpenGL or Vulkan.
     */
    GLSLTarget target_ = GLSL_TARGET_SOURCE;

    /**
     * @brief Logical filename used for diagnostics and relative includes.
     */
    std::string_view source_name_;

    /**
     * @brief Ends do-while body scope before the test under the Khronos rule.
     *
     * The default reproduces glslang 16.0.0's scope for an unbraced body.
     */
    bool standard_do_while_scope_ = false;
};

}

#endif
