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

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Assemble the GLSL ES 3.0 reflection program for native texture orientation.
 * @return Fragment source with camera uniforms and sampled texture inputs.
 */
[[nodiscard]] inline std::string GlesReflectionSource() {
    constexpr auto inputs = R"glsl(#version 300 es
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
uniform mat4 worldToClip;
uniform mat4 clipToWorld;
uniform vec4 camera;
uniform vec4 environment;
uniform vec4 trace;
uniform vec4 weights;
uniform vec4 environmentBox[3];
layout(location=0) out vec4 outputColor;
)glsl";
    return std::string{inputs}
        .append(glslScreenResponse)
        .append(glslEnvironmentRadiance)
        .append(environmentBoxShading)
        .append(glslScreenReflections);
}

}  // namespace XOS::Nerion::Detail
#endif
