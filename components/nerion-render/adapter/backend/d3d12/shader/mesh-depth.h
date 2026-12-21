/**
 * @file mesh-depth.h
 * @brief Native depth vertices and packed camera depth or shadow coverage fragments.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_MESH_DEPTH_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_MESH_DEPTH_H

#include "depth-material-shading.h"

#include <string>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Reuse the depth encoding and connect it to the native alpha and height tables.
 * @param source HLSL already declaring the mesh inputs, transforms and raster policy.
 */
inline void AppendMeshDepthShader(std::string& source) {
    source.append(R"hlsl(
cbuffer MeshDepthParameters : register(b1) {
    float4 depthPacking;
    float4 depthHeight;
    float4 depthAlphaX;
    float4 depthAlphaY;
    float4 depthHeightX;
    float4 depthHeightY;
};

Texture2D depthAlphaMap : register(t21);
SamplerState depthAlphaSampler : register(s3);

float4 NxrDepthSample_baseMap(float2 uv) { return image.Sample(materialSampler, uv); }
float4 NxrDepthSample_aoMap(float2 uv) { return depthAlphaMap.Sample(depthAlphaSampler, uv); }
#define NXR_RENDER_SAMPLE(map,uv) NxrDepthSample_##map(uv)
#define fract frac
)hlsl");
    source.append(kD3D12DepthMaterialShading).append(R"hlsl(
#undef fract
#undef NXR_RENDER_SAMPLE

struct MeshDepthVarying {
    float4 position : SV_Position;
    float4 uv : TEXCOORD0;
    float2 clipZW : TEXCOORD1;
    float alpha : COLOR0;
};

/*
 * Height offsets follow the deformed normal in local space. Keep the resulting clip Z/W
 * separate from SV_Position so a rasterizer bias changes testing, not the encoded payload.
 */
MeshDepthVarying MeshDepthVertex(float3 position : POSITION, float4 color : COLOR,
                                float2 uv : TEXCOORD, float2 uv1 : TEXCOORD1,
                                float2 uv2 : TEXCOORD2, float2 uv3 : TEXCOORD3,
                                float3 normal : NORMAL, uint vertex : SV_VertexID
#ifdef NXR_RENDER_INSTANCED
                                , uint instance : SV_InstanceID
#endif
                                ) {
    color = coverage.y > 0.0 ? color : 1.0;
    float3 tangent = 0.0;
#ifdef NXR_RENDER_INSTANCED
    const bool compact = coverage.z != 0.0;
    const uint offset = InstanceOffset(instance, compact);
#ifdef NXR_RENDER_DEFORM
    const uint2 morph = InstanceMorph(offset, compact);
    MorphVertex(vertex, morph.x, morph.y, position, normal, tangent, color);
#endif
#elif defined(NXR_RENDER_DEFORM)
    Deform(vertex, coverage.zw, position, normal, tangent, color);
#endif
    const float4 uv01 = float4(uv, uv1);
    const float4 uv23 = float4(uv2, uv3);
#ifdef NXR_RENDER_MESH_DISPLACEMENT
    const float2 heightUv = TextureUv(uv01, uv23, depthHeightX, depthHeightY);
    position = DisplaceVertex(position, normal, heightUv, depthHeight.xy);
#endif
    MeshDepthVarying result;
#ifdef NXR_RENDER_INSTANCED
    result.position = InstanceClip(offset, compact, float4(position, 1),
                                   float3(transform[0][0], transform[1][0], transform[2][0]));
#else
    result.position = mul(transform, float4(position, 1));
#endif
    result.clipZW = result.position.zw;
    result.uv = float4(TextureUv(uv01, uv23, baseUvX, baseUvY),
                       TextureUv(uv01, uv23, depthAlphaX, depthAlphaY));
    result.alpha = color.a;
    return result;
}

NXR_RENDER_COLOR_RESULT MeshDepthFragment(MeshDepthVarying input) NXR_RENDER_COLOR_SEMANTIC {
    SceneClipCoverage(input.position);
    clip(depthPacking.y - depthPacking.z);
    return NXR_RENDER_COLOR_OUT(ScaleBlendSource(NxrDepthMaterialColor(input.clipZW, int(depthPacking.x), depthPacking.y)));
}

NXR_RENDER_COLOR_RESULT MeshDepthMappedFragment(MeshDepthVarying input) NXR_RENDER_COLOR_SEMANTIC {
    SceneClipCoverage(input.position);
    const bool covers = NxrDepthMaterialCovers(input.uv.xy, input.uv.zw, int(depthPacking.w),
                                               depthPacking.y, depthPacking.z);
    clip(covers ? 1.0 : -1.0);
    return NXR_RENDER_COLOR_OUT(ScaleBlendSource(NxrDepthMaterialColor(input.clipZW, int(depthPacking.x), depthPacking.y)));
}

/*
 * Light depth uses authored vertex alpha and the light face's projected local planes.
 */
void DisplacedShadowFragment(MeshDepthVarying input) {
    ClipShadowMesh(input.position);
    if (depthPacking.x > 0.0) {
        const int maps = int(depthPacking.w);
        float alpha = depthPacking.y * input.alpha;
        if ((maps & 1) != 0) alpha *= image.Sample(materialSampler, input.uv.xy).a;
        if ((maps & 8) != 0) alpha *= depthAlphaMap.Sample(depthAlphaSampler, input.uv.zw).g;
        clip(alpha - depthPacking.z);
    }
}
)hlsl");
}

}  // namespace XOS::Nerion::Detail::D3D
#endif
