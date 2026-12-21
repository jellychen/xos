/**
 * @file basic-maps.h
 * @brief Native Basic color with baked light, independent AO and alpha coverage.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_BASIC_MAPS_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_BASIC_MAPS_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Carry per-material factors and UV transforms outside the common fast-path constants.
 */
inline constexpr char kBasicMapConstants[] = R"hlsl(
cbuffer BasicMaps : register(b1) {
    float4 basicFactors;
    float4 basicModes;
    float4 basicAlphaX;
    float4 basicAlphaY;
    float4 basicLightX;
    float4 basicLightY;
    float4 basicAoX;
    float4 basicAoY;
#ifdef NXR_RENDER_BASIC_CUBE
    MaterialCubeRows basicCube;
    column_major float4x4 basicCubeModel;
    column_major float4x4 basicCubeNormal;
    float4 basicCubeEye;
    float4 basicCubeStrengthX;
    float4 basicCubeStrengthY;
#endif
};
)hlsl";

/**
 * @brief Evaluate independent maps and the normal scene color and coverage policy.
 */
inline constexpr char kBasicMapShader[] = R"hlsl(
Texture2D basicAlpha : register(t21);
Texture2D basicLight : register(t22);
Texture2D basicAo : register(t23);
SamplerState basicAlphaSampler : register(s3);
SamplerState basicLightSampler : register(s4);
SamplerState basicAoSampler : register(s5);
#ifdef NXR_RENDER_BASIC_CUBE
Texture2D basicCubeStrength : register(t24);
SamplerState basicCubeStrengthSampler : register(s6);
#endif

NXR_RENDER_COLOR_RESULT BasicMapsFragment(Varying input
#ifdef NXR_RENDER_BASIC_CUBE
                         , bool front : SV_IsFrontFace
#endif
                         ) NXR_RENDER_COLOR_SEMANTIC {
    const uint maps = uint(basicModes.x);
    float4 base = input.color;
    if ((maps & 1u) != 0u) {
        base *= image.Sample(materialSampler, input.uv);
    }
#ifdef NXR_RENDER_INSTANCED
    base.rgb *= input.instanceTint;
    base.a *= tint.a;
#else
    base *= tint;
#endif

    /*
     * The green alpha channel shares neither the color UV nor its sampler.
     * Opacity changes a blended mask's alpha while preserving its visible silhouette.
     */
    const float cutoff = basicFactors.z;
    const float opacity = basicFactors.w;
    const bool blend = basicModes.y > 0.0;
    float alpha = (maps & 16u) != 0u ? base.a : 1.0;
    if ((maps & 2u) != 0u) {
        alpha *= basicAlpha.Sample(basicAlphaSampler, input.basicExtra.xy).g;
    }
#ifdef NXR_RENDER_ALPHA_HASH
    const float threshold = AlphaHashThreshold(input.hashPosition);
    alpha *= opacity;
#else
    const float threshold = 0.0;
    if (cutoff == 0.0) {
        alpha *= opacity;
    }
#endif
    const float clipping = SceneClipCoverage(input.position);
    if (kAlphaToCoverage) {
        alpha = AlphaCoverage(alpha * clipping, cutoff);
        clip(alpha > 0.0 && alpha >= threshold ? 1.0 : -1.0);
#ifndef NXR_RENDER_ALPHA_HASH
        if (cutoff > 0.0) {
            alpha *= opacity;
        }
#endif
    } else {
        clip(alpha - max(cutoff, threshold));
#ifdef NXR_RENDER_ALPHA_HASH
        alpha = blend ? alpha : 1.0;
#else
        alpha = blend ? (cutoff > 0.0 ? opacity : alpha) : 1.0;
#endif
    }

    /*
     * Without a light map, Basic preserves surface RGB. A present map with
     * zero gain contributes zero light. AO changes irradiance only.
     */
    float3 irradiance = 1.0;
    if ((maps & 4u) != 0u) {
        irradiance = basicFactors.x != 0.0
            ? basicLight.Sample(basicLightSampler, input.basicExtra.zw).rgb * basicFactors.x
            : 0.0;
    }
    if ((maps & 8u) != 0u) {
        const float ao = basicAo.Sample(basicAoSampler, input.basicOcclusion).r;
        irradiance *= 1.0 + (ao - 1.0) * basicFactors.y;
    }
    float3 rgb = base.rgb * irradiance;
#ifdef NXR_RENDER_BASIC_CUBE
    /*
     * Basic interpolates the vertex ray, including both sides of a split
     * refraction. The optional strength map contributes only its red channel.
     */
    const int flags = int(basicCube.controls.w);
    const float winding = basicCubeNormal[3][3];
    const float facing = winding == 0.0 ? 1.0 : (front == (winding > 0.0) ? 1.0 : -1.0) * RasterYSign();
    const float3 direction = NxrBasicCubeLookup(input.cubeRay, input.cubeBack, facing, flags,
        basicCube.axisX.xyz, basicCube.axisY.xyz, basicCube.axisZ.xyz);
    const float3 cube = SampleMaterialCube(direction, (flags & 2) != 0);
    const float strength = (maps & 32u) != 0u
        ? basicCubeStrength.Sample(basicCubeStrengthSampler, input.cubeStrengthUv).r : 1.0;
    rgb = NxrBasicCubeBlend(rgb, cube, basicCube.controls.z, strength * basicCube.controls.x);
#endif
    const bool noFog = baseUvY.w > 0.0;
    if (kAlphaToCoverage) {
        return NXR_RENDER_COLOR_OUT(ScaleBlendSource(CoverageColor(rgb, alpha, input.position, input.eyeDepth, noFog)));
    }
    return NXR_RENDER_COLOR_OUT(ScaleBlendSource(ApplySceneFog(
        SceneOutput(float4(rgb * alpha, alpha)), input.position, input.eyeDepth, noFog)));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
