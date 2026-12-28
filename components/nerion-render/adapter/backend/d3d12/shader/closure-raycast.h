/**
 * @file closure-raycast.h
 * @brief Resolve material rays in the D3D12 fragment interpreter's camera depth image.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_CLOSURE_RAYCAST_H
#define NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_CLOSURE_RAYCAST_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Clip normalized graph rays, search the projected interval and recover surface data.
 */
inline constexpr char kClosureRaycast[] = R"hlsl(
/*
 * Page coordinates are measured in texels. The signed projection scale
 * includes the top-down Y direction of the material visibility image.
 */
struct ClosureProjection {
    uint page;
    int2 size;
    int2 corner;
    float2 scale;
    float2 offset;
    bool ortho;
};

/*
 * Solve the four linear viewport inequalities and the positive camera
 * depth condition before evaluating the perspective division.
 */
bool ClipClosureRay(float3 start, float3 slope, float3 projection, inout float2 limits) {
    float4 values = float4(start.xy, start.z - start.xy);
    float4 rates = float4(slope.xy, slope.z - slope.xy);
    [unroll]
    for (int i = 0; i < 4; ++i) {
        if (rates[i] == 0) {
            if (values[i] < 0) {
                return false;
            }
        } else if (rates[i] > 0) {
            limits.x = max(limits.x, -values[i] / rates[i]);
        } else {
            limits.y = min(limits.y, -values[i] / rates[i]);
        }
    }
    float delta = projection.z - projection.x;
    if (projection.y > 0) {
        limits.x = max(limits.x, delta / projection.y);
    } else if (projection.y < 0) {
        limits.y = min(limits.y, delta / projection.y);
    } else if (delta > 0) {
        return false;
    }
    return limits.x <= limits.y;
}

/*
 * The middle plane stores exact instance IDs in little-endian order.
 * Adjust the atlas origin before the texel clamp to keep the image size
 * and boundary rules identical for each plane.
 */
uint ClosureCastOwner(ClosureProjection map, int2 pixel) {
    int2 origin = map.corner + int2(0, map.size.y);
    uint4 id = uint4(round(255.0 * ClosureTap(map.page, 0u, origin, map.size, pixel)));
    return id.x | (id.y << 8u) | (id.z << 16u) | (id.w << 24u);
}

/*
 * Unpack RG and BA into one camera-facing world normal per visible texel.
 * A local hit on a different face still uses the target's own interpolation.
 */
float3 ClosureCastNormal(ClosureProjection map, int2 pixel) {
    int2 origin = map.corner + int2(0, 2 * map.size.y);
    float4 bytes = round(255.0 * ClosureTap(map.page, 0u, origin, map.size, pixel));
    float2 xy = (bytes.rb + 256.0 * bytes.ga) * (2.0 / 65535.0) - 1.0;
    float z = 1.0 - abs(xy.x) - abs(xy.y);
    return normalize(float3(z < 0 ? FoldClosureOct(xy) : xy, z));
}

/*
 * W is negative for a miss. The first third of the chart holds linear
 * camera depth. Its two companion planes share the projected pixel grid.
 */
float4 CastClosureRay(uint row, float3 start, float3 axis, float limit,
                      bool localOnly, ClosureCoordinates fields, out bool selfHit) {
    const float4 miss = float4(0, 0, 0, -1);
    selfHit = false;
    if (!row || !(limit > 0) || !(dot(axis, axis) > 0)) {
        return miss;
    }
    float3 p = mul(worldToView, float4(start, 1)).xyz;
    float3 d = mul(worldToView, float4(axis, 0)).xyz;
    float bias = max(abs(p.z) * 5.8e-6, 1e-6);
    bool atReceiver = all(start == fields.worldPosition);
    if (atReceiver && dot(axis, fields.primitiveNormal) < 0) {
        selfHit = true;
        return float4(fields.smoothNormal, min(limit, bias));
    }
    float4 x = ClosureRow(row + 1);
    float4 y = ClosureRow(row + 2);
    ClosureProjection map;
    map.page = uint(ClosureRow(row).x);
    map.corner = int2(ClosureRow(row + 3).xy);
    map.size = int2(int(x.w), int(y.w) / 3);
    map.scale = float2(abs(x.x), y.y);
    map.offset = float2(x.z, y.z);
    map.ortho = x.x < 0;
    float w = map.ortho ? 1 : -p.z;
    float dw = map.ortho ? 0 : -d.z;
    float3 uvw = float3(mad(p.xy, map.scale, w * map.offset), w);
    float3 rate = float3(mad(d.xy, map.scale, dw * map.offset), dw);
    float2 limits = float2(0, limit);
    if (!ClipClosureRay(uvw, rate, float3(-p.z, -d.z, 1e-6), limits)) {
        return miss;
    }
    float3 head = mad(limits.x, rate, uvw);
    float3 tail = mad(limits.y, rate, uvw);
    float2 uv = head.xy / max(head.z, 1e-6);
    float2 extent = tail.xy / max(tail.z, 1e-6) - uv;
    float2 pixels = abs(extent) * map.size;
    int count = min(64, 1 + int(max(pixels.x, pixels.y)));
    float2 depths = max(-p.z - d.z * limits, 1e-6);
    float previous = depths.x;
    float2 seed = floor(uv * map.size);
    float jitter = frac(52.9829189 * frac(dot(seed, float2(0.06711056, 0.00583715))));

    /*
     * A custom ray can start above a different mesh. Always project the
     * shading point itself to obtain the receiver's placement ID.
     */
    float divisor = map.ortho ? 1.0 : max(fields.cameraPosition.z, 1e-6);
    float2 receiver = map.offset + map.scale * fields.cameraPosition.xy / divisor;
    uint owner = ClosureCastOwner(map, int2(receiver * map.size));

    /*
     * Perspective depth is harmonic along the projected segment. Retain
     * a single full-length step even when its projected footprint is zero.
     */
    [loop]
    for (int i = 1; i <= count; ++i) {
        float t = min((i + jitter) / count, 1);
        float2 st = mad(t, extent, uv);
        float z = map.ortho ? lerp(depths.x, depths.y, t)
                            : rcp(lerp(rcp(depths.x), rcp(depths.y), t));
        float nearZ = min(z, previous) - bias;
        float farZ = max(z, previous) + bias;
        previous = z;
        int2 cell = clamp(int2(st * map.size), 0, map.size - 1);
        float surface = ClosureDepth(map.page, map.corner, map.size, cell);
        if (surface == 0 || surface < nearZ || surface > farZ) {
            continue;
        }
        float2 xy = (st - map.offset) / map.scale;
        float factor = map.ortho ? 1 : surface;
        float3 hit = float3(xy * factor, -surface);
        float distanceToHit = dot(hit - p, d);

        /*
         * The forward bias skips depth already coincident with a custom
         * origin. Known receiver crossings were handled before clipping.
         */
        if (distanceToHit <= bias || distanceToHit > limit + bias) {
            continue;
        }
        bool onReceiver = owner == ClosureCastOwner(map, cell);
        if (localOnly && !onReceiver) {
            continue;
        }
        selfHit = onReceiver;
        return float4(ClosureCastNormal(map, cell), min(distanceToHit, limit));
    }
    return miss;
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D

#endif
