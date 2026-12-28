/**
 * @file closure-occlusion.h
 * @brief Evaluate material visibility in view-space slices on OpenGL ES 3.0.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_CLOSURE_OCCLUSION_H
#define NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_CLOSURE_OCCLUSION_H

namespace XOS::Nerion::Detail {

/**
 * @brief Run after the image helpers to reuse the material samplers and atlas addressing.
 */
inline constexpr auto kGlesClosureOcclusion = R"glsl(
/*
 * The octahedron and search flags fit exactly in one highp float.
 * Reserve 0 for the mesh normal and 262143 for a connected zero vector.
 */
highp float NxrOctahedron(highp vec3 v) {
    float peak = max(abs(v.z), max(abs(v.x), abs(v.y)));
    if (isinf(peak) || !(peak > 0.0)) {
        return 262143.0;
    }
    v /= peak;
    vec2 p = v.xy / (abs(v.x) + abs(v.y) + abs(v.z));
    if (v.z < 0.0) {
        vec2 s = vec2(v.x < 0.0 ? -1.0 : 1.0, v.y < 0.0 ? -1.0 : 1.0);
        p = s * (1.0 - abs(p.yx));
    }
    return dot(round(p * 255.0) + 255.0, vec2(1, 512)) + 1.0;
}

/*
 * Unfold a connected octahedral coordinate in world space before
 * applying the view rotation.
 */
vec3 NxrHorizonNormal(int n, vec3 mesh) {
    if (n == 0) {
        return mesh;
    }
    vec2 xy = (vec2((n - 1) % 512, (n - 1) / 512) - 255.0) / 255.0;
    float z = 1.0 - abs(xy.x) - abs(xy.y);
    vec2 correction = mix(vec2(-1), vec2(1), lessThan(xy, vec2(0))) * max(-z, 0.0);
    return normalize(vec3(xy + correction, z));
}

/*
 * Per-fragment depth descriptor. The start and extent are texels on the
 * page, whereas uv and scale address only the original depth rectangle.
 */
struct NxrDepthChart {
    int slot;
    ivec2 start;
    ivec2 extent;
    vec2 uv;
    vec2 scale;
    vec3 position;
    vec3 eye;
    float jitter;
    int taps;
    bool ortho;
    bool invert;
};

/*
 * The RGBA8 page stores linear camera Z as four bytes. Decode individual
 * level-zero texels, even when the page also contains filtered image maps.
 */
float NxrChartDepth(NxrDepthChart chart, vec2 uv) {
    ivec2 pixel = ivec2(uv * vec2(chart.extent));
    uvec4 b = uvec4(round(NxrTap(chart.slot, 0, chart.start, chart.extent, pixel) * 255.0));
    return uintBitsToFloat(b.x | (b.y << 8u) | (b.z << 16u) | (b.w << 24u));
}

/*
 * In parallel projection the viewing ray is +Z. Evaluate both equal-area
 * rings together so neither texture address depends on the other fetch.
 * The first sky hit still terminates a half slice in near-to-far order.
 */
float NxrInsidePair(NxrDepthChart chart, vec2 stepUV, vec2 dir, float unit, float stop) {
    vec2 travel = sqrt(vec2(0.25, 0.75)) * stop;
    vec2 depth = vec2(NxrChartDepth(chart, chart.uv + stepUV * travel.x),
                      NxrChartDepth(chart, chart.uv + stepUV * travel.y));
    vec2 dz = -(depth - depth * 4.8e-7) - chart.position.z;
    vec2 radius = unit * travel;
    vec2 x = dir.x * radius;
    vec2 y = dir.y * radius;
    vec2 cosine = dz * inversesqrt(max(x * x + y * y + dz * dz, vec2(1e-30)));
    float farCosine = depth.y == 0.0 ? -0.8660254 : cosine.y;
    return depth.x == 0.0 ? -0.8660254 : min(cosine.x, farCosine);
}

/*
 * Space inverted taps uniformly in disk area, reserving additional
 * samples close to the receiver only for outward searches.
 */
float NxrTraceHalf(NxrDepthChart chart, vec2 stepUV, vec2 dir,
                   float unit, float stop, float radius) {
    float horizon = chart.invert ? 1.0 : -1.0;
    float travel = 0.0;
    for (int tap = 0; tap < chart.taps && travel < stop; ++tap) {
        if (chart.invert) {
            float area = (float(tap) + 0.5) / float(chart.taps);
            travel = max(1.0, sqrt(area) * stop);
        } else {
            float d = (float(tap) + chart.jitter) / float(chart.taps);
            travel = float(tap + 1) + d * d * stop;
        }
        float depth = NxrChartDepth(chart, chart.uv + stepUV * travel);
        if (depth == 0.0) {
            /*
             * Approximate a partially covered sky texel in one frame. Its
             * squared cosine contributes three quarters of full occlusion.
             */
            if (chart.invert) {
                return min(-0.8660254, horizon);
            }
            continue;
        }
        depth += depth * (chart.invert ? -4.8e-7 : 4.8e-7);
        vec2 xy = dir * (unit * travel);
        if (!chart.ortho) {
            float z = -chart.position.z;
            xy = xy * (depth / z) + chart.position.xy * ((depth - z) / z);
        }
        vec3 ray = vec3(xy, -depth - chart.position.z);
        float squared = dot(ray, ray);
        float cosine = dot(chart.eye, ray) * inversesqrt(max(1e-30, squared));
        if (chart.invert) {
            horizon = min(horizon, cosine);
        } else {
            float weight = max(1.0 - squared / (radius * radius), 0.0);
            horizon += max(cosine - horizon, 0.0) * weight;
        }
    }
    return horizon;
}

/*
 * Both halves of a slice advance by the same distance per texel. Each
 * clips against its own screen edge and rejects spans of two texels or less.
 */
vec2 NxrHorizon(NxrDepthChart chart, vec2 direction, float radius) {
    vec2 slope = direction * chart.scale;
    vec2 rate = abs(slope * vec2(chart.extent));
    float unit = 1.0 / max(rate.x, rate.y);
    vec2 stride = slope * unit;
    vec2 result = vec2(chart.invert ? 1.0 : -1.0);
    for (int side = 0; side < 2; ++side) {
        vec2 stepUV = side == 0 ? stride : -stride;
        vec2 border = mix(1.0 - chart.uv, chart.uv, lessThan(stepUV, vec2(0)));
        vec2 steps = border / max(abs(stride), vec2(1e-20));
        float stop = min(min(steps.x, steps.y), radius / unit) - 1.0;
        if (stop <= 2.0) {
            continue;
        }
        vec2 dir = side == 0 ? direction : -direction;
        if (chart.ortho && chart.invert && chart.taps == 2) {
            result[side] = NxrInsidePair(chart, stepUV, dir, unit, stop);
        } else {
            result[side] = NxrTraceHalf(chart, stepUV, dir, unit, stop, radius);
        }
    }
    return result;
}

/*
 * Clip the angular range to each normal's hemisphere before applying
 * the cosine-weighted integral over the pair of visible arcs.
 */
vec2 NxrHemisphere(vec2 angles, float tilt, bool invert) {
    vec2 bound = vec2(1.52079633, -1.52079633) + tilt;
    return invert ? vec2(max(angles.x, bound.x), min(angles.y, bound.y))
                  : vec2(min(angles.x, bound.x), max(angles.y, bound.y));
}

/*
 * Decode the graph operands once and average the signed horizon pairs
 * in camera space. A negative horizontal scale marks parallel projection.
 */
float NxrScreenVisibility(int row, float radius, int code, mat2x3 normals) {
    if (row == 0 || (code & 262143) == 262143 || !(radius > 0.0)) {
        return 1.0;
    }
    vec3 normal = NxrHorizonNormal(code & 262143, normals[0]);
    float fallback = 0.5 + 0.5 * dot(normal, normals[1]);
    NxrDepthChart chart;
    chart.position = (lighting.worldToView * vec4(worldPosition, 1)).xyz;
    if (chart.position.z >= 0.0) {
        return fallback;
    }
    vec4 x = NxrRow(row + 1), y = NxrRow(row + 2);
    chart.slot = int(NxrRow(row).x);
    chart.start = ivec2(NxrRow(row + 3).xy);
    chart.extent = ivec2(x.w, y.w);
    chart.ortho = x.x < 0.0;
    chart.invert = (code >> 23) != 0;
    chart.taps = 1 + ((code >> 18) & 31);
    int slices = chart.invert && chart.taps >= 2 ? 4 : 2;
    if (slices == 4) {
        chart.taps = (chart.taps + 1) / 2;
    }
    chart.eye = chart.ortho ? vec3(0, 0, 1) : normalize(-chart.position);
    chart.scale = vec2(abs(x.x), y.y) / (chart.ortho ? 1.0 : -chart.position.z);
    chart.uv = vec2(x.z, y.z) + chart.position.xy * chart.scale;
    vec2 pixel = floor(chart.uv * vec2(chart.extent));
    chart.jitter = fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
    float turn = 1.57079633 * fract(chart.jitter + 0.37);
    vec2 direction = vec2(cos(turn), sin(turn));
    vec3 n = mat3(lighting.worldToView) * normal;
    vec3 g = mat3(lighting.worldToView) * normals[1];
    bool headOn = dot(n, chart.eye) > 0.999999 && dot(g, chart.eye) > 0.999999;
    float sum = 0.0;
    bool empty = true;
    for (int i = 0; i < slices; ++i) {
        vec2 axis = direction;
        vec2 perpendicular = vec2(-axis.y, axis.x);
        direction = slices == 2 ? perpendicular : (perpendicular + axis) * 0.70710678;
        vec2 h = NxrHorizon(chart, axis, radius);
        empty = empty && all(equal(h, vec2(chart.invert ? 1.0 : -1.0)));

        /*
         * For aligned normals the integral reduces to squared cosines.
         * sin(0.05) is the cosine of the biased hemisphere limit.
         */
        if (headOn) {
            vec2 c = chart.invert ? min(h, 0.04997917) : max(h, 0.04997917);
            sum += 1.0 - dot(c, c) * 0.5;
            continue;
        }
        vec2 angles = vec2(1, -1) * acos(clamp(h, -1.0, 1.0));
        vec3 tangent = normalize(cross(cross(chart.eye, vec3(axis, 0)), chart.eye));
        vec2 ns = vec2(dot(n, tangent), dot(n, chart.eye));
        vec2 ng = vec2(dot(g, tangent), dot(g, chart.eye));
        float weight = length(ns);
        ns /= max(weight, 1e-20);
        ng /= max(length(ng), 1e-20);
        ns.y = clamp(ns.y, 0.0, 1.0);
        float tilt = sign(ns.x) * acos(ns.y);
        float limit = sign(ng.x) * acos(clamp(ng.y, 0.0, 1.0));
        angles = NxrHemisphere(NxrHemisphere(angles, tilt, chart.invert), limit, chart.invert);
        vec2 arc = ns.y + 2.0 * ns.x * angles - cos(2.0 * angles - tilt);
        sum += 0.25 * weight * (arc.x + arc.y);
    }
    return empty ? fallback : sum / float(slices);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif
