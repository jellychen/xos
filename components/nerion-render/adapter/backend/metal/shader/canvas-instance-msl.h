/**
 * @file canvas-instance-msl.h
 * @brief Packed rectangle instance uploaded by the Metal canvas pass.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_CANVAS_INSTANCE_MSL_H
#define NXR_RENDER_ADAPTER_METAL_CANVAS_INSTANCE_MSL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Packed rectangle instance uploaded by the Metal canvas pass.
 */
inline constexpr auto metalCanvasInstanceType = R"msl(
struct CanvasInstance {
    float4 bounds;
    float4 color;
};

)msl";

}  // namespace XOS::Nerion::Detail
#endif
