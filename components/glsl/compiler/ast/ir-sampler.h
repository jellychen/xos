/**
 * @file ir-sampler.h
 * @brief Retains sampler, image, texture and attachment type details.
 */

#ifndef GLSL_IR_SAMPLER_H
#define GLSL_IR_SAMPLER_H

#include "ir-semantic-kind.h"

namespace GLSL {

/**
 * @brief Complete TSampler payload; return-structure index 15 means absent.
 */
struct IrSampler {
    /**
     * @brief Scalar component type returned by image or texture operations.
     */
    IrBasicType type_ = IrBasicType::EbtVoid;

    /**
     * @brief Preserves TSampler::dim without narrowing.
     */
    IrSamplerDim dim_ = IrSamplerDim::EsdNone;

    /**
     * @brief Preserves TSampler::arrayed without narrowing.
     */
    bool arrayed_ = false;

    /**
     * @brief Preserves TSampler::shadow without narrowing.
     */
    bool shadow_ = false;

    /**
     * @brief Preserves TSampler::ms without narrowing.
     */
    bool ms_ = false;

    /**
     * @brief image, combined should be false.
     */
    bool image_ = false;

    /**
     * @brief true means texture is combined with a sampler, false means texture with no sampler.
     */
    bool combined_ = false;

    /**
     * @brief Identifies a separate sampler object rather than an image or texture.
     */
    bool sampler_ = false;

    /**
     * @brief Identifies a QCOM tile shading attachment.
     */
    bool tile_qcom_ = false;

    /**
     * @brief Return-vector width; four matches the upstream HLSL initialization.
     */
    unsigned int vector_size_ = 4;

    /**
     * @brief Preserves TSampler::structReturnIndex without narrowing.
     */
    unsigned int struct_return_index_ = 15;

    /**
     * @brief GL_OES_EGL_image_external.
     */
    bool external_ = false;

    /**
     * @brief GL_EXT_YUV_target.
     */
    bool yuv_ = false;
};

}  // namespace GLSL

#endif
