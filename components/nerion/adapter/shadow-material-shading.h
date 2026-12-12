/**
 * @file shadow-material-shading.h
 * @brief Shared opacity and fog evaluation for meshes that display only shadows.
 */

#ifndef NXR_ADAPTER_SHADOW_MATERIAL_SHADING_H
#define NXR_ADAPTER_SHADOW_MATERIAL_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Shade a receiver using the product of visibility from the active shadow maps.
 * @details Append after the fog and shadow functions. Metal passes its lighting and atlas
 * resources explicitly. The GLSL backends use their uniform blocks directly.
 */
inline constexpr auto kShadowMaterialShading = R"shader(
#ifndef NXR_SHADOW_MATERIAL_PARAMETERS
#define NXR_SHADOW_MATERIAL_PARAMETERS
#define NXR_SHADOW_MATERIAL_ARGUMENTS
#endif

/**
 * @brief Combine the scene's shadow coverage with the receiver's color and opacity.
 * @param raster Fragment position for fog and stable shadow taps.
 * @param position Receiver position in world space.
 * @param normal Oriented world normal used by the atlas normal bias.
 * @param tint Receiver color in linear light.
 * @param opacity Receiver opacity before shadow coverage.
 * @param fogDisabled Whether this material is excluded from view fog.
 * @return Premultiplied receiver color and shadow coverage.
 */
float4 NxrShadowMaterialColor(NXR_SHADOW_MATERIAL_PARAMETERS float4 raster,
                              float3 position, float3 normal, float3 tint,
                              float opacity, bool fogDisabled) {
    float visibility = 1.0;
#ifdef NXR_RECEIVE_SHADOWS
    if (NXR_RECEIVE_SHADOWS) {
        // Match the atlas filter's pixel origin before taking any per-light samples.
        float2 pixel = raster.xy;
#ifdef NXR_SHADOW_MATERIAL_TOP_DOWN
        pixel.y = shadowData.raster.x - pixel.y;
#endif
        int count = min(int(lighting.camera.w), NXR_MAX_LIGHTS);
        for (int index = 0; index < count; ++index) {
            visibility *= NxrShadowVisibility(NXR_SHADOW_ARGUMENTS index, position, normal,
                                              lighting.lights[index].xyz, pixel);
        }
        /*
         * Rectangle slots grow backwards. Shadow-only receivers use the same
         * finite-light and environment filters as the forward material.
         */
        float areaCount = lighting.environment.w;
        int rectangles = int(areaCount < 0.0 ? -areaCount - 1.0 : areaCount);
        int keys = int(lighting.diffuseGradient[1].w);
        for (int offset = 0; offset < rectangles + keys; ++offset) {
            int slot = offset < rectangles ? NXR_MAX_LIGHTS - 1 - offset :
                int(lighting.camera.w) + offset - rectangles;
            if (shadowData.lights[slot].x > 0.0) {
                visibility *= NxrAreaVisibility(NXR_SHADOW_ARGUMENTS slot, position, normal);
            }
        }
    }
#endif
    float coverage = opacity * (1.0 - visibility);
    float fog = NxrFogVisibility(raster, lighting.raster.fog, fogDisabled);
    return NxrFogged(float4(tint * coverage, coverage), lighting.raster.fog, fog);
}
)shader";

}  // namespace XOS::Nerion::Detail
#endif
