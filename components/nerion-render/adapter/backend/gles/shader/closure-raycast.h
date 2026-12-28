/**
 * @file closure-raycast.h
 * @brief Screen-space material rays using a GLES atlas of depth, object IDs and normals.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_CLOSURE_RAYCAST_H
#define NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_CLOSURE_RAYCAST_H

namespace XOS::Nerion::Detail {

/**
 * @brief Clip and march the visible ray segment without allocating a new sampler or pipeline.
 * @details Append after the depth chart decoder and before the signal interpreter.
 */
inline constexpr auto kGlesClosureRaycast = R"glsl(
/*
 * Keep the half-space p + t*d >= 0. Parallel rays outside the camera
 * cannot enter the depth rectangle, even with an arbitrarily long limit.
 */
bool NxrRayClip(float p, float d, inout vec2 interval) {
    if (abs(d) < 1e-8) {
        return p >= 0.0;
    }
    float at = -p / d;
    if (d > 0.0) {
        interval.x = max(interval.x, at);
    } else {
        interval.y = min(interval.y, at);
    }
    return interval.x < interval.y;
}

/*
 * For material rays the chart retains the projection center and the
 * undivided scale. Depth is positive even though camera forward is -Z.
 */
vec3 NxrRayPoint(NxrDepthChart chart, vec2 uv, float depth) {
    vec2 xy = (uv - chart.uv) / chart.scale;
    return vec3(xy * (chart.ortho ? 1.0 : depth), -depth);
}

/*
 * The depth page contains float bits, so the hardware must never filter
 * its four byte channels. Interpolate decoded depths in projection space.
 * Fetch the remaining three neighbors only for a potential intersection.
 */
float NxrRayLinearDepth(NxrDepthChart chart, vec2 uv, float center) {
    vec2 extent = vec2(chart.extent);
    vec2 delta = fract(uv * extent) - 0.5;
    vec2 stride = sign(delta) / extent;
    vec4 depths = vec4(center,
                       NxrChartDepth(chart, uv + vec2(stride.x, 0.0)),
                       NxrChartDepth(chart, uv + vec2(0.0, stride.y)),
                       NxrChartDepth(chart, uv + stride));
    if (any(lessThanEqual(depths, vec4(0.0)))) {
        return center;
    }
    if (!chart.ortho) {
        depths = 1.0 / depths;
    }
    vec2 rows = mix(depths.xz, depths.yw, abs(delta.x));
    float depth = mix(rows.x, rows.y, abs(delta.y));
    return chart.ortho ? depth : 1.0 / depth;
}

/*
 * Address an attribute at the same logical texel as the depth test.
 * Shift the page origin before clamping to a single layer. This keeps
 * edge samples inside the selected rectangle even on shared atlas pages.
 */
uvec4 NxrRayAttribute(NxrDepthChart chart, vec2 uv, int layer) {
    ivec2 start = chart.start + ivec2(0, layer * chart.extent.y);
    ivec2 pixel = ivec2(uv * vec2(chart.extent));
    vec4 texel = NxrTap(chart.slot, 0, start, chart.extent, pixel);
    return uvec4(round(texel * 255.0));
}

/*
 * Preserve all 32 bits of the placement ID, including values that cannot
 * be stored exactly in a floating-point signal register.
 */
uint NxrRayInstance(NxrDepthChart chart, vec2 uv) {
    uvec4 b = NxrRayAttribute(chart, uv, 1);
    return b.x | (b.y << 8u) | (b.z << 16u) | (b.w << 24u);
}

/*
 * The final layer stores two little-endian UNORM16 octahedral coordinates.
 * The captured smooth normal already faces the camera in world space.
 */
vec3 NxrRayNormal(NxrDepthChart chart, vec2 uv) {
    uvec4 b = NxrRayAttribute(chart, uv, 2);
    vec2 xy = vec2(b.x | (b.y << 8u), b.z | (b.w << 8u)) * (2.0 / 65535.0) - 1.0;
    float z = 1.0 - abs(xy.x) - abs(xy.y);
    vec2 fold = mix(vec2(-1), vec2(1), lessThan(xy, vec2(0))) * max(-z, 0.0);
    return normalize(vec3(xy + fold, z));
}

/*
 * Return the world normal in XYZ and the projected distance in W.
 * A negative parameter marks a miss, leaving the original length socket intact.
 */
vec4 NxrScreenRaycast(int row, vec3 position, vec3 direction, float limit,
                      bool onlyLocal, mat2x3 normals, out bool selfHit) {
    const vec4 miss = vec4(0, 0, 0, -1);
    selfHit = false;
    if (row == 0 || !(limit > 0.0) || !(dot(direction, direction) > 0.0)) {
        return miss;
    }

    /*
     * The graph normalizes its direction before staging. Preserve that
     * length when transforming to the camera basis and projecting hits.
     * Rays entering the current surface see its prepass layer immediately.
     */
    vec3 start = (lighting.worldToView * vec4(position, 1)).xyz;
    vec3 axis = mat3(lighting.worldToView) * direction;
    bool onSurface = all(equal(position, worldPosition));
    float bias = max(1e-7, abs(start.z) * 4.0e-6);
    if (onSurface && dot(direction, normals[1]) < -1e-6) {
        selfHit = true;
        return vec4(normals[0], min(bias, limit));
    }

    /*
     * Project X and Y in the unadjusted chart. The scene matrix supplies
     * homogeneous Z and W, which retain camera near and far clipping even
     * for a reflected camera or a viewport that occupies part of the target.
     */
    vec4 x = NxrRow(row + 1), y = NxrRow(row + 2);
    NxrDepthChart chart;
    chart.slot = int(NxrRow(row).x);
    chart.start = ivec2(NxrRow(row + 3).xy);
    chart.extent = ivec2(int(x.w), int(y.w) / 3);
    chart.uv = vec2(x.z, y.z);
    chart.scale = vec2(abs(x.x), y.y);
    chart.ortho = x.x < 0.0;
    chart.position = (lighting.worldToView * vec4(worldPosition, 1)).xyz;
    chart.eye = chart.ortho ? vec3(0, 0, 1) : NxrUnit(-chart.position);
    chart.jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    chart.taps = 64;
    chart.invert = false;
    vec2 zw = (lighting.worldToClip * vec4(position, 1)).zw;
    vec2 dz = (lighting.worldToClip * vec4(direction, 0)).zw;
    vec2 p = chart.scale * start.xy + chart.uv * zw.y;
    vec2 d = chart.scale * axis.xy + chart.uv * dz.y;
    vec2 range = vec2(0.0, limit);
    if (!NxrRayClip(zw.x, dz.x, range) ||
        !NxrRayClip(zw.y - zw.x, dz.y - dz.x, range) ||
        !NxrRayClip(p.x, d.x, range) || !NxrRayClip(p.y, d.y, range) ||
        !NxrRayClip(zw.y - p.x, dz.y - d.x, range) ||
        !NxrRayClip(zw.y - p.y, dz.y - d.y, range)) {
        return miss;
    }

    /*
     * Self is relative to the shaded fragment, even when the supplied
     * origin projects onto a different object or lies outside the viewport.
     * Global rays also need this ID for their independent self-hit socket.
     */
    float receiverW = chart.ortho ? 1.0 : -chart.position.z;
    vec2 receiverUv = chart.uv + chart.scale * chart.position.xy / receiverW;
    uint receiverId = NxrRayInstance(chart, receiverUv);
    if (onlyLocal && receiverId == 0u) {
        return miss;
    }

    /*
     * Bias the clipped start in the direction of travel. Even a ray that
     * occupies a single texel needs one depth interval test.
     */
    range.x += min(bias, (range.y - range.x) * 0.5);
    vec3 beginPoint = start + axis * range.x;
    vec3 endPoint = start + axis * range.y;
    vec2 depths = -vec2(beginPoint.z, endPoint.z);
    if (any(lessThanEqual(depths, vec2(0)))) {
        return miss;
    }
    vec2 uv0 = chart.uv + chart.scale * beginPoint.xy / (chart.ortho ? 1.0 : depths.x);
    vec2 uv1 = chart.uv + chart.scale * endPoint.xy / (chart.ortho ? 1.0 : depths.y);
    vec2 span = abs(uv1 - uv0) * vec2(chart.extent);
    int steps = min(chart.taps, int(max(span.x, span.y)) + 1);
    float previous = depths.x;
    bool forward = depths.y > depths.x;
    if (!chart.ortho) {
        depths = 1.0 / depths;
    }

    /*
     * March in screen order. The previous interval and a subpixel thickness
     * cover slanted surfaces without accepting an isolated depth discontinuity.
     */
    vec2 units = 1.0 / abs(chart.scale * vec2(chart.extent));
    float unit = max(units.x, units.y);
    int last = max(1, steps - 1);
    for (int stepIndex = 1; stepIndex <= last; ++stepIndex) {
        float t = min(float(stepIndex) + chart.jitter, float(last)) / float(steps);
        vec2 uv = mix(uv0, uv1, t);
        float z = mix(depths.x, depths.y, t);
        z = chart.ortho ? z : 1.0 / z;
        float pixel = unit * (chart.ortho ? 1.0 : z);
        float thickness = min(0.2, pixel) * (0.5 + 0.5 * chart.jitter);
        float low = (forward ? min(z - thickness, previous) : z - thickness) - bias;
        float high = (forward ? z : max(z, previous)) + bias;
        previous = forward ? z - thickness : z;
        float depth = NxrChartDepth(chart, uv);
        if (!(depth > 0.0 && depth >= low && depth <= high)) {
            continue;
        }
        uint instance = NxrRayInstance(chart, uv);
        bool same = instance == receiverId && receiverId != 0u;
        if (onlyLocal && !same) {
            previous = z;
            continue;
        }
        float linearDepth = NxrRayLinearDepth(chart, uv, depth);
        if (linearDepth < low || linearDepth > high) {
            continue;
        }

        /*
         * Suppress a departure from the exact origin, not a whole object.
         * A different visible face of the same mesh remains a valid hit
         * and supplies its own interpolated normal from the third layer.
         */
        vec3 point = NxrRayPoint(chart, uv, depth);
        float distanceAlong = dot(point - start, axis);
        if (distanceAlong < range.x - bias || distanceAlong > range.y + bias) {
            continue;
        }
        vec3 normal = NxrRayNormal(chart, uv);
        if (distanceAlong <= bias && (onSurface || dot(normal, direction) >= 0.0)) {
            continue;
        }
        selfHit = same;
        return vec4(normal, clamp(distanceAlong, range.x, range.y));
    }
    return miss;
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_CLOSURE_RAYCAST_H
