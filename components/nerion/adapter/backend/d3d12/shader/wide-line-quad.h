/**
 * @file wide-line-quad.h
 * @brief Compact D3D12 wide-line shader for independent single-color strokes.
 */

#ifndef NXR_ADAPTER_D3D12_SHADER_WIDE_LINE_QUAD_H
#define NXR_ADAPTER_D3D12_SHADER_WIDE_LINE_QUAD_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Rasterize a two-triangle stroke from its two cached positions and integrate pixel
 * coverage.
 */
inline constexpr char kWideLineQuadShader[] = R"hlsl(
struct WideLineQuadVarying {
    float4 position : SV_Position;
    nointerpolation float3 strokeAxis : TEXCOORD0;
    nointerpolation float3 strokeStart : TEXCOORD1;
    nointerpolation float3 strokeEnd : TEXCOORD2;
};

WideLineQuadVarying WideLineQuadVertex(uint id : SV_VertexID, uint instance : SV_InstanceID) {
    const uint segment = (asuint(coverage.x) + instance) * 24u;
    float4 a = mul(lineTransform, float4(asfloat(lineStream.Load3(segment)), 1.0));
    WideLineQuadVarying result = (WideLineQuadVarying)0;
    result.position = float4(2, 2, 2, 1);
    // Editor cages use two triangles per edge. Preserve the projected depth slope
    // across the expanded end caps so a sloping edge still sits on its surface.
    if ((int(lineRaster.w) & 1024) != 0) {
        float4 b = mul(lineTransform, float4(asfloat(lineStream.Load3(segment + 12u)), 1.0));
        if (a.z < 0.0 && b.z < 0.0) {
            return result;
        }
        if (a.z < 0.0 || b.z < 0.0) {
            float4 cut = a + (b - a) * (a.z / (a.z - b.z));
            cut.z = 0.0;
            if (a.z < 0.0) a = cut;
            else b = cut;
        }
        if (min(a.w, b.w) <= 0.0) {
            return result;
        }
        float3 first = a.xyz / a.w;
        float3 last = b.xyz / b.w;
        float2 delta = (last.xy - first.xy) * 0.5 / lineRaster.xy;
        float squared = dot(delta, delta);
        if (squared < 1e-10) {
            return result;
        }
        float inverse = rsqrt(squared);
        float2 axis = delta * inverse;
        float extent = lineRaster.z + 1.0;
        float side = (id & 1) == 0 ? -1.0 : 1.0;
        float cap = id < 2 ? -1.0 : 1.0;
        float4 clip = id < 2 ? a : b;
        clip.xy += (axis * cap + float2(axis.y, -axis.x) * side) * extent * lineRaster.xy * clip.w;
        float slope = (last.z - first.z) * inverse;
        clip.z = clamp(clip.z + cap * 0.5 * extent * slope * clip.w, 0.0, clip.w);
        result.position = clip;
        result.strokeAxis = float3(axis, squared * inverse);
        result.strokeStart = float3((first.xy * 0.5 + 0.5) / lineRaster.xy, 0.0);
        result.strokeEnd = float3(0.0, 0.0, 0.0);
        return result;
    }
    /*
     * Constant projected Z and W mean both endpoints lie on the same side of the near plane.
     */
    if (a.z < 0.0) {
        return result;
    }
    /*
     * Subtract before the shared perspective divide to avoid projecting both endpoints separately.
     */
    float2 b = (mul(lineTransform, float4(asfloat(lineStream.Load3(segment + 12u)), 1.0))).xy;
    float halfInverseW = 0.5 / a.w;
    float2 delta = (b - a.xy) * halfInverseW / lineRaster.xy;
    float lengthSquared = dot(delta, delta);
    if (!(lengthSquared > 2.5e-13)) {
        return result;
    }
    float inverseLength = rsqrt(lengthSquared);
    float2 direction = delta * inverseLength;
    float2 normal = float2(direction.y, -direction.x);
    float padding = (int(lineRaster.w) & 512) != 0 ? abs(direction.x) + abs(direction.y) + 0.125 : 2.0;
    float width = lineRaster.z + padding;
    float side = (id & 1) == 0 ? -1.0 : 1.0;
    bool start = id < 2;
    float cap = start ? -1.0 : 1.0;
    float2 offset = side * normal * width + cap * direction * width;
    float4 projected = float4(start ? a.xy : b, a.zw);
    projected.xy += offset * lineRaster.xy * projected.w;
    result.position = projected;

    /*
     * Use the dominant axis for cap integration. Store the swap in the sign of the length.
     */
    float2 first = (a.xy * halfInverseW + 0.5) / lineRaster.xy;
    float2 last = first + delta;
    float signedLength = lengthSquared * inverseLength;
    if (abs(direction.y) > abs(direction.x)) {
        first = first.yx;
        last = last.yx;
        direction = direction.yx;
        signedLength = -signedLength;
    }
    /*
     * Keep the dominant axis increasing so the integrator can clamp to an ordered interval.
     */
    if (direction.x < 0.0) {
        float2 swap = first;
        first = last;
        last = swap;
        direction = -direction;
    }
    result.strokeAxis = float3(direction, signedLength);
    result.strokeStart = float3(first, 1.0 / direction.x);
    result.strokeEnd = float3(last, 1.0 / max(abs(direction.y), 1e-6));
    return result;
}

NXR_COLOR_RESULT WideLineQuadFragment(WideLineQuadVarying input) NXR_COLOR_SEMANTIC {
    const float clipCoverage = SceneClipCoverage(input.position);
    /*
     * Convert top-left raster coordinates to the ordered dominant-axis frame
     * prepared by the vertex stage before integrating the projected capsule.
     */
    float2 pixel = float2(input.position.x, 1.0 / lineRaster.y - input.position.y);
    float edgeCoverage;
    if ((int(lineRaster.w) & 1024) != 0) {
        float2 relative = pixel - input.strokeStart.xy;
        float along = clamp(dot(relative, input.strokeAxis.xy), 0.0, input.strokeAxis.z);
        float radius = 0.5 * lineRaster.z;
        float distanceToEdge = length(relative - along * input.strokeAxis.xy);
        edgeCoverage = clamp(radius + 0.5 - distanceToEdge, 0.0, min(1.0, 2.0 * radius));
    } else {
        if (input.strokeAxis.z < 0.0) pixel = pixel.yx;
        edgeCoverage = NxrQuadLineCoverage(
            input.strokeStart.xy - pixel, input.strokeEnd.xy - pixel, 0.5 * lineRaster.z,
            input.strokeAxis.xy, abs(input.strokeAxis.z), float2(input.strokeStart.z, input.strokeEnd.z));
    }
    clip(edgeCoverage > 0.0 ? 1.0 : -1.0);
    return NXR_COLOR_OUT(WideLineColor(input.position, lineTint, edgeCoverage, clipCoverage));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
