/**
 * @file pp-shader-stage.h
 * @brief Names shader stages without exposing a compiler or backend implementation.
 */

#ifndef TSCC_PP_SHADER_STAGE_H
#define TSCC_PP_SHADER_STAGE_H

#include <cstdint>

namespace XOS::TSCC::PP {

/**
 * @brief Source stage used by optional glslang-compatible validation.
 */
enum class ShaderStage : std::uint8_t {
    /**
     * @brief Vertex shader.
     */
    VERTEX,

    /**
     * @brief Fragment shader.
     */
    FRAGMENT,

    /**
     * @brief Geometry shader.
     */
    GEOMETRY,

    /**
     * @brief Tessellation control shader.
     */
    TESS_CONTROL,

    /**
     * @brief Tessellation evaluation shader.
     */
    TESS_EVALUATION,

    /**
     * @brief Compute shader.
     */
    COMPUTE,

    /**
     * @brief Ray generation shader.
     */
    RAY_GENERATION,

    /**
     * @brief Ray intersection shader.
     */
    RAY_INTERSECTION,

    /**
     * @brief Ray any-hit shader.
     */
    RAY_ANY_HIT,

    /**
     * @brief Ray closest-hit shader.
     */
    RAY_CLOSEST_HIT,

    /**
     * @brief Ray miss shader.
     */
    RAY_MISS,

    /**
     * @brief Ray callable shader.
     */
    RAY_CALLABLE,

    /**
     * @brief Mesh shader.
     */
    MESH,

    /**
     * @brief Task shader.
     */
    TASK
};

}

#endif
