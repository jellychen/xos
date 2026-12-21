/**
 * @file screen-response-kernel.h
 * @brief Vulkan screen response kernel.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_SCREEN_RESPONSE_KERNEL_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_SCREEN_RESPONSE_KERNEL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Retain half-float HDR ambient and specular terms and byte diffuse response in one target.
 */
inline constexpr auto kVulkanScreenResponse = R"glsl(
uvec4 NxrPackScreenResponse(vec3 ambient, vec3 diffuse, vec3 specular) {
    // The diffuse response used an RGBA8 attachment before packing. Preserve its quantization.
    uvec3 bytes = uvec3(roundEven(clamp(diffuse, 0.0, 1.0) * 255.0));
    return uvec4(packHalf2x16(ambient.rg), packHalf2x16(vec2(ambient.b, specular.r)),
                 packHalf2x16(specular.gb), bytes.r | (bytes.g << 8u) | (bytes.b << 16u));
}

vec3 NxrScreenAmbient(uvec4 response) {
    return vec3(unpackHalf2x16(response.x), unpackHalf2x16(response.y).x);
}

vec3 NxrScreenSpecular(uvec4 response) {
    return vec3(unpackHalf2x16(response.y).y, unpackHalf2x16(response.z));
}

vec3 NxrScreenDiffuse(uvec4 response) {
    return vec3(uvec3(response.w, response.w >> 8u, response.w >> 16u) & 255u) * (1.0 / 255.0);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_SCREEN_RESPONSE_KERNEL_H
