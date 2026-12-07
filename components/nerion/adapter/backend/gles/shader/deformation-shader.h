/**
 * @file deformation-shader.h
 * @brief GLES vertex-stage inputs shared by basic, lit and depth-only mesh programs.
 */

#ifndef NXR_ADAPTER_GLES_DEFORMATION_SHADER_H
#define NXR_ADAPTER_GLES_DEFORMATION_SHADER_H

#include "../../../../scene/morph-weights.h"
#include "../../../../scene/skin.h"

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Share the packed morph texture and per-draw influence block across vertex programs.
 */
inline std::string GlesMorphSource() {
    return "#define NXR_MORPH_CAPACITY " + std::to_string(MorphWeights::capacity_) +
           R"glsl(
precision highp int;
layout(std140) uniform MorphWeights { uvec4 morphEntries[NXR_MORPH_CAPACITY]; };
uniform int morphCount;
uniform highp sampler2D morphDeltas;

vec4 NxrMorphDelta(uint offset, uint width, uint vertex) {
    if (offset == 0xffffffffu) {
        return vec4(0.0);
    }
    uint index = offset + vertex;
    return texelFetch(morphDeltas, ivec2(index % width, index / width), 0);
}
)glsl";
}

/**
 * @brief Add mesh deltas before multiplying the animated skin matrix.
 */
inline std::string GlesDeformationSource() {
    return GlesMorphSource() + "#define NXR_JOINT_CAPACITY " + std::to_string(Skin::capacity_) +
           R"glsl(
layout(location=4) in vec4 joints;
layout(location=5) in vec4 weights;
layout(std140) uniform JointPalette { mat4 jointMatrices[NXR_JOINT_CAPACITY]; };
uniform bool skinned;

mat4 NxrSkinMatrix() {
    ivec4 i = ivec4(joints);
    return jointMatrices[i.x] * weights.x + jointMatrices[i.y] * weights.y
         + jointMatrices[i.z] * weights.z + jointMatrices[i.w] * weights.w;
}

void NxrApplyMorph(inout vec3 p, inout vec3 n, inout vec3 t) {
    if (morphCount == 0) {
        return;
    }
    uint width = uint(textureSize(morphDeltas, 0).x);
    for (int k = 0; k < morphCount; ++k) {
        uvec4 entry = morphEntries[k];
        float weight = uintBitsToFloat(entry.w);
        p += NxrMorphDelta(entry.x, width, uint(gl_VertexID)).xyz * weight;
        n += NxrMorphDelta(entry.y, width, uint(gl_VertexID)).xyz * weight;
        t += NxrMorphDelta(entry.z, width, uint(gl_VertexID)).xyz * weight;
    }
}
)glsl";
}

}  // namespace XOS::Nerion::Detail
#endif
