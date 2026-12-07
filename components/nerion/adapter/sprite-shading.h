/**
 * @file sprite-shading.h
 * @brief Shared color, coverage and fog for the three native sprite paths.
 */

#ifndef NXR_ADAPTER_SPRITE_SHADING_H
#define NXR_ADAPTER_SPRITE_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Add the sprite evaluator after the base/alpha texture bindings and fog routines.
 */
inline constexpr auto kSpriteShading = R"shader(
/**
 * @brief Resolve a sprite texel and convert its coverage to premultiplied color.
 * @param tint Linear sprite tint and tint alpha.
 * @param uv Base map coordinates.
 * @param alphaUv Independently transformed alpha map coordinates.
 * @param raster Fragment position used to evaluate scene fog.
 * @param fog Scene fog parameters for this view.
 * @param maps Packed presence and fog flags from the draw.
 * @param opacity Combined material and inherited opacity.
 * @param cutoff Minimum authored alpha, or zero to disable masking.
 * @param transparent Whether to preserve texture coverage for blending.
 * @return Premultiplied linear color for the current view.
 */
float4 NxrSpriteColor(NXR_BASE_ALPHA_PARAMETERS float4 tint, float2 uv, float2 alphaUv,
                      float4 raster, NxrFogData fog, int maps, float opacity, float cutoff,
                      bool transparent) {
    if ((maps & 1) != 0) {
        tint *= NXR_SAMPLE(baseMap, uv);
    }
    if ((maps & 8) != 0) {
        tint.a *= NXR_SAMPLE(aoMap, alphaUv).g;
    }
    // Sampling comes first so surviving fragments use stable texture derivatives.
    float coverage = clamp(tint.a * opacity, 0.0, 1.0);
    if (NXR_ALPHA_TEST && coverage < cutoff) {
        NXR_DISCARD();
    }
    float alpha = transparent ? coverage : 1.0;
    float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
    return NxrFogged(float4(tint.rgb * alpha, alpha), fog, visibility);
}
)shader";

}  // namespace XOS::Nerion::Detail
#endif
