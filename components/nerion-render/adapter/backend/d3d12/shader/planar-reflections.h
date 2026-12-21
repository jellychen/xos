/**
 * @file planar-reflections.h
 * @brief Project native reflected attachments onto the receiving mesh.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_PLANAR_REFLECTIONS_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_PLANAR_REFLECTIONS_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Sample reflected color and optionally reconstruct height from oblique clip depth.
 */
inline constexpr char kPlanarReflectionShader[] = R"hlsl(
cbuffer PlanarReflection : register(b1) {
    float4 mirrorProjection;
    float4 mirrorHeight;
    float4 mirrorDivisor;
    float4 mirrorFade;
};

Texture2D<float> mirrorDepth : register(t24);

/*
 * The reflected camera reverses the horizontal basis. Both the capture and
 * the receiving raster use top-down Y, including when the View is cropped.
 */
float2 PlanarMirrorUv(float2 position) {
    const float2 source = position * mirrorProjection.xy - mirrorProjection.zw;
    return float2(1.0 - source.x, source.y);
}

/*
 * Overlay the tint in linear color, then premultiply for the View compositor.
 */
float4 PlanarMirrorColor(float2 uv) {
    const float3 reflected = image.Sample(linearClamp, uv).rgb;
    const float3 overlaid = lerp(2.0 * reflected * tint.rgb,
        1.0 - 2.0 * (1.0 - reflected) * (1.0 - tint.rgb), step(0.5, reflected));
    return float4(overlaid * tint.a, tint.a);
}

NXR_RENDER_COLOR_RESULT PlanarMirrorFragment(Varying input) NXR_RENDER_COLOR_SEMANTIC {
    SceneClipCoverage(input.position);
    return NXR_RENDER_COLOR_OUT(ScaleBlendSource(PlanarMirrorColor(PlanarMirrorUv(input.position.xy))));
}

NXR_RENDER_COLOR_RESULT DepthMirrorFragment(Varying input) NXR_RENDER_COLOR_SEMANTIC {
    SceneClipCoverage(input.position);
    const float2 uv = PlanarMirrorUv(input.position.xy);
    const float depth = mirrorDepth.SampleLevel(pointClamp, uv, 0);
    float4 projected = float4(2.0 * uv.x - 1.0, 1.0 - 2.0 * uv.y, depth, 1.0);
    if (depth >= 1.0) {
        /*
         * For an uncovered texel, restore the original perspective far plane.
         * The oblique projection's far plane changes with the screen position.
         */
        clip(mirrorFade.z > 0.0 && abs(mirrorDivisor.z) >= 1e-8 ? 1.0 : -1.0);
        projected.z = (mirrorFade.z - dot(mirrorDivisor.xyw, projected.xyw)) / mirrorDivisor.z;
    }
    const float divisor = dot(mirrorDivisor, projected);
    clip(divisor > 0.0 ? 1.0 : -1.0);
    const float height = max(0.0, dot(mirrorHeight, projected) / divisor);
    const float range = abs(mirrorFade.x);
    clip(range - height);
    const float fade = mirrorFade.x > 0.0 ? 1.0 - height / range : 1.0;
    return NXR_RENDER_COLOR_OUT(ScaleBlendSource(PlanarMirrorColor(uv) * (mirrorFade.y * fade * fade)));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
