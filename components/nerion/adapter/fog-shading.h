/**
 * @file fog-shading.h
 * @brief Shared GLSL and MSL functions for depth fog on covered scene fragments.
 */

#ifndef NXR_ADAPTER_FOG_SHADING_H
#define NXR_ADAPTER_FOG_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate scene fog with shared linear-color and premultiplied-alpha semantics.
 */
inline constexpr auto fogShading = R"shader(
struct NxrFogData {
    float4 color;
    float4 range;
    float4 depth;
};

float NxrFogVisibility(float4 rasterPosition, NxrFogData fog, bool disabled) {
    if (disabled || fog.color.w == 0.0) {
        return 1.0;
    }
    // Perspective fragment W is the reciprocal of positive eye depth. Orthographic W
    // is constant, so use the corresponding inverse projection on the raster coordinate.
    float depth;
    if (fog.range.w > 0.0) {
        float y = rasterPosition.y;
#ifdef NXR_FOG_BOTTOM_UP
        y = fog.range.w - y;
#endif
        depth = dot(fog.depth, float4(rasterPosition.x, y, rasterPosition.z, 1.0));
    } else {
        depth = 1.0 / rasterPosition.w;
    }
    if (fog.color.w == 2.0) {
        float scaled = fog.range.z * depth;
        return exp(-scaled * scaled);
    }
    return 1.0 - smoothstep(fog.range.x, fog.range.y, depth);
}

float4 NxrFogged(float4 premultiplied, NxrFogData fog, float visibility) {
    premultiplied.rgb = mix(fog.color.rgb * premultiplied.a, premultiplied.rgb, visibility);
    return premultiplied;
}
)shader";

}  // namespace XOS::Nerion::Detail
#endif
