/**
 * @file scene-lighting-type.h
 * @brief Vulkan scene lighting type.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_SCENE_LIGHTING_TYPE_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_SCENE_LIGHTING_TYPE_H

namespace XOS::Nerion::Detail {

/**
 * @brief Mirror the CPU SceneLighting layout in the view constant block.
 */
inline constexpr auto kVulkanLitLightingType = R"glsl(
struct Lighting {
    NxrSceneRaster raster;
    float4 camera;
    float4 ambient;
    float4 environment;
    float4 lights[NXR_RENDER_MAX_LIGHTS];
    float4 energy[NXR_RENDER_MAX_LIGHTS];
    float4 cones[NXR_RENDER_MAX_LIGHTS];
    float4 lightDecay[NXR_RENDER_MAX_LIGHTS / 4];
    float4x4 worldToClip;
    float4 backdropUV;
    float4 eyeDirection;
    float4x4 worldToView;
    float4 diffuseGradient[3];
    float4 diffuseCurvature[5];
    float4 environmentBoxOrigin;
    float4 environmentBoxMinimum;
    float4 environmentBoxMaximum;
    float4 refractionMin[3];
    float4 refractionMax[3];
};
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_SCENE_LIGHTING_TYPE_H
