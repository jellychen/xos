/**
 * @file environment-shadow-shading.h
 * @brief Vulkan environment shadow shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_ENVIRONMENT_SHADOW_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_ENVIRONMENT_SHADOW_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Account for blocked HDR energy without adding an extra direct light.
 * @details The prefilter already contains each source. Estimate its contribution
 * with the same cosine and GGX kernels and remove only the occluded fraction.
 */
inline constexpr auto kVulkanEnvironmentShadowShading = R"glsl(
#ifdef NXR_RENDER_SHADOW_PARAMETERS
void NxrEnvironmentVisibility(
    NXR_RENDER_AREA_VIEW NXR_RENDER_AREA_SHADOW_PARAMETERS int count, float3 position,
    float3 normal, float3 ray, float roughness,
    NXR_RENDER_AREA_ACCUMULATOR irradiance, NXR_RENDER_AREA_ACCUMULATOR radiance) {
    int first = int(NXR_RENDER_AREA_VIEW_MEMBER(camera).w);
    float3 fill = NXR_RENDER_AREA_VIEW_MEMBER(cones)[first].rgb;
    float alpha = roughness * roughness;
    float3 missingDiffuse = float3(0.0, 0.0, 0.0);
    float3 missingSpecular = missingDiffuse;
    /*
     * Only compact emitters with a reserved depth tile enter this loop.
     * The sky background, explicit lights and emissive terms stay untouched.
     */
    for (int i = 0; i < count; ++i) {
        int index = first + i;
        float4 source = NXR_RENDER_AREA_VIEW_MEMBER(lights)[index];
        float cosine = dot(normal, source.xyz);
        float alignment = dot(ray, source.xyz);
        if (max(cosine, alignment) <= 0.0) {
            continue;
        }
        float blocked = 1.0 - NxrAreaVisibility(NXR_RENDER_SHADOW_ARGUMENTS index, position, receiverNormal);
        float3 lost = NXR_RENDER_AREA_VIEW_MEMBER(energy)[index].rgb * blocked;
        missingDiffuse += lost * max(cosine, 0.0);
        /*
         * For a view aligned to the prefilter axis the GGX half-angle
         * cosine squared is (1 + alignment) / 2. Broaden its footprint by
         * the disk radius and approach the cosine kernel at full roughness.
         */
        float width = clamp(alpha * alpha + 0.25 * source.w * source.w, 0.000001, 1.0);
        float denominator = 1.0 + width - (1.0 - width) * min(alignment, 1.0);
        float weight = width * (1.0 + 3.0 * width) / (denominator * denominator);
        missingSpecular += lost * (max(alignment, 0.0) * weight);
    }
    /*
     * The filtered atlas is authoritative. A finite disk fit may overestimate
     * a channel, particularly at a mirror highlight. Never emit negative light.
     */
    float3 floorValue = float3(1e-6, 1e-6, 1e-6);
    float3 diffuseFraction = missingDiffuse / max(missingDiffuse + fill, floorValue);
    float3 specularFraction = missingSpecular / max(missingSpecular + fill, floorValue);
    irradiance -= min(irradiance * diffuseFraction, missingDiffuse);
    radiance -= min(radiance * specularFraction, missingSpecular);
}
#endif
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_ENVIRONMENT_SHADOW_SHADING_H
