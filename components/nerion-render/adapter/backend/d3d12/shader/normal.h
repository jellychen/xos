/**
 * @file normal.h
 * @brief D3D12 camera-space mesh normals for materials and screen-space guides.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_NORMAL_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_NORMAL_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Reuse the skinned forward vertex layout and encode material normals as premultiplied RGB.
 */
inline constexpr char kNormalShader[] = R"hlsl(
#ifdef NXR_RENDER_ALPHA_HASH
/*
 * Hash the original mesh position with tint, vertex alpha and opacity before evaluating
 * the normal map. The hash selects depth writers independently of the encoded normal.
 */
void ClipHashedNormal(LitVarying input, float clipCoverage) {
    const float alpha = tint.a * input.color.a * clipCoverage;
    const float cutoff = emission.w;
    const float coverageAlpha = kAlphaToCoverage ? AlphaCoverage(alpha, cutoff) : alpha;
    clip(coverageAlpha - AlphaHashThreshold(input.hashPosition));
    if (!kAlphaToCoverage) {
        clip(alpha - cutoff);
    }
}
#endif

/*
 * Normal materials resolve their encoded normal at full strength per covered sample.
 */
float4 EncodeViewNormal(float3 normal, float clipCoverage) {
    const float alpha = materialRaster.x * clipCoverage;
    const float3 encoded = Unit(mul(worldToView,float4(normal,0)).xyz)*0.5+0.5;
    const float storedAlpha = kAlphaToCoverage && rasterCoverage.y == 0.0 ? 1.0 : alpha;
    return ScaleBlendSource(float4(encoded * storedAlpha, alpha));
}

NXR_RENDER_COLOR_RESULT NormalFragment(LitVarying input, bool front : SV_IsFrontFace) NXR_RENDER_COLOR_SEMANTIC {
    const float clipCoverage = SceneClipCoverage(input.position);
#ifdef NXR_RENDER_ALPHA_HASH
    ClipHashedNormal(input, clipCoverage);
#endif
    const float face = LitFaceSign(front);
    return NXR_RENDER_COLOR_OUT(EncodeViewNormal(LitGeometricNormal(input, face, LitFlatNormal(input)), clipCoverage));
}

NXR_RENDER_COLOR_RESULT NormalMappedFragment(LitVarying input, bool front : SV_IsFrontFace) NXR_RENDER_COLOR_SEMANTIC {
    const float clipCoverage = SceneClipCoverage(input.position);
#ifdef NXR_RENDER_ALPHA_HASH
    ClipHashedNormal(input, clipCoverage);
#endif
    const float face = LitFaceSign(front);
    const float2 uv = MaterialUv(input,0);
    const float3 normal = LitGeometricNormal(input, face, LitFlatNormal(input));
    if (mapParameters.w == 2.0) {
        return NXR_RENDER_COLOR_OUT(EncodeViewNormal(BumpMappedNormal(input, normal, face, uv, image, materialSampler),
                                clipCoverage));
    }
    const float3 mapped = image.Sample(materialSampler,uv).xyz*2-1;
    return NXR_RENDER_COLOR_OUT(EncodeViewNormal(ApplyNormalMap(input,normal,face,uv,mapped), clipCoverage));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
