/**
 * @file ir-shader-stage.h
 * @brief Identifies all upstream shader stages and their NV aliases.
 */

#ifndef GLSL_IR_SHADER_STAGE_H
#define GLSL_IR_SHADER_STAGE_H

namespace GLSL {

/**
 * @brief Shader stage values match EShLanguage in glslang 16.0.0.
 */
enum class IrShaderStage {
    /**
     * @brief Upstream EShLangVertex stage value.
     */
    EShLangVertex,

    /**
     * @brief Upstream EShLangTessControl stage value.
     */
    EShLangTessControl,

    /**
     * @brief Upstream EShLangTessEvaluation stage value.
     */
    EShLangTessEvaluation,

    /**
     * @brief Upstream EShLangGeometry stage value.
     */
    EShLangGeometry,

    /**
     * @brief Upstream EShLangFragment stage value.
     */
    EShLangFragment,

    /**
     * @brief Upstream EShLangCompute stage value.
     */
    EShLangCompute,

    /**
     * @brief Upstream EShLangRayGen stage value.
     */
    EShLangRayGen,

    /**
     * @brief Upstream EShLangRayGenNV stage value.
     */
    EShLangRayGenNV = EShLangRayGen,

    /**
     * @brief Upstream EShLangIntersect stage value.
     */
    EShLangIntersect,

    /**
     * @brief Upstream EShLangIntersectNV stage value.
     */
    EShLangIntersectNV = EShLangIntersect,

    /**
     * @brief Upstream EShLangAnyHit stage value.
     */
    EShLangAnyHit,

    /**
     * @brief Upstream EShLangAnyHitNV stage value.
     */
    EShLangAnyHitNV = EShLangAnyHit,

    /**
     * @brief Upstream EShLangClosestHit stage value.
     */
    EShLangClosestHit,

    /**
     * @brief Upstream EShLangClosestHitNV stage value.
     */
    EShLangClosestHitNV = EShLangClosestHit,

    /**
     * @brief Upstream EShLangMiss stage value.
     */
    EShLangMiss,

    /**
     * @brief Upstream EShLangMissNV stage value.
     */
    EShLangMissNV = EShLangMiss,

    /**
     * @brief Upstream EShLangCallable stage value.
     */
    EShLangCallable,

    /**
     * @brief Upstream EShLangCallableNV stage value.
     */
    EShLangCallableNV = EShLangCallable,

    /**
     * @brief Upstream EShLangTask stage value.
     */
    EShLangTask,

    /**
     * @brief Upstream EShLangTaskNV stage value.
     */
    EShLangTaskNV = EShLangTask,

    /**
     * @brief Upstream EShLangMesh stage value.
     */
    EShLangMesh,

    /**
     * @brief Upstream EShLangMeshNV stage value.
     */
    EShLangMeshNV = EShLangMesh,

    /**
     * @brief Upstream EShLangCount stage value.
     */
    EShLangCount,
};

}  // namespace GLSL

#endif
