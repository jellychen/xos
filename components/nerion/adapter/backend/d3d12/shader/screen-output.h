/**
 * @file screen-output.h
 * @brief Select the additional camera attachment outputs for opaque scene lighting.
 */

#ifndef NXR_ADAPTER_D3D12_SHADER_SCREEN_OUTPUT_H
#define NXR_ADAPTER_D3D12_SHADER_SCREEN_OUTPUT_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Select scene color alone or color with the material's world-space guides.
 */
inline constexpr char kScreenOutputShader[] = R"hlsl(
#if defined(NXR_AO_GUIDE) || defined(NXR_GI_GUIDE) || defined(NXR_SSR_GUIDE)
struct NxrScreenColor {
    float4 color : SV_Target0;
    float4 surface : SV_Target1;
#ifdef NXR_SSR_GUIDE
    float4 specular : SV_Target2;
#endif
#if defined(NXR_GI_GUIDE) && defined(NXR_SSR_GUIDE)
    float4 diffuse : SV_Target3;
#elif defined(NXR_GI_GUIDE)
    float4 diffuse : SV_Target2;
#endif
#if defined(NXR_AO_GUIDE) && defined(NXR_GI_GUIDE) && defined(NXR_SSR_GUIDE)
    float4 ambient : SV_Target4;
#elif defined(NXR_AO_GUIDE) && (defined(NXR_GI_GUIDE) || defined(NXR_SSR_GUIDE))
    float4 ambient : SV_Target3;
#elif defined(NXR_AO_GUIDE)
    float4 ambient : SV_Target2;
#endif
};

NxrScreenColor NxrScreenColorOutput(
    float4 color, float4 surface, float3 ambient, float3 diffuse, float3 specular) {
    NxrScreenColor result;
    result.color = color;
    result.surface = surface;
#ifdef NXR_AO_GUIDE
    result.ambient = float4(ambient, 1.0);
#endif
#ifdef NXR_GI_GUIDE
    result.diffuse = float4(diffuse, 1.0);
#endif
#ifdef NXR_SSR_GUIDE
    result.specular = float4(specular, 1.0);
#endif
    return result;
}

NxrScreenColor NxrUnlitScreenColor(float4 color) {
    /*
     * An unlit occluder still replaces the outputs at its visible pixels.
     * Empty guides keep it out of the receiving set during the resolve.
     */
    return NxrScreenColorOutput(color, float4(0.0, 0.0, 0.0, 1.0), 0.0, 0.0, 0.0);
}

#define NXR_COLOR_RESULT NxrScreenColor
#define NXR_COLOR_SEMANTIC
#define NXR_COLOR_OUT(color) NxrUnlitScreenColor(color)
#define NXR_GUIDE_PARAMETERS , out float4 guide, out float3 ambient, out float3 diffuseGuide, out float3 specularGuide
#define NXR_GUIDE_ARGUMENTS , guide, ambient, diffuseGuide, specularGuide
#define NXR_GUIDE_LOCALS float4 guide; float3 ambient; float3 diffuseGuide; float3 specularGuide;
#define NXR_GUIDE_OUT(color) NxrScreenColorOutput(color, guide, ambient, diffuseGuide, specularGuide)
#else
#define NXR_COLOR_RESULT float4
#define NXR_COLOR_SEMANTIC : SV_Target
#define NXR_COLOR_OUT(color) (color)
#define NXR_GUIDE_PARAMETERS
#define NXR_GUIDE_ARGUMENTS
#define NXR_GUIDE_LOCALS
#define NXR_GUIDE_OUT(color) (color)
#endif
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
