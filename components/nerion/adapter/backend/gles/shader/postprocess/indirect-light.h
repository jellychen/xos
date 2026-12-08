/**
 * @file indirect-light.h
 * @brief GLES 3.0 resource bindings for the diffuse lighting stages.
 */

#ifndef NXR_ADAPTER_GLES_INDIRECT_LIGHT_SHADER_H
#define NXR_ADAPTER_GLES_INDIRECT_LIGHT_SHADER_H

#include "../../../../glsl-emissive-diffuse.h"
#include "../../../../glsl-screen-diffuse.h"
#include "../../../../glsl-screen-response.h"
#include "../../../../indirect-history-shading.h"

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Bind ES 3.0 float textures and uniforms to the shared diffuse trace.
 * @param stage Shader preprocessor definition for gather, filter or composite.
 * @return Fully assembled GLSL source for the selected stage.
 */
inline std::string GlesIndirectSource(const char* stage) {
    return std::string{"#version 300 es\n#define NXR_GLES\n"}
        .append(stage)
        .append(R"glsl(
precision highp float;
precision highp int;
uniform highp sampler2D inputImage;
uniform highp sampler2D depthImage;
uniform highp sampler2D normalImage;
uniform highp usampler2D responseImage;
uniform highp sampler2D emitterImage;
uniform highp sampler2D previousImage;
uniform mat4 worldToClip;
uniform mat4 clipToWorld;
uniform vec4 trace;
uniform vec4 resolve;
uniform vec2 filterAxis;
out vec4 outputColor;

#ifdef NXR_GI_GATHER
vec4 ReadEmitter(uint index) {
    return texelFetch(emitterImage, ivec2(int(index & 255u), int(index >> 8u)), 0);
}
#endif
)glsl")
        .append(glslScreenResponse).append(glslEmissiveDiffuse)
        .append(glslScreenDiffuse)
        .append(glslIndirectHistoryInputs)
        .append("#ifdef NXR_GI_TEMPORAL\n")
        .append(indirectHistoryKernel)
        .append("#endif\n")
        .append(glslIndirectHistoryMain);
}

}  // namespace XOS::Nerion::Detail
#endif
