/**
 * @file gaussian.h
 * @brief D3D12 raster for premultiplied camera-space Gaussian splats.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_GAUSSIAN_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_GAUSSIAN_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Decode the shared projected stream and evaluate opacity over a three-sigma ellipse.
 */
inline constexpr char kGaussianShader[] = R"hlsl(
ByteAddressBuffer gaussianStream : register(t2);

struct GaussianVarying {
    float4 position : SV_Position;
    float2 local : TEXCOORD0;
    nointerpolation float4 color : COLOR0;
};

GaussianVarying GaussianVertex(uint id : SV_VertexID, uint instance : SV_InstanceID) {
    /*
     * The scene cache sorts projected splats by depth. Expand one sorted instance
     * without reprojecting or changing its place in the sequence.
     */
    const uint address = instance * 48u;
    const float4 center = asfloat(gaussianStream.Load4(address));
    const float4 axes = asfloat(gaussianStream.Load4(address + 16u));
    const float4 rgba = asfloat(gaussianStream.Load4(address + 32u));
    GaussianVarying result;
    result.local = float2(id & 1u, id >> 1u) * 2.0 - 1.0;
    result.position = center;
    result.position.xy += center.w * (axes.xy * result.local.x + axes.zw * result.local.y + tint.xy);
    result.color = float4(rgba.rgb, rgba.a * tint.z);
    return result;
}

NXR_RENDER_COLOR_RESULT GaussianFragment(GaussianVarying input) NXR_RENDER_COLOR_SEMANTIC {
    /*
     * Ellipses receive scene clipping and opaque occlusion. Their fractional
     * coverage never changes the depth seen by later splats.
     */
    if (clipViewport.z > 0.0) {
        const float4 samplePoint = ClipPosition(input.position, clipViewport, clipOffset);
        for (int i = 0; i < int(clipViewport.z); ++i)
            clip(dot(clipPlanes[i], samplePoint));
    }
    const float radiusSquared = dot(input.local, input.local);
    const float alpha = min(0.99, input.color.a * exp(-4.5 * radiusSquared));
    clip(float2(1.0 - radiusSquared, alpha - 1.0 / 255.0));
    return NXR_RENDER_COLOR_OUT(float4(input.color.rgb * alpha, alpha));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
