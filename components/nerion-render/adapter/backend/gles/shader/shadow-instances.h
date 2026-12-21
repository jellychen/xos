/**
 * @file shadow-instances.h
 * @brief Depth-only vertex transformation for batches of independent Morph casters.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_SHADOW_INSTANCES_H
#define NXR_RENDER_ADAPTER_GLES_SHADOW_INSTANCES_H

#include "../../../shadow-instance.h"
#include "deformation-shader.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Build the compact GLES vertex shader using the existing immutable Morph delta atlas.
 * @return Shader source for an opaque instanced depth draw.
 */
[[nodiscard]] inline std::string GlesShadowInstancesVertex() {
    return "#version 300 es\n" + GlesMorphSource() + "#define NXR_RENDER_SHADOW_INSTANCE_COUNT " +
           std::to_string(ShadowInstance::capacity_) + R"glsl(
layout(location=0) in vec3 position;
struct NxrShadowInstance {
    mat4 transform;
    uvec4 morph;
};
layout(std140) uniform ShadowInstances {
    NxrShadowInstance placements[NXR_RENDER_SHADOW_INSTANCE_COUNT];
};
void main() {
    NxrShadowInstance item = placements[gl_InstanceID];
    vec3 displaced = position;
    uint width = uint(textureSize(morphDeltas, 0).x);
    for (uint i = 0u; i < item.morph.y; ++i) {
        uvec4 record = morphEntries[item.morph.x + i];
        displaced += NxrMorphDelta(record.x, width, uint(gl_VertexID)).xyz * uintBitsToFloat(record.w);
    }
    gl_Position = item.transform * vec4(displaced, 1.0);
    gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;
}
)glsl";
}

}  // namespace XOS::Nerion::Detail
#endif
