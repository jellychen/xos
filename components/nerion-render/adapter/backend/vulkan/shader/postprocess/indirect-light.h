/**
 * @file indirect-light.h
 * @brief Vulkan descriptors for the shared diffuse lighting stages.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_INDIRECT_LIGHT_SHADER_H
#define NXR_RENDER_ADAPTER_VULKAN_INDIRECT_LIGHT_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Bind scene information and world-space geometry through a shared storage range.
 */
inline constexpr auto vulkanIndirectLight = R"glsl(#version 450
layout(set=0, binding=0) uniform sampler2D inputImage;
layout(set=0, binding=1) uniform sampler2D depthImage;
layout(set=0, binding=2) uniform sampler2D normalImage;
#ifdef NXR_RENDER_GI_TEMPORAL
layout(set=0, binding=3) uniform sampler2D previousImage;
#else
layout(set=0, binding=3) uniform usampler2D responseImage;
#endif
layout(std430, set=0, binding=4) readonly buffer IndirectData {
    mat4 worldToClip;
    mat4 clipToWorld;
    vec4 trace;
    vec4 resolve;
    vec4 records[];
};
layout(push_constant) uniform FilterDirection { vec2 filterAxis; };
layout(location=0) out vec4 outputColor;

#ifdef NXR_RENDER_GI_GATHER
vec4 ReadEmitter(uint index) {
    return records[index];
}
#endif
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
