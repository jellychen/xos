/**
 * @file mesh-varying-msl.h
 * @brief Position, texture coordinates and color passed to Metal fragments.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_MESH_VARYING_MSL_H
#define NXR_RENDER_ADAPTER_METAL_MESH_VARYING_MSL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Interpolated attributes for the Metal unlit mesh and fullscreen stages.
 */
inline constexpr auto metalVaryingType = R"msl(
struct Varying {
    float4 position [[position]];
    float2 uv;
    float4 vertexColor;
    float3 hashPosition;
};

)msl";

}  // namespace XOS::Nerion::Detail
#endif
