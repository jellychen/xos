/**
 * @file shadow-material-shading.h
 * @brief Metal shadow material shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_SHADOW_MATERIAL_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_SHADOW_MATERIAL_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Shade a shadow-only receiver with the product of the active lights' visibility.
 */
inline constexpr auto kMetalShadowMaterialShading = R"metal(
/**
 * @brief Combine the scene's shadow coverage with the receiver's color and opacity.
 * @param lighting View lighting constants.
 * @param shadowData Atlas layout and light transforms for this view.
 * @param shadowMap Depth texture bound to the fragment stage.
 * @param raster Fragment position for fog and stable shadow taps.
 * @param position Receiver position in world space.
 * @param normal Oriented world normal used by the atlas normal bias.
 * @param tint Receiver color in linear light.
 * @param opacity Receiver opacity before shadow coverage.
 * @param fogDisabled Whether this material is excluded from view fog.
 * @return Premultiplied receiver color and shadow coverage.
 */
float4 NxrShadowMaterialColor(constant Lighting& lighting, constant ShadowData& shadowData,
                              depth2d<float> shadowMap, float4 raster,
                              float3 position, float3 normal, float3 tint,
                              float opacity, bool fogDisabled) {
    float visibility = 1.0;
#ifdef NXR_RENDER_RECEIVE_SHADOWS
    if (NXR_RENDER_RECEIVE_SHADOWS) {
        float2 pixel = raster.xy;
        /*
         * The atlas filter uses a bottom-left pixel origin for its stable tap pattern.
         */
        pixel.y = shadowData.raster.x - pixel.y;
        int count = min(int(lighting.camera.w), NXR_RENDER_MAX_LIGHTS);
        for (int index = 0; index < count; ++index) {
            visibility *= NxrShadowVisibility(
                shadowData, shadowMap, index, position, normal, lighting.lights[index].xyz, pixel);
        }
        /*
         * Rectangle slots grow backwards. Shadow-only receivers use the same
         * finite-light and environment filters as the forward material.
         */
        float areaCount = lighting.environment.w;
        int rectangles = int(areaCount < 0.0 ? -areaCount - 1.0 : areaCount);
        int keys = int(lighting.diffuseGradient[1].w);
        for (int offset = 0; offset < rectangles + keys; ++offset) {
            int slot = offset < rectangles ? NXR_RENDER_MAX_LIGHTS - 1 - offset :
                int(lighting.camera.w) + offset - rectangles;
            if (shadowData.lights[slot].x > 0.0) {
                visibility *= NxrAreaVisibility(shadowData, shadowMap, slot, position, normal);
            }
        }
    }
#endif
    float coverage = opacity * (1.0 - visibility);
    float fog = NxrFogVisibility(raster, lighting.raster.fog, fogDisabled);
    return NxrFogged(float4(tint * coverage, coverage), lighting.raster.fog, fog);
}
)metal";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_SHADOW_MATERIAL_SHADING_H
