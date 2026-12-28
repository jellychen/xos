/**
 * @file closure-raycast.h
 * @brief Trace a projected material ray against the Vulkan visibility chart.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_CLOSURE_RAYCAST_H
#define NXR_RENDER_ADAPTER_VULKAN_CLOSURE_RAYCAST_H

namespace XOS::Nerion::Detail {

/**
 * @brief Read a packed visibility chart and clip normalized material rays in homogeneous UV.
 */
inline constexpr auto kVulkanClosureRaycast = R"shader(
vec4 VkRecord(int row);

/*
 * Preserve every bit of the instance identifier and octahedral normal.
 * In particular, neither byte sequence is necessarily a finite float.
 */
uint VkCastWord(int page, ivec2 p) {
    switch (page) {
    case 0: return packUnorm4x8(texelFetch(baseMap, p, 0));
    case 1: return packUnorm4x8(texelFetch(propertyMap, p, 0));
    case 2: return packUnorm4x8(texelFetch(surfaceMap, p, 0));
    default: return packUnorm4x8(texelFetch(emissiveMap, p, 0));
    }
}

/*
 * Retain the part of a world-distance interval for which a + b*t >= 0.
 * Parallel directions must not discard a ray exactly on the viewport edge.
 */
bool VkClipCast(inout vec2 span, float a, float b) {
    if (b == 0.0) {
        return a >= 0.0;
    }
    if (b > 0.0) {
        span.x = max(span.x, -a / b);
    } else {
        span.y = min(span.y, -a / b);
    }
    return span.x <= span.y;
}

/*
 * The third plane stores two 16-bit octahedral coordinates in RG and BA.
 * The interpolated normal is already camera-facing and in world space.
 */
vec3 VkCastNormal(uint word) {
    vec2 xy = unpackUnorm2x16(word) * 2.0 - 1.0;
    float z = 1.0 - abs(xy.x) - abs(xy.y);
    vec2 fold = mix(vec2(-1), vec2(1), lessThan(xy, vec2(0))) * max(-z, 0.0);
    return normalize(vec3(xy + fold, z));
}

/*
 * The graph supplies a unit world direction. Return normal and distance,
 * with negative W indicating a miss. All lookup coordinates use the logical
 * depth dimensions, including when the chart occupies part of an atlas.
 */
vec4 VkCast(int row, vec3 origin, vec3 vector, float limit, bool localOnly,
            mat2x3 normals, out bool selfHit) {
    const vec4 miss = vec4(0, 0, 0, -1);
    selfHit = false;
    if (row == 0 || !(limit > 0.0) || !(dot(vector, vector) > 0.0)) {
        return miss;
    }
    mat3 rotation = mat3(lighting.worldToView);
    vec3 p = (lighting.worldToView * vec4(origin, 1.0)).xyz;
    vec3 d = rotation * vector;
    float bias = max(1e-6, abs(p.z) * 0.0000058);
    bool receiver = all(equal(origin, worldPosition));
    if (receiver && dot(vector, normals[1]) < 0.0) {
        selfHit = true;
        return vec4(normals[0], min(limit, bias));
    }

    /*
     * A negative horizontal scale selects parallel projection. Clip before
     * dividing by W so rays may enter the image from outside or behind it.
     */
    vec4 u = VkRecord(row + 1), v = VkRecord(row + 2);
    ivec2 extent = ivec2(int(u.w), int(v.w) / 3);
    vec2 size = vec2(extent);
    vec2 scale = vec2(abs(u.x), v.y);
    vec2 offset = vec2(u.z, v.z);
    bool ortho = u.x < 0.0;
    float w = ortho ? 1.0 : -p.z;
    float dw = ortho ? 0.0 : -d.z;
    vec2 start = scale * p.xy + offset * w;
    vec2 slope = scale * d.xy + offset * dw;
    vec2 span = vec2(0.0, limit);
    if (!VkClipCast(span, -p.z - 1e-6, -d.z) ||
        !VkClipCast(span, start.x, slope.x) ||
        !VkClipCast(span, start.y, slope.y) ||
        !VkClipCast(span, w - start.x, dw - slope.x) ||
        !VkClipCast(span, w - start.y, dw - slope.y)) {
        return miss;
    }
    vec2 first = (start + slope * span.x) / max(w + dw * span.x, 1e-6);
    vec2 last = (start + slope * span.y) / max(w + dw * span.y, 1e-6);
    vec2 width = abs(last - first) * size;
    int steps = min(64, 1 + int(max(width.x, width.y)));
    int page = int(VkRecord(row).x);
    ivec2 base = ivec2(VkRecord(row + 3).xy);
    vec2 depths = max(vec2(1e-6), -p.z - span * d.z);
    float previous = depths.x;
    float seed = dot(floor(first * size), vec2(0.06711056, 0.00583715));
    float jitter = fract(52.9829189 * fract(seed));

    /*
     * Use the visible receiver for ownership, even when the graph supplies
     * a different origin. Distinct faces may share the same placement.
     */
    vec3 source = receiver ? p : (lighting.worldToView * vec4(worldPosition, 1.0)).xyz;
    vec2 sourceUv = offset + scale * source.xy / (ortho ? 1.0 : max(-source.z, 1e-6));
    ivec2 ownerBase = base + ivec2(0, extent.y);
    ivec2 sourceCell = clamp(ivec2(sourceUv * size), ivec2(0), extent - 1);
    uint owner = VkCastWord(page, ownerBase + sourceCell);

    /*
     * March in screen coordinates with reciprocal depth in perspective.
     * A ray parallel to the optical axis still tests its full depth interval.
     */
    for (int i = 1; i <= steps; ++i) {
        float t = min(1.0, (float(i) + jitter) / float(steps));
        vec2 uv = mix(first, last, t);
        float z = ortho ? mix(depths.x, depths.y, t) : 1.0 / mix(1.0 / depths.x, 1.0 / depths.y, t);
        ivec2 cell = clamp(ivec2(uv * size), ivec2(0), extent - 1);
        float surface = uintBitsToFloat(VkCastWord(page, base + cell));
        float low = min(previous, z), high = max(previous, z);
        previous = z;
        if (surface <= 0.0 || surface < low - bias || surface > high + bias) {
            continue;
        }
        vec2 chart = (uv - offset) / scale;
        vec3 delta = vec3(chart * (ortho ? 1.0 : surface), -surface) - p;
        float travel = dot(delta, d);

        /*
         * A custom origin on a sampled surface has already moved past it
         * after the forward depth offset. Only the exact receiver has a
         * reliable entry normal for the immediate-hit path above.
         */
        if (travel <= bias || travel > limit + bias) {
            continue;
        }
        bool same = VkCastWord(page, ownerBase + cell) == owner;
        if (localOnly && !same) {
            continue;
        }
        selfHit = same;
        vec3 normal = VkCastNormal(VkCastWord(page, ownerBase + cell + ivec2(0, extent.y)));
        return vec4(normal, min(travel, limit));
    }
    return miss;
}
)shader";

}  // namespace XOS::Nerion::Detail

#endif
