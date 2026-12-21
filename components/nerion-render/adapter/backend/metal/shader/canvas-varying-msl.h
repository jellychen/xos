/**
 * @file canvas-varying-msl.h
 * @brief Position and fill color interpolated by the Metal canvas shader.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_CANVAS_VARYING_MSL_H
#define NXR_RENDER_ADAPTER_METAL_CANVAS_VARYING_MSL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Position and fill color interpolated by the Metal canvas shader.
 */
inline constexpr auto metalCanvasVaryingType = R"msl(
struct CanvasVarying {
    float4 position [[position]];
    float4 color;
};

)msl";

}  // namespace XOS::Nerion::Detail
#endif
