/**
 * @file screen-reflections.h
 * @brief Vulkan sampled resources for the opaque screen-reflection pass.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_SCREEN_REFLECTIONS_SHADER_H
#define NXR_RENDER_ADAPTER_VULKAN_SCREEN_REFLECTIONS_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Bind the opaque mip pyramid, native depth, material guides, environment and projection.
 */
inline constexpr auto vulkanScreenReflections = R"glsl(#version 450
#define float2 vec2
#define float3 vec3
#define float4 vec4
layout(set=0, binding=0) uniform sampler2D sceneImage;
layout(set=0, binding=1) uniform sampler2D depthImage;
layout(set=0, binding=2) uniform sampler2D normalImage;
layout(set=0, binding=3) uniform usampler2D responseImage;
layout(set=0, binding=4) uniform sampler2D environmentImage;
layout(std430, set=0, binding=5) readonly buffer ReflectionData {
    mat4 worldToClip;
    mat4 clipToWorld;
    vec4 camera;
    vec4 environment;
    vec4 trace;
    vec4 weights;
    vec4 environmentBox[3];
    mat4 previousProjection;
    vec4 previousEyeWeight;
    vec4 eye;
    vec4 emitterBounds[2];
    vec4 emitterRecords[];
};
layout(set=0, binding=6) uniform sampler2D previousImage;
layout(location=0) out vec4 outputColor;

vec4 NxrReadReflectionEmitter(uint index) {
    return emitterRecords[index];
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
