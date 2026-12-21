/**
 * @file fog-shading.h
 * @brief Vulkan fog shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_FOG_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_FOG_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate scene fog in the selected working or display space with premultiplied coverage.
 */
inline constexpr auto kVulkanFogShading = R"glsl(
struct NxrFogData {
    float4 color;
    float4 range;
    float4 depth;
};

float NxrFogVisibility(float4 rasterPosition, NxrFogData fog, bool disabled) {
    if (disabled || fog.color.w <= 0.0) {
        return 1.0;
    }
    // Perspective fragment W is the reciprocal of positive eye depth. Orthographic W
    // is constant, so use the corresponding inverse projection on the raster coordinate.
    float depth;
#ifdef NXR_RENDER_MULTISAMPLE_SRGB
    // Negative W marks a directly presented multisample target. Its camera height stays exact.
    if (fog.range.w < 0.0) {
        fog.range.w = -fog.range.w - 1.0;
    }
#endif
    if (fog.range.w > 0.0) {
        float y = rasterPosition.y;
#ifdef NXR_RENDER_FOG_BOTTOM_UP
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
#ifdef NXR_RENDER_MULTISAMPLE_SRGB
    if (fog.range.w < 0.0) {
        // This transfer takes straight RGB. The canvas blend path supplies unit coverage here.
        // Mix fog in display space and clamp when writing the sample.
        float3 linear = max(premultiplied.rgb, float3(0.0));
        if (fog.color.w == -1.0) {
            linear = clamp(NxrNeutral(linear * fog.depth.x), float3(0.0), float3(1.0));
        } else if (fog.color.w == -2.0) {
            linear = clamp(NxrAces(linear, fog.depth.x), float3(0.0), float3(1.0));
        }
        float3 toe = 12.92 * linear;
        /*
         * Match the r187 canvas exponent before quantization. Using the exact
         * reciprocal changes rounding near half-byte boundaries.
         */
        float3 shoulder = 1.055 * pow(linear, float3(0.41666)) - 0.055;
        premultiplied.rgb = mix(toe, shoulder, step(float3(0.0031308), linear));
    }
#endif
    premultiplied.rgb = mix(fog.color.rgb * premultiplied.a, premultiplied.rgb, visibility);
    return premultiplied;
}

// Encode straight RGB as sRGB before fixed-function source-over.
// Premultiplying first would apply the nonlinear curve to coverage as well as color.
float4 NxrUnlitFogged(float4 straight, NxrFogData fog, float visibility) {
#ifdef NXR_RENDER_MULTISAMPLE_SRGB
    if (fog.range.w < 0.0) {
        return NxrFogged(float4(straight.rgb, 1.0), fog, visibility) * straight.a;
    }
#endif
    return NxrFogged(float4(straight.rgb * straight.a, straight.a), fog, visibility);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_FOG_SHADING_H
