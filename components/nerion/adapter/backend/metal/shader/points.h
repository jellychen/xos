/**
 * @file points.h
 * @brief Metal point sprite stages for the depth-tested scene encoder.
 */

#ifndef NXR_ADAPTER_METAL_POINTS_H
#define NXR_ADAPTER_METAL_POINTS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Expand one interleaved center and color into an instanced screen-aligned strip.
 */
inline constexpr auto metalPoints = R"msl(
struct NxrPointInstance {
    packed_float3 position;
    packed_float4 tint;
};

struct NxrPointControls {
    float4x4 transform;
    float4 tint;
    float4 raster;
    float4 uvX;
    float4 uvY;
};

struct NxrPointVarying {
    float4 position [[position]];
    float2 uv;
    float4 color;
    float size [[point_size]];
    float4 center [[flat]];
};

NxrPointVarying RasterPoint(
    uint cornerId, uint index, bool unit, float3 position, float4 tint,
    constant NxrPointControls& controls, device const packed_float2* pointUvs) {
    float4 center = controls.transform * float4(position, 1.0);
    // Clip the entire sprite using its original point before applying the screen extent.
    const float4 pointCenter = center;
    float2 uv = float2(0.5);
    if (!unit) {
        // Reject the near and far planes before using clip W to scale the quad.
        if (!(center.w > 0.0) || center.z < 0.0 || center.z > center.w) {
            return {float4(2.0, 2.0, 2.0, 1.0), float2(0.0), float4(0.0), 1.0, pointCenter};
        }
        const float2 corner = float2(cornerId & 1, cornerId >> 1);
        float size = controls.raster.w;
        if (controls.raster.z > 0.0) {
            size *= controls.raster.z / center.w;
        }
        center.xy += (2.0 * corner - 1.0) * controls.raster.xy * max(size, 1.0) * center.w;
        uv = float2(corner.x, 1.0 - corner.y);
    }
    const int flags = int(controls.uvY.w);
    const float4 color = (flags & 1) != 0 ? controls.tint * tint : controls.tint;
    if ((flags & 8) != 0) {
        uv = float2(pointUvs[index]);
    }
    const float diameter = controls.raster.z > 0.0 && center.w > 0.0
        ? max(1.0, controls.raster.w * (controls.raster.z / center.w))
        : controls.raster.w;
    return {center, uv, color, unit ? diameter : 1.0, pointCenter};
}

void NxrMorphPoint(
    uint index, uint count, constant uint4* entries, device const float4* deltas,
    bool colored, thread float3& position, thread float4& tint) {
    bool colorMorphed = false;
    for (uint i = 0; i < count; ++i) {
        const uint4 entry = entries[i];
        const float weight = as_type<float>(entry.w);
        position += NxrMorphDelta(deltas, index, entry.x) * weight;
        if (colored && entry.y != 0xffffffffu) {
            tint += deltas[entry.y + index] * weight;
            colorMorphed = true;
        }
    }
    if (colorMorphed) {
        tint = clamp(tint, 0.0, 1.0);
    }
}

vertex NxrPointVarying PointVertex(
    uint id [[vertex_id]], uint instance [[instance_id]],
    device const NxrPointInstance* points [[buffer(0)]],
    constant NxrPointControls& controls [[buffer(1)]],
    device const packed_float2* pointUvs [[buffer(2)]]) {
    return RasterPoint(id, instance, false, float3(points[instance].position),
                       float4(points[instance].tint), controls, pointUvs);
}

vertex NxrPointVarying UnitPointVertex(
    uint id [[vertex_id]], device const NxrPointInstance* points [[buffer(0)]],
    constant NxrPointControls& controls [[buffer(1)]],
    device const packed_float2* pointUvs [[buffer(2)]]) {
    return RasterPoint(0, id, true, float3(points[id].position), float4(points[id].tint),
                       controls, pointUvs);
}

// Test the projected center before expanding the point. A sloping triangle can
// cover one side of a disk, but must never cut a visible marker or its rim in half.
vertex NxrPointVarying SurfacePointVertex(
    uint id [[vertex_id]], device const NxrPointInstance* points [[buffer(0)]],
    constant NxrPointControls& controls [[buffer(1)]],
    device const packed_float2* pointUvs [[buffer(2)]],
    depth2d<float, access::read> sceneDepth [[texture(0)]]) {
    NxrPointVarying result = RasterPoint(0, id, true, float3(points[id].position),
                                        float4(points[id].tint), controls, pointUvs);
    float4 clip = result.center;
    if (clip.w > 0.0 && clip.z >= 0.0 && clip.z <= clip.w && all(abs(clip.xy) <= clip.w)) {
        float3 ndc = clip.xyz / clip.w;
        float2 pixel = (0.5 + float2(0.5, -0.5) * ndc.xy) / controls.raster.xy;
        int2 limit = int2(sceneDepth.get_width(), sceneDepth.get_height()) - 1;
        int2 base = int2(floor(pixel - 0.5));
        // Conservatively accept a center on a shared triangle boundary. Clamp each
        // tap separately at viewport edges and support both directions of depth.
        bool reversed = (int(controls.uvY.w) & 128) != 0;
        float sign = reversed ? -1.0 : 1.0;
        float farthest = -1.0;
        for (int i = 0; i < 4; ++i) {
            int2 tap = clamp(base + int2(i & 1, i >> 1), int2(0), limit);
            farthest = max(farthest, sign * sceneDepth.read(uint2(tap)));
        }
        if (sign * ndc.z > farthest + max(ndc.z, 1e-5) * 4.8e-7) {
            result.position = float4(0.0, 0.0, 2.0, 1.0);
        }
    }
    return result;
}

vertex NxrPointVarying MorphPointVertex(
    uint id [[vertex_id]], uint instance [[instance_id]],
    device const NxrPointInstance* points [[buffer(0)]],
    constant NxrPointControls& controls [[buffer(1)]],
    device const packed_float2* pointUvs [[buffer(2)]],
    constant uint& count [[buffer(8)]], constant uint4* entries [[buffer(9)]],
    device const float4* deltas [[buffer(10)]]) {
    float3 position = float3(points[instance].position);
    float4 tint = float4(points[instance].tint);
    NxrMorphPoint(instance, count, entries, deltas, (int(controls.uvY.w) & 1) != 0, position, tint);
    return RasterPoint(id, instance, false, position, tint, controls, pointUvs);
}

vertex NxrPointVarying MorphUnitPointVertex(
    uint id [[vertex_id]], device const NxrPointInstance* points [[buffer(0)]],
    constant NxrPointControls& controls [[buffer(1)]],
    device const packed_float2* pointUvs [[buffer(2)]],
    constant uint& count [[buffer(8)]], constant uint4* entries [[buffer(9)]],
    device const float4* deltas [[buffer(10)]]) {
    float3 position = float3(points[id].position);
    float4 tint = float4(points[id].tint);
    NxrMorphPoint(id, count, entries, deltas, (int(controls.uvY.w) & 1) != 0, position, tint);
    return RasterPoint(0, id, true, position, tint, controls, pointUvs);
}

float4 SamplePoint(
    NxrPointVarying in, constant NxrPointControls& controls, constant NxrSceneRaster& sceneRaster,
    constant NxrRasterMaterial& rasterMaterial, texture2d<float> colorMap, texture2d<float> alphaMap, sampler colorSampler, sampler alphaSampler) {
    if (NxrCameraClipPosition(in.center, sceneRaster.clipping, rasterMaterial.clipping)) {
        discard_fragment();
    }
    const int flags = int(controls.uvY.w);
    float4 color = in.color;
    if ((flags & 64) != 0) {
        float2 center = (0.5 + float2(0.5, -0.5) * in.center.xy / in.center.w) / controls.raster.xy;
        float scale = controls.raster.z > 0.0 ? controls.raster.z / in.center.w : 1.0;
        float radius = 0.5 * max(1.0, controls.raster.w * scale);
        color.a *= saturate((radius - length(in.position.xy - center)) / min(0.8, radius * 0.25));
    }
    if ((flags & 4) != 0) {
        float2 localUv = in.uv;
        if ((flags & 32) != 0) {
            // Use the original projected point center so both fragment topologies can
            // share this entry point. Metal framebuffer coordinates run downward in Y.
            float2 center = (0.5 + float2(0.5, -0.5) * in.center.xy / in.center.w) / controls.raster.xy;
            localUv = 0.5 + (in.position.xy - center) / controls.raster.w;
        }
        const float3 point = float3(localUv, 1.0);
        const float2 uv = float2(dot(point, controls.uvX.xyz), dot(point, controls.uvY.xyz));
        color *= colorMap.sample(colorSampler, uv);
        color.a *= alphaMap.sample(alphaSampler, uv).g;
    }
    if (rasterMaterial.coverage.x > 0.0) {
        color.a = NxrAlphaCoverage(color.a, controls.uvX.w);
        if (color.a == 0.0) {
            discard_fragment();
        }
        float visibility = NxrFogVisibility(in.position, sceneRaster.fog, (flags & 16) != 0);
        return NxrCoverageColor(color, sceneRaster.fog, visibility, rasterMaterial.coverage.y > 0.0);
    }
    if (color.a < controls.uvX.w) {
        discard_fragment();
    }
    float alpha = (flags & 2) != 0 ? clamp(color.a, 0.0, 1.0) : 1.0;
    const float visibility = NxrFogVisibility(in.position, sceneRaster.fog, (flags & 16) != 0);
    return NxrFogged(float4(color.rgb * alpha, alpha), sceneRaster.fog, visibility);
}

fragment float4 PointFragment(
    NxrPointVarying in [[stage_in]], constant NxrPointControls& controls [[buffer(0)]],
    texture2d<float> colorMap [[texture(0)]], texture2d<float> alphaMap [[texture(1)]],
    sampler colorSampler [[sampler(0)]], sampler alphaSampler [[sampler(1)]],
    constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    return SamplePoint(in, controls, sceneRaster, rasterMaterial, colorMap, alphaMap, colorSampler, alphaSampler);
}

// Point sprites have depth but no surface response for screen-space lighting.
fragment ScreenSurfaceOutput1 ScreenPointFragment1(
    NxrPointVarying in [[stage_in]], constant NxrPointControls& controls [[buffer(0)]],
    texture2d<float> colorMap [[texture(0)]], texture2d<float> alphaMap [[texture(1)]],
    sampler colorSampler [[sampler(0)]], sampler alphaSampler [[sampler(1)]],
    constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    return {SamplePoint(in, controls, sceneRaster, rasterMaterial, colorMap, alphaMap, colorSampler, alphaSampler),
            float4(0, 0, 0, 1), float4(0)};
}

fragment ScreenSurfaceOutput2 ScreenPointFragment2(
    NxrPointVarying in [[stage_in]], constant NxrPointControls& controls [[buffer(0)]],
    texture2d<float> colorMap [[texture(0)]], texture2d<float> alphaMap [[texture(1)]],
    sampler colorSampler [[sampler(0)]], sampler alphaSampler [[sampler(1)]],
    constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    return {SamplePoint(in, controls, sceneRaster, rasterMaterial, colorMap, alphaMap, colorSampler, alphaSampler),
            float4(0, 0, 0, 1), float4(0), float4(0)};
}

fragment ScreenSurfaceOutput3 ScreenPointFragment3(
    NxrPointVarying in [[stage_in]], constant NxrPointControls& controls [[buffer(0)]],
    texture2d<float> colorMap [[texture(0)]], texture2d<float> alphaMap [[texture(1)]],
    sampler colorSampler [[sampler(0)]], sampler alphaSampler [[sampler(1)]],
    constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    return {SamplePoint(in, controls, sceneRaster, rasterMaterial, colorMap, alphaMap, colorSampler, alphaSampler),
            float4(0, 0, 0, 1), float4(0), float4(0), float4(0)};
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
