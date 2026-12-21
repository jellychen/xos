/**
 * @file closure-program.h
 * @brief Translate weighted SVM branch programs for Metal forward shading.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_CLOSURE_PROGRAM_H
#define NXR_RENDER_ADAPTER_METAL_CLOSURE_PROGRAM_H

#include "program-emitter.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Emit the scalar evaluator used by a shared forward closure pipeline.
 * @return Fragment functions for unperturbed camera incidence, distance and UV masks.
 * @throws std::domain_error When an arithmetic opcode has no Metal translation.
 */
inline std::string MetalClosureProgram() {
    return R"msl(
struct NxrClosureImage {
    texture2d<float> image;
    sampler filter;
};

float NxrClosureWeight(constant float4* root, float4 entry,
                       const device NxrClosureImage* images, float2 uv,
                       float cosine, bool front, float travel, float3 cameraPosition, NxrGeometryFrame hitFields) {
    if (entry.w == 0.0f) {
        return entry.y;
    }
    float lanes[)msl" +
           std::to_string(ShaderProgram::kLanes) + R"msl(];
    float result = 0;
    for (uint i = 0; i < uint(entry.w); ++i) {
        const float4 row = root[uint(entry.z) + i];
        const uint flags = uint(row.x);
        const float a = (flags & 64u) ? lanes[uint(row.y)] : row.y;
        const float b = (flags & 128u) ? lanes[uint(row.z)] : row.z;
        const float c = (flags & 256u) ? lanes[uint(row.w)] : row.w;
        switch (flags & 63u) {
)msl" + EmitMetalCases() +
           R"msl(
        case 48: {
            const device NxrClosureImage& mask = images[uint(root[0].y) + uint(a)];
            result = mask.image.sample(mask.filter, uv).r;
            break;
        }
        default: return 0.0f;
        }
        if (flags & 512u) {
            result = saturate(result);
        }
        lanes[flags >> 10u] = result;
    }
    return result;
}
)msl";
}

}  // namespace XOS::Nerion::Detail

#endif
