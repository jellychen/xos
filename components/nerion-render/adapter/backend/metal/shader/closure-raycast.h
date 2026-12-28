/**
 * @file closure-raycast.h
 * @brief Screen-space ray queries for textured Metal closure programs.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_CLOSURE_RAYCAST_H
#define NXR_RENDER_ADAPTER_METAL_CLOSURE_RAYCAST_H

namespace XOS::Nerion::Detail {

/**
 * @brief Project bounded material rays onto the depth, instance and normal planes.
 */
inline constexpr auto kMetalClosureRaycast = R"msl(
/*
 * Clip against a single half-space before perspective division. Parallel rays
 * stay valid only when they already lie on the visible side of the boundary.
 */
bool NxrCastPlane(float position, float speed, thread float2& interval) {
    if (speed > 0.f) {
        interval.x = max(interval.x, -position / speed);
    } else if (speed < 0.f) {
        interval.y = min(interval.y, -position / speed);
    } else if (position < 0.f) {
        return false;
    }
    return interval.x < interval.y;
}

/*
 * Interpolate linear depths along a screen-space segment. Reciprocal depth
 * is affine after the perspective divide, including across a thickness slab.
 */
float2 NxrCastDepth(float2 start, float2 end, float t, bool ortho) {
    return ortho ? mix(start, end, t) : 1.f / mix(1.f / start, 1.f / end, t);
}

/*
 * Recover the little-endian word without reinterpreting the payload as a
 * float. Small positive instance IDs would otherwise become subnormals.
 */
uint NxrCastWord(texture2d<float> image, uint2 texel) {
    const uint4 bytes = uint4(round(image.read(texel, 0u) * 255.f));
    return bytes.x | (bytes.y << 8u) | (bytes.z << 16u) | (bytes.w << 24u);
}

/*
 * Decode the camera-facing, world-space smooth normal on the third plane.
 * Each octahedral coordinate occupies two successive unorm bytes.
 */
float3 NxrCastNormal(texture2d<float> image, uint2 texel) {
    const uint word = NxrCastWord(image, texel);
    const float2 xy = float2(word & 65535u, word >> 16u) * (2.f / 65535.f) - 1.f;
    const float z = 1.f - abs(xy.x) - abs(xy.y);
    return NxrUnit(float3(z < 0.f ? NxrOcclusionFold(xy) : xy, z));
}

/*
 * Emit one scalar without a new pipeline or resource binding. Origin and
 * normalized direction are supplied in world space by the closure program.
 * The fourth option bit requests a local query. The low bits select the socket.
 */
float NxrClosureCast(texture2d<float> depths, constant float4* projection,
                     NxrGeometryFrame hit, float3 camera, float3 origin,
                     float3 direction, float limit, uint options) {
    const uint socket = options & 7u;
    const float miss = socket == 2u ? limit : 0.f;
    if (!(limit > 0.f) || all(direction == float3(0.f))) {
        return miss;
    }

    /*
     * The receiver identifies the object even when a linked origin moves
     * the query to a different pixel. Keep the three planes in one binding.
     */
    const float2 scale = float2(abs(projection[0].x), projection[1].y);
    const float2 center = float2(projection[0].z, projection[1].z);
    const bool ortho = projection[0].x < 0.f;
    const uint2 layer = uint2(0u, depths.get_height() / 3u);
    const float2 size = float2(depths.get_width(), layer.y);
    const float2 receiver = center + scale * camera.xy / (ortho ? 1.f : camera.z);
    const uint2 source = uint2(min(saturate(receiver) * size, size - 1.f));
    const bool onSurface = all(origin == hit.vectors[0]);
    const float bias = max(abs(camera.z), 1.f) * 0x1p-22f;

    /*
     * The visible surface itself is the first crossing for an entering ray.
     * Only the normal sockets need to read the prepass in this case.
     */
    if (onSurface && dot(direction, hit.vectors[2]) < 0.f) {
        if (socket < 3u) {
            return socket == 2u ? min(bias, limit) : 1.f;
        }
        const float3 n = NxrCastWord(depths, source + layer) == 0u ? hit.vectors[1]
            : NxrCastNormal(depths, source + 2u * layer);
        return n[socket - 3u];
    }

    /*
     * Local positive depth points away from the eye. Work relative to the
     * fragment so an animated camera needs no additional program parameters.
     */
    const float3 right = hit.screenAxes[0];
    const float3 up = hit.screenAxes[1];
    const float3x3 basis(right, up, -cross(right, up));
    const float3 p = camera + transpose(basis) * (origin - hit.vectors[0]);
    const float3 d = transpose(basis) * direction;
    const float w = ortho ? 1.f : p.z;
    const float dw = ortho ? 0.f : d.z;
    const float2 a = scale * p.xy + center * w;
    const float2 b = scale * d.xy + center * dw;
    float2 range(0.f, limit);
    if (!NxrCastPlane(p.z - 1e-6f, d.z, range) ||
        !NxrCastPlane(a.x, b.x, range) || !NxrCastPlane(a.y, b.y, range) ||
        !NxrCastPlane(w - a.x, dw - b.x, range) || !NxrCastPlane(w - a.y, dw - b.y, range)) {
        return miss;
    }
    range.x = min(range.x + bias, range.y);
    const float2 start = (a + range.x * b) / max(w + range.x * dw, 1e-6f);
    const float2 end = (a + range.y * b) / max(w + range.y * dw, 1e-6f);
    const float2 span = abs(end - start) * size;
    const uint steps = min(64u, uint(max(span.x, span.y)) + 1u);
    if (onSurface && d.z <= 0.f && all(uint2(min(saturate(end) * size, size - 1.f)) == source)) {
        return miss;
    }

    /*
     * Instance zero is background. Global queries need ownership only for
     * the self-hit socket. Other global sockets pay no instance lookup cost.
     */
    const bool local = (options & 8u) != 0u;
    const bool compare = local || socket == 1u;
    const uint owner = compare ? NxrCastWord(depths, source + layer) : 0u;
    if (compare && owner == 0u) {
        return miss;
    }

    /*
     * Jitter within the pixel stride while retaining one test for a depth-only
     * ray. The interval spans the preceding step and the near thickness edge.
     */
    const float seed = dot(floor(start * size), float2(0.06711056f, 0.00583715f));
    const float jitter = fract(52.9829189f * fract(seed));
    const float thickness = 0.1f + 0.1f * jitter;
    const float2 ends = p.z + d.z * range;
    const float2 nearDepth = max(ends - thickness, float2(1e-6f));
    const uint last = max(1u, steps - 1u);
    float previous = ends.x;
    for (uint i = 1u; i <= last; ++i) {
        const float t = min(float(i) + jitter, float(last)) / float(steps);
        const float2 uv = saturate(mix(start, end, t));
        const float2 slab = NxrCastDepth(float2(ends.x, nearDepth.x),
                                         float2(ends.y, nearDepth.y), t, ortho);
        const float low = d.z > 0.f ? min(slab.y, previous) : slab.y;
        const float high = d.z > 0.f ? slab.x : max(slab.x, previous);
        previous = d.z > 0.f ? slab.y : slab.x;

        /*
         * Reject misses using a single point read. Decode the remaining
         * neighbors only if the point lies within the current depth slab.
         */
        const float2 texel = uv * size;
        const uint2 ij = uint2(min(texel, size - 1.f));
        const float depth = NxrGraphDepth(depths, ij);
        if (!(depth > 0.f && depth >= low && depth <= high)) {
            continue;
        }
        const float2 plane = (uv - center) / scale;
        const float3 position = float3(plane * (ortho ? 1.f : depth), depth);
        const float distance = dot(position - p, d);
        if (distance < range.x || distance > range.y + bias) {
            continue;
        }

        /*
         * Distinct faces of one object remain valid targets. The lower ray
         * bound handles immediate self-intersections independently of identity.
         */
        const bool same = compare && NxrCastWord(depths, ij + layer) == owner;
        if (local && !same) {
            previous = slab.x;
            continue;
        }
        const float2 corner = floor(texel - 0.5f);
        const float2 blend = fract(texel - 0.5f);
        const uint2 lo = uint2(clamp(corner, float2(0.f), size - 1.f));
        const uint2 hi = uint2(clamp(corner + 1.f, float2(0.f), size - 1.f));
        float4 z = float4(NxrGraphDepth(depths, lo), NxrGraphDepth(depths, uint2(hi.x, lo.y)),
                          NxrGraphDepth(depths, uint2(lo.x, hi.y)), NxrGraphDepth(depths, hi));
        z = select(z, float4(depth), z == 0.f);
        const float4 ndc = ortho ? z : 1.f / z;
        const float2 rows = mix(ndc.xz, ndc.yw, blend.x);
        const float linear = mix(rows.x, rows.y, blend.y);
        const float filtered = ortho ? linear : 1.f / linear;
        if (filtered < low || filtered > high) {
            continue;
        }
        if (socket < 3u) {
            return socket == 0u ? 1.f : (socket == 1u ? float(same) : min(distance, limit));
        }
        return NxrCastNormal(depths, ij + 2u * layer)[socket - 3u];
    }
    return miss;
}
)msl";

}  // namespace XOS::Nerion::Detail

#endif
