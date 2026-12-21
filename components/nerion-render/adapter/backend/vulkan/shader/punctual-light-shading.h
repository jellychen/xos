/**
 * @file punctual-light-shading.h
 * @brief Vulkan punctual light shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_PUNCTUAL_LIGHT_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_PUNCTUAL_LIGHT_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate directional, point and spot lights from the packed SceneLighting fields.
 */
inline constexpr auto kVulkanPunctualLightShading = R"glsl(
struct NxrPunctualSample {
    float3 direction;
    float attenuation;
};

NxrPunctualSample NxrEvaluatePunctualLight(
    float3 position, float4 light, float4 cone, float innerCos, float decay) {
    NxrPunctualSample result;
    result.direction = light.xyz;
    result.attenuation = 1.0;
    if (light.w < 0.0) {
        // A directional light has a pre-normalized vector and no distance attenuation.
        return result;
    }

    float3 separation = light.xyz - position;
    float squaredDistance = dot(separation, separation);
    result.direction = separation * rsqrt(max(squaredDistance, 1e-20));

    // Eliminate samples outside either support window before evaluating a custom exponent.
    float rangeWeight = 1.0;
    if (light.w > 0.0) {
        float ratioSquared = squaredDistance / (light.w * light.w);
        float edge = clamp(1.0 - ratioSquared * ratioSquared, 0.0, 1.0);
        rangeWeight = edge * edge;
    }
    float coneWeight = 1.0;
    if (innerCos > 0.0) {
        float alignment = dot(cone.xyz, -result.direction);
        // An equal cone and penumbra angle means a step edge, avoiding equal smoothstep bounds.
        coneWeight = innerCos > cone.w
            ? smoothstep(cone.w, innerCos, alignment) : step(cone.w, alignment);
    }
    if (rangeWeight <= 0.0 || coneWeight <= 0.0) {
        result.attenuation = 0.0;
        return result;
    }

    // The default path needs only the dot product. Squared distance also removes the
    // square root for authored exponents, and zero has a constant denominator.
    float distancePower = squaredDistance;
    if (decay != 2.0) {
        distancePower = decay == 0.0 ? 1.0 : pow(max(squaredDistance, 1e-20), 0.5 * decay);
    }
    result.attenuation = (1.0 / max(distancePower, 0.01)) * rangeWeight * coneWeight;
    return result;
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_PUNCTUAL_LIGHT_SHADING_H
