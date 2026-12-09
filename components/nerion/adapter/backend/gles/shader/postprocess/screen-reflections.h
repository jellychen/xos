/**
 * @file screen-reflections.h
 * @brief GLES texture bindings for the shared opaque screen-reflection shader.
 */

#ifndef NXR_ADAPTER_GLES_SCREEN_REFLECTIONS_SHADER_H
#define NXR_ADAPTER_GLES_SCREEN_REFLECTIONS_SHADER_H

#include "../../../../environment-box-shading.h"
#include "../../../../glsl-environment-radiance.h"
#include "../../../../glsl-screen-reflections.h"
#include "../../../../glsl-screen-response.h"
#include "../../../../reflection-history-shading.h"
#include "../../../../rough-reflection-sampling.h"
#include "../../../../world-reflection-shading.h"

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Assemble the GLSL ES 3.0 reflection program for native texture orientation.
 * @param composite Whether to reconstruct an atlas over the full-resolution scene.
 * @return Fragment source with camera uniforms and sampled texture inputs.
 */
[[nodiscard]] inline std::string GlesReflectionSource(bool composite = false) {
    constexpr auto inputs = R"glsl(
precision highp float;
precision highp int;
#define NXR_GLES
#define float2 vec2
#define float3 vec3
#define float4 vec4
uniform highp sampler2D sceneImage;
uniform highp sampler2D depthImage;
uniform highp sampler2D normalImage;
uniform highp usampler2D responseImage;
uniform highp sampler2D environmentImage;
uniform highp sampler2D previousImage;
uniform highp sampler2D emitterImage;
uniform mat4 worldToClip;
uniform mat4 clipToWorld;
uniform vec4 camera;
uniform vec4 environment;
uniform vec4 trace;
uniform vec4 weights;
uniform vec4 environmentBox[3];
uniform mat4 previousProjection;
uniform vec4 previousEyeWeight;
uniform vec4 eye;
uniform vec4 emitterBounds[2];
layout(location=0) out vec4 outputColor;

vec4 NxrReadReflectionEmitter(uint index) {
    return texelFetch(emitterImage, ivec2(int(index % 256u), int(index / 256u)), 0);
}
)glsl";
    return std::string{"#version 300 es\n"}
        .append(composite ? "#define NXR_SSR_COMPOSITE\n" : "")
        .append(inputs)
        .append(glslScreenResponse)
        .append(glslEnvironmentRadiance)
        .append(environmentBoxShading)
        .append(glslScreenReflectionTools)
        .append(glslReflectionHistoryInputs)
        .append(reflectionHistoryShading)
        .append(worldReflectionShading)
        .append(roughReflectionSampling)
        .append(glslScreenReflections);
}

}  // namespace XOS::Nerion::Detail
#endif
