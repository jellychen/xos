/**
 * @file sprite-shading.h
 * @brief Vulkan sprite shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_SPRITE_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_SPRITE_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Add the sprite evaluator after the base/alpha texture bindings and fog routines.
 */
inline constexpr auto kVulkanSpriteShading = R"glsl(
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
 * @param rasterCoverage Smoothing state, premultiplication and plane opacity in XYZ.
 * @return Premultiplied linear color for the current view.
 */
float4 NxrSpriteColor(NXR_RENDER_BASE_ALPHA_PARAMETERS float4 tint, float2 uv, float2 alphaUv,
                      float4 raster, NxrFogData fog, int maps, float opacity, float cutoff,
                      bool transparent, float4 rasterCoverage) {
    if ((maps & 1) != 0) {
        tint *= NXR_RENDER_SAMPLE(baseMap, uv);
    }
    if ((maps & 8) != 0) {
        tint.a *= NXR_RENDER_SAMPLE(aoMap, alphaUv).g;
    }
    // Sampling comes first so surviving fragments use stable texture derivatives.
    float coverage = clamp(tint.a * opacity, 0.0, 1.0);
    if (rasterCoverage.x > 0.0) {
        float alpha = NxrAlphaCoverage((coverage) * rasterCoverage.z, cutoff);
        if (alpha == 0.0) {
            NXR_RENDER_DISCARD();
        }
        float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
        return NxrCoverageColor(float4(tint.rgb, alpha), fog, visibility, rasterCoverage.y > 0.0);
    }
    if (NXR_RENDER_ALPHA_TEST && coverage < cutoff) {
        NXR_RENDER_DISCARD();
    }
    float alpha = transparent ? coverage : 1.0;
    float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
    return NxrFogged(float4(tint.rgb * alpha, alpha), fog, visibility);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_SPRITE_SHADING_H
