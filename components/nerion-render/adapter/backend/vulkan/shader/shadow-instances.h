/**
 * @file shadow-instances.h
 * @brief Vulkan vertex stage for depth-only instanced shadow casters.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_SHADOW_INSTANCES_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_SHADOW_INSTANCES_H

namespace XOS::Nerion::Detail {

/**
 * @brief Read clip matrices and positional Morphs from the frame's existing storage buffer.
 */
inline constexpr auto vulkanShadowInstancesVertex = R"glsl(#version 450
layout(location=0) in vec3 position;
layout(std430,set=0,binding=0) readonly buffer InstanceGeometry { vec4 deltas[]; };
layout(std430,set=0,binding=1) readonly buffer ShadowInstances { uvec4 words[]; };
layout(push_constant) uniform ShadowBatch { uvec2 bases; };

void main() {
    uint base = bases.x + uint(gl_InstanceIndex) * 5u;
    mat4 transform = mat4(uintBitsToFloat(words[base]), uintBitsToFloat(words[base + 1u]),
                          uintBitsToFloat(words[base + 2u]), uintBitsToFloat(words[base + 3u]));
    uvec2 morph = words[base + 4u].xy;
    vec3 displaced = position;
    for (uint i = 0u; i < morph.y; ++i) {
        uvec4 record = words[bases.y + morph.x + i];
        displaced += deltas[record.x + uint(gl_VertexIndex)].xyz * uintBitsToFloat(record.w);
    }
    gl_Position = transform * vec4(displaced, 1.0);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
