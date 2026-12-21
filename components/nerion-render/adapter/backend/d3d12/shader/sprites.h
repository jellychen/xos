/**
 * @file sprites.h
 * @brief Native unlit sprites with independent base and alpha coordinates and depth policy.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_SPRITES_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_SPRITES_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Rasterize compositor-built billboard transforms using the existing mesh bindings.
 */
inline constexpr char kSpriteShader[] = R"hlsl(
cbuffer SpriteAlphaCoordinates : register(b1) {
    float4 spriteAlphaX;
    float4 spriteAlphaY;
};

Texture2D spriteAlpha : register(t21);
SamplerState spriteAlphaSampler : register(s3);

struct SpriteAlphaVarying {
    float4 position : SV_Position;
    float4 uv : TEXCOORD0;
    float eyeDepth : TEXCOORD7;
};

SpriteAlphaVarying SpriteAlphaVertex(float3 position : POSITION, float4 color : COLOR,
                                     float2 uv : TEXCOORD, float2 uv1 : TEXCOORD1,
                                     float2 uv2 : TEXCOORD2, float2 uv3 : TEXCOORD3,
                                     uint vertex : SV_VertexID) {
    const Varying base = MeshVertex(position, color, uv, uv1, uv2, uv3, vertex);
    SpriteAlphaVarying result;
    result.position = base.position;
    result.eyeDepth = base.eyeDepth;
    result.uv = float4(base.uv, TextureUv(float4(uv, uv1), float4(uv2, uv3),
                                            spriteAlphaX, spriteAlphaY));
    return result;
}

/*
 * Sample both textures before evaluating the cutout. The tinted alpha already
 * contains the material and parent opacity published by the scene planner.
 */
float4 SpriteColor(float4 color, float4 position, float eyeDepth) {
    const float clipCoverage = SceneClipCoverage(position);
    const float alpha = saturate(color.a);
    const bool noFog = baseUvY.w > 0.0;
    if (kAlphaToCoverage) {
        const float sampleAlpha = AlphaCoverage(alpha * clipCoverage, coverage.x);
        clip(sampleAlpha > 0.0 ? 1.0 : -1.0);
        return ScaleBlendSource(CoverageColor(color.rgb, sampleAlpha, position, eyeDepth, noFog));
    }
    if (coverage.x > 0.0) {
        clip(alpha - coverage.x);
    }
    const float storedAlpha = coverage.z > 0.0 ? alpha : 1.0;
    return ScaleBlendSource(ApplySceneFog(
        SceneOutput(float4(color.rgb * storedAlpha, storedAlpha)), position, eyeDepth, noFog));
}

NXR_RENDER_COLOR_RESULT SpriteFragment(Varying input) NXR_RENDER_COLOR_SEMANTIC {
    return NXR_RENDER_COLOR_OUT(SpriteColor(tint, input.position, input.eyeDepth));
}

NXR_RENDER_COLOR_RESULT SpriteMappedFragment(Varying input) NXR_RENDER_COLOR_SEMANTIC {
    return NXR_RENDER_COLOR_OUT(SpriteColor(tint * image.Sample(materialSampler, input.uv), input.position, input.eyeDepth));
}

NXR_RENDER_COLOR_RESULT SpriteAlphaFragment(SpriteAlphaVarying input) NXR_RENDER_COLOR_SEMANTIC {
    float4 color = tint;
    if (coverage.w > 0.0) {
        color *= image.Sample(materialSampler, input.uv.xy);
    }
    color.a *= spriteAlpha.Sample(spriteAlphaSampler, input.uv.zw).g;
    return NXR_RENDER_COLOR_OUT(SpriteColor(color, input.position, input.eyeDepth));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
