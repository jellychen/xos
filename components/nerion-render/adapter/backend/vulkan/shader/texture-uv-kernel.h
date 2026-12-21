/**
 * @file texture-uv-kernel.h
 * @brief Vulkan texture UV kernel.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_TEXTURE_UV_KERNEL_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_TEXTURE_UV_KERNEL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Select one interpolated UV and apply the binding's affine matrix.
 */
inline constexpr auto kVulkanTextureUv = R"glsl(
vec2 NxrTextureUv(vec4 uv01, vec4 uv23, vec4 rowX, vec4 rowY) {
    // A material slot selects one complete channel before scaling or translating it.
    float channel = rowX.w;
    if (channel < 0.0) {
        return uv01.xy;
    }
    vec2 uv = channel < 1.0 ? uv01.xy :
        channel < 2.0 ? uv01.zw : channel < 3.0 ? uv23.xy : uv23.zw;
    vec3 point = vec3(uv, 1.0);
    return vec2(dot(rowX.xyz, point), dot(rowY.xyz, point));
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_TEXTURE_UV_KERNEL_H
