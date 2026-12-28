/**
 * @file points.h
 * @brief Native one-pixel and expanded point sprites for the D3D12 scene pass.
 */

#ifndef NXR_ADAPTER_D3D12_SHADER_POINTS_H
#define NXR_ADAPTER_D3D12_SHADER_POINTS_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Fetch the immutable point and optional Morph streams without expanding CPU geometry.
 */
inline constexpr char kPointShader[] = R"hlsl(
cbuffer PointControls : register(b1) {
    column_major float4x4 pointTransform;
    float4 pointTint;
    float4 pointRaster;
    float4 pointUvX;
    float4 pointUvY;
};

ByteAddressBuffer pointStream : register(t2);
ByteAddressBuffer pointUvs : register(t3);
Texture2D pointAlpha : register(t21);
SamplerState pointAlphaSampler : register(s3);

#ifdef NXR_POINT_MORPH
ByteAddressBuffer pointInfluences : register(t4);
ByteAddressBuffer pointDeltas : register(t5);
#endif

struct PointVarying {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    nointerpolation float4 center : TEXCOORD1;
    float4 color : COLOR0;
};

PointVarying RasterPoint(uint corner, uint index, bool quad) {
    /*
     * The primary stream stores local XYZ and RGBA in 28 bytes. A sprite only
     * reads its separate UV stream when the application supplied point coordinates.
     */
    const uint start = index * 28u;
    float3 position = asfloat(pointStream.Load3(start));
    float4 color = asfloat(pointStream.Load4(start + 12u));
    const uint flags = uint(pointUvY.w);
#ifdef NXR_POINT_MORPH
    bool colorChanged = false;
    [loop]
    for (uint n = 0; n < asuint(coverage.y); ++n) {
        const uint4 entry = pointInfluences.Load4(n * 16u);
        const float weight = asfloat(entry.w);
        if (entry.x != 0xffffffffu)
            position += asfloat(pointDeltas.Load3((entry.x + index) * 16u)) * weight;
        if ((flags & 1u) && entry.y != 0xffffffffu) {
            color += asfloat(pointDeltas.Load4((entry.y + index) * 16u)) * weight;
            colorChanged = true;
        }
    }
    if (colorChanged) color = saturate(color);
#endif

    PointVarying result;
    result.center = mul(pointTransform, float4(position, 1.0));
    result.position = result.center;
    /*
     * Reflect only the raster center. The signed reciprocal height below also
     * reflects the corner offset, preserving the point texture after resolve.
     * World clipping and attenuation keep the original projected center.
     */
    if (pointRaster.y < 0.0) {
        result.position.y = -result.position.y;
    }
    result.color = (flags & 1u) ? pointTint * color : pointTint;
    result.uv = float2(0.5, 0.5);

    /*
     * Keep the unexpanded center for world clipping. Reject near/far centers in
     * the vertex stage, but let normal raster clipping retain overlapping screen edges.
     */
    if (quad) {
        if (result.center.w <= 0.0 || result.center.z < 0.0 || result.center.z > result.center.w) {
            result.position = float4(2.0, 2.0, 2.0, 1.0);
            return result;
        }
        const float2 cell = float2(corner & 1u, corner >> 1u);
        const float scale = pointRaster.z > 0.0 ? pointRaster.z / result.center.w : 1.0;
        const float size = max(pointRaster.w * scale, 1.0);
        result.position.xy += (cell * 2.0 - 1.0) * pointRaster.xy * (size * result.center.w);
        result.uv = float2(cell.x, 1.0 - cell.y);
    }
    if (flags & 8u) result.uv = asfloat(pointUvs.Load2(index * 8u));
    return result;
}

PointVarying PointQuadVertex(uint id : SV_VertexID, uint instance : SV_InstanceID) {
    return RasterPoint(id, asuint(coverage.x) + instance, true);
}

PointVarying PointUnitVertex(uint id : SV_VertexID) {
    return RasterPoint(0u, asuint(coverage.x) + id, false);
}

float4 PointColor(PointVarying input, float4 color, float mappedCoverage) {
    if (clipViewport.z > 0.0 || localClipViewport.z > 0.0)
        ClipSceneProjected(input.center);
    const uint flags = uint(pointUvY.w);
    if (flags & 64u) {
        float2 center = (0.5 + float2(0.5, -0.5) * input.center.xy / input.center.w) / pointRaster.xy;
        float scale = pointRaster.z > 0.0 ? pointRaster.z / input.center.w : 1.0;
        float radius = 0.5 * max(1.0, pointRaster.w * scale);
        color.a *= saturate((radius - length(input.position.xy - center)) / min(0.8, radius * 0.25));
        mappedCoverage = -1.0;
    }
    /*
     * Shape coverage comes from the sampled alpha map. Scene clipping still
     * evaluates the original point center so both point topologies agree.
     */
    if (kAlphaToCoverage) {
        const float alpha = mappedCoverage >= 0.0 ? mappedCoverage : AlphaCoverage(color.a, pointUvX.w);
        clip(alpha > 0.0 ? 1.0 : -1.0);
        return CoverageColor(color.rgb, alpha, input.position, input.center.w, (flags & 16u) != 0);
    }
    clip(color.a - pointUvX.w);
    const float alpha = (flags & 2u) ? saturate(color.a) : 1.0;
    const float4 premultiplied = float4(color.rgb * alpha, alpha);
    return ApplySceneFog(
        SceneOutput(premultiplied), input.position, input.center.w, (flags & 16u) != 0);
}

NXR_COLOR_RESULT PointFragment(PointVarying input) NXR_COLOR_SEMANTIC {
    return NXR_COLOR_OUT(ScaleBlendSource(PointColor(input, input.color, -1.0)));
}

NXR_COLOR_RESULT PointMappedFragment(PointVarying input) NXR_COLOR_SEMANTIC {
    const float3 uvw = float3(input.uv, 1.0);
    const float2 uv = float2(dot(uvw, pointUvX.xyz), dot(uvw, pointUvY.xyz));
    const bool hasColor = asuint(coverage.z) != 0;
    const bool hasMask = asuint(coverage.w) != 0;
    float4 texel = hasColor ? image.Sample(materialSampler, uv) : 1.0;
    if (hasMask) {
        texel.a *= pointAlpha.Sample(pointAlphaSampler, uv).g;
    }
    float mappedCoverage = -1.0;
    if (kAlphaToCoverage && pointUvX.w > 0.0) {
        mappedCoverage = MappedAlphaCoverage(uv, input.color.a, texel.a, 1.0, 1.0, pointUvX.w,
            input.position.xy, hasColor, hasMask, pointAlpha, pointAlphaSampler);
    }
    return NXR_COLOR_OUT(ScaleBlendSource(PointColor(input, input.color * texel, mappedCoverage)));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
