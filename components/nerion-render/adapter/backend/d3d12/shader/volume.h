/**
 * @file volume.h
 * @brief Native D3D12 volume tracing with scene-space clipping and hit depth.
 */

#ifndef NXR_RENDER_D3D12_SHADER_VOLUME_H
#define NXR_RENDER_D3D12_SHADER_VOLUME_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief One pipeline covers all scalar classifications. Edit controls without recompilation.
 */
inline constexpr char kVolumeShader[] = R"hlsl(
cbuffer VolumeView : register(b1) {
    column_major float4x4 fieldProjection;
    column_major float4x4 fieldInverse;
    column_major float4x4 fieldDirection;
    float4 fieldRaster;
    float4 fieldOffset;
    float4 fieldSpan;
    uint4 fieldSettings;
};
ByteAddressBuffer placements : register(t2);
Texture3D<float> densityGrid : register(t21);

struct VolumeVertexData {
    float4 position : SV_Position;
    nointerpolation float4x4 gridToClip : TEXCOORD0;
    nointerpolation float4x4 gridFromNode : TEXCOORD4;
};

/*
 * Each instance stores eight columns, with the inverse immediately after
 * the forward placement. Reject offscreen bounds before expanding the strip.
 */
VolumeVertexData VolumeVertex(uint corner : SV_VertexID, uint index : SV_InstanceID) {
    uint base = index * 128u;
    float4x4 placement = transpose(float4x4(
        asfloat(placements.Load4(base)), asfloat(placements.Load4(base + 16)),
        asfloat(placements.Load4(base + 32)), asfloat(placements.Load4(base + 48))));
    VolumeVertexData v;
    v.gridFromNode = transpose(float4x4(
        asfloat(placements.Load4(base + 64)), asfloat(placements.Load4(base + 80)),
        asfloat(placements.Load4(base + 96)), asfloat(placements.Load4(base + 112))));
    float4x4 box = mul(fieldProjection, placement);
    v.gridToClip = box;
    float4x4 columns = transpose(box);
    float4 r = abs(columns[0]) + abs(columns[1]) + abs(columns[2]);
    float4 c = 2 * columns[3] + columns[0] + columns[1] + columns[2];
    if (any(abs(c.xy) - r.xy > c.w + r.w) || c.z + r.z < 0 ||
        c.z - r.z > c.w + r.w || c.w + r.w <= 0) {
        v.position = float4(2, 2, 0, 1);
        return v;
    }
    float2 side = float2(corner & 1, corner >> 1);
    float2 xy = 2 * side - 1;
    if (c.w > r.w) {
        float2 lo = 1, hi = -1;
        [unroll] for (uint i = 0; i < 8; ++i) {
            float4 p = mul(box, float4(i & 1, (i >> 1) & 1, i >> 2, 1));
            float2 ndc = p.xy / max(p.w, 1e-20);
            lo = min(lo, ndc);
            hi = max(hi, ndc);
        }
        float2 pitch = abs(fieldRaster.xy);
        xy = lerp(floor((lo + 1) / pitch), ceil((hi + 1) / pitch), side) * pitch - 1;
    }
    if (fieldRaster.y < 0) xy.y = -xy.y;
    v.position = float4(clamp(xy, -1, 1), 0, 1);
    return v;
}

/*
 * Explicit level zero is valid under divergent ray termination.
 */
float GridSample(float3 p) {
    float3 uvw = p + fieldOffset.xyz;
    [branch] if (fieldSettings.z != 0) return densityGrid.SampleLevel(linearClamp, uvw, 0);
    return densityGrid.SampleLevel(pointClamp, uvw, 0);
}

float4 VolumeFragment(VolumeVertexData v, out float z : SV_Depth) : SV_Target {
    float4 screen = float4(v.position.x * fieldRaster.x - 1,
        sign(fieldRaster.y) - v.position.y * fieldRaster.y, 0, 1);
    float4 h = mul(v.gridFromNode, mul(fieldInverse, screen));
    float3 origin = h.xyz / h.w;
    float3 ray = mul(v.gridFromNode, mul(fieldDirection, screen)).xyz;
    float entry = 0, leave = 1e30;
    [unroll] for (int axis = 0; axis < 3; ++axis) {
        if (ray[axis] == 0) {
            if (origin[axis] < 0 || origin[axis] > 1) discard;
        } else {
            float a = -origin[axis] / ray[axis], b = (1 - origin[axis]) / ray[axis];
            entry = max(entry, min(a, b));
            leave = min(leave, max(a, b));
        }
    }
    if (leave <= entry) discard;
    float3 start = origin + ray * entry;
    float3 segment = origin + ray * leave - start;
    uint sx, sy, sz;
    densityGrid.GetDimensions(sx, sy, sz);
    float3 size = float3(sx, sy, sz);
    int steps = fieldSettings.y ? int(fieldSettings.y) :
        int(clamp(length(segment * size) + 0.5, 1.0, 4096.0));
    float3 delta = segment / steps;
    float3 hit = start;
    float density = -3.402823e38, layer = 0;
    bool found = false;
    uint mode = fieldSettings.x;
    /*
     * Maximum projection visits every sample. Other modes stop at the
     * closest intersection so a mesh can occlude even an interior hit.
     */
    [loop] for (int i = 0; i < steps; ++i) {
        float3 p = start + i * delta;
        float value = GridSample(p);
        if (mode == 3) {
            if (!found || value > density) {
                density = value;
                hit = p;
                found = true;
            }
            continue;
        }
        if (mode == 2 && fieldSettings.w) {
            if (value <= fieldOffset.w - 0.02 * (fieldRaster.w - fieldRaster.z)) continue;
            [loop] for (int j = -2; j < 2; ++j) {
                hit = p + delta * (j * 0.25);
                density = GridSample(hit);
                if (density > fieldOffset.w) {
                    layer = 4 * i + j + 2;
                    found = true;
                    break;
                }
            }
            if (found) break;
            continue;
        }
        if (value <= fieldOffset.w) continue;
        hit = p;
        density = value;
        found = true;
        if (i > 0 && fieldSettings.w) {
            float3 before = p - delta;
            [unroll] for (int k = 0; k < 4; ++k) {
                float3 mid = (before + hit) * 0.5;
                if (GridSample(mid) > fieldOffset.w) hit = mid;
                else before = mid;
            }
        }
        break;
    }
    float4 projected = mul(v.gridToClip, float4(hit, 1));
    if (!found || projected.w <= 0 || projected.z < 0 || projected.z > projected.w) discard;
    ClipSceneProjected(projected);
    z = projected.z / projected.w;

    float3 n = 0;
    if (mode == 0 || mode == 2) {
        [unroll] for (int a = 0; a < 3; ++a) {
            float3 d = 0;
            float coord = hit[a] + fieldOffset[a];
            if (!mode && (coord < 0.0001 || coord > 0.9999)) {
                n = 0;
                n[a] = coord < 0.5 ? 1 : -1;
                break;
            }
            d[a] = mode == 0 ? 0.01 : 1.5 / size[a];
            float low = GridSample(hit - d), high = GridSample(hit + d);
            n[a] = low - high;
            density = max(density, max(low, high));
        }
        n /= max(length(n), 1e-12);
    }
    float3 rgb;
    if (mode == 0) rgb = saturate(0.5 * n + hit * 1.5 - 0.5);
    else if (mode == 1) rgb = saturate(hit * 2 - 1);
    else {
        float t = saturate((density - fieldRaster.z) / (fieldRaster.w - fieldRaster.z));
        rgb = t;
        if (fieldSpan.w > 0) {
            float2 w = abs(float2(ddx(t), ddy(t)));
            if (ddx(layer) != 0) w.x = t;
            if (ddy(layer) != 0) w.y = t;
            float lod = log2(max(1.0, max(w.x, w.y) * (fieldSpan.w - 1)));
            float u = (t * (fieldSpan.w - 1) + 0.5) / fieldSpan.w;
            rgb = image.SampleLevel(linearClamp, float2(u, 0.5), lod).rgb;
        }
        if (mode == 2) rgb *= abs(dot(n, normalize(segment * fieldSpan.xyz)));
    }
    return ApplySceneFog(SceneOutput(float4(rgb, 1)), float4(v.position.xy, z, 1 / projected.w),
                         projected.w, false);
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
