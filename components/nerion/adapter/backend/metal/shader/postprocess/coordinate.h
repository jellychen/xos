/**
 * @file coordinate.h
 * @brief Depth-tested construction planes for Metal.
 */

#ifndef NXR_ADAPTER_METAL_COORDINATE_SHADER_H
#define NXR_ADAPTER_METAL_COORDINATE_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate analytic stroke coverage in local coordinates at raster resolution.
 */
inline constexpr auto metalCoordinateFragment = R"msl(

/*
 * Width occupies the high byte. The low bytes are authored sRGB, so
 * decode them once before blending into the View's linear attachment.
 */
float4 CoordinateStroke(float packedStyle) {
    uint bits = as_type<uint>(packedStyle);
    float3 rgb = float3(float((bits >> 16u) & 255u), float((bits >> 8u) & 255u),
                    float(bits & 255u)) / 255.0;
    float3 color = mix(rgb / 12.92, pow((rgb + 0.055) / 1.055, float3(2.4)),
                     step(float3(0.04045), rgb));
    uint code = bits >> 24u;
    uint width = code >= 129u ? code - 2u : code;
    return float4(color, width == 2u ? 0.0 : float(width) / 30.0);
}

/*
 * Intersect the stripe with the projected pixel footprint. Only the outer
 * pixel is softened, so broad strokes retain a solid center at every angle.
 */
float2 CoordinateCoverage(float2 distancePx, float2 width, float2 footprint) {
    float2 edge = (0.5 * width - distancePx) / footprint + 0.5;
    float2 area = clamp(min(width / footprint, edge), 0.0, 1.0);

    /*
     * Linear area conserves the total opacity of a subpixel stroke as it
     * slides between adjacent rows. A second easing curve would dim it.
     */
    return area;
}

/*
 * The two components are line equations in raster space. Use the Euclidean
 * normal length to measure width, and the pixel square for antialiasing.
 */
float4 CoordinateMetric(float2 dx, float2 dy) {
    float2 inverseLength = rsqrt(max(dx * dx + dy * dy, float2(1e-24)));
    float2 footprint = max((abs(dx) + abs(dy)) * inverseLength, float2(1.0));
    return float4(inverseLength, footprint);
}

/*
 * Select a cell in world units, then measure the two closest lines in
 * pixels. Hold the selected cell fixed when evaluating its normal.
 * When several cells fall into one pixel, converge on the mean ink
 * coverage before fading this level out. This avoids a dark band along
 * the horizon as the individual strokes become too close to resolve.
 */
float CoordinateLevel(float2 point, float3 projected, float3 dx, float3 dy,
                      float spacing, float width) {
    float2 cell = floor(point / spacing + 0.5) * spacing;
    float4 metric = CoordinateMetric(dx.xy - cell * dx.z, dy.xy - cell * dy.z);
    float2 edge = abs(projected.xy - cell * projected.z) * metric.xy;
    float2 period = metric.xy * (spacing * abs(projected.z));
    float2 lines = CoordinateCoverage(edge, float2(width), metric.zw);
    float2 average = width / max(period, float2(width));
    average *= smoothstep(float2(0.0), float2(width + 2.0), period);
    float2 resolved = smoothstep(float2(width + 2.0), float2(width + 8.0), period);
    lines = mix(average, lines, resolved);
    return max(lines.x, lines.y);
}

/*
 * The caller permutes the plane normal into Z. Take derivatives before
 * testing visibility so neighboring fragments agree along occluder edges.
 */
float4 CoordinatePlane(float3 origin, float3 direction, float4 plane, float2 depth,
                     float sceneDepth, float radius, float3 widths) {
    if (plane.z == 0.0) {
        return float4(0.0);
    }
    float denominator = abs(direction.z) > 1e-12 ? direction.z : 1e-12;
    float t = -origin.z / denominator;

    /*
     * For a local line x = c, its projected equation is Q.x - c * Q.z = 0.
     * Both camera types give an affine Q in screen space. Differentiate
     * before division to keep a fixed width even across a steep depth change.
     */
    float3 projected = float3(origin.xy * direction.z - origin.z * direction.xy, direction.z);
    float3 dx = dfdx(projected);
    float3 dy = dfdy(projected);
    float2 point = projected.xy / denominator;
    float z = depth.x + depth.y * (depth.y > 0.0 ? t : 1.0 / max(t, 1e-12));
    float falloff = 1.0 - length(point - plane.xy) / radius;
    if (t < 0.0 || z < 0.0 || z > sceneDepth || falloff <= 0.0 ||
        abs(direction.z) <= 1e-12) {
        return float4(0.0);
    }

    /*
     * Shift the same three origin-anchored steps through powers of ten.
     * The large step becomes the next medium step at full strength, and
     * the medium one becomes the next fine step without a brightness jump.
     */
    float width = widths.z;
    float lattice = 0.0;
    if (width > 0.0) {
        float fine = CoordinateLevel(point, projected, dx, dy, plane.z, width);
        float medium = CoordinateLevel(point, projected, dx, dy, plane.z * 10.0, width);
        float major = CoordinateLevel(point, projected, dx, dy, plane.z * 100.0, width);
        float minorInk = max(medium * (1.0 - 0.3 * plane.w), fine * (0.7 - 0.7 * plane.w));
        lattice = max(major, minorInk);
    }
    float4 axesMetric = CoordinateMetric(dx.yx, dy.yx);
    float2 axes = CoordinateCoverage(abs(projected.yx) * axesMetric.xy, widths.xy, axesMetric.zw);

    /*
     * Ease grazing views and distant cells without a hard cut at the radius.
     */
    float grazing = 1.0 - abs(normalize(direction).z);
    float facing = 1.0 - grazing * grazing * grazing;
    float distanceFade = falloff * falloff * (3.0 - 2.0 * falloff);
    return float4(axes, 0.0, lattice) * (distanceFade * facing);
}

fragment float4 CoordinateFragment(Varying in [[stage_in]],
                                   constant float4* guide [[buffer(0)]],
                                   texture2d<float> image [[texture(0)]],
                                   depth2d<float> depthImage [[texture(1)]]) {
    constexpr sampler nearest(address::clamp_to_edge, filter::nearest);
    float2 uv = in.uv;
    float4 base = image.sample(nearest, uv);
    float sceneDepth = depthImage.sample(nearest, uv);
    float2 offset = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    float3 delta = offset.x * guide[2].xyz + offset.y * guide[3].xyz;
    float2 depth = float2(guide[0].w, guide[1].w);
    float3 origin = guide[0].xyz;
    float3 direction = guide[1].xyz;
    if (depth.y > 0.0) {
        origin += delta;
    } else {
        direction += delta;
    }

    /*
     * All three planes test the same immutable scene depth. Collect X, Y, Z
     * and grid masks separately so a crossing cell cannot tint an axis.
     */
    float radius = guide[2].w;
    uint alpha = uint(guide[3].w);
    float2 opacity = float2(float(alpha & 4095u), float(alpha >> 12u)) / 4095.0;
    float4 grid = CoordinateStroke(guide[7].x);
    float4 x = CoordinateStroke(guide[7].y);
    float4 y = CoordinateStroke(guide[7].z);
    float4 z = CoordinateStroke(guide[7].w);
    float4 xy = CoordinatePlane(origin, direction, guide[4], depth,
                              sceneDepth, radius, float3(x.w, y.w, grid.w));
    float4 xz = CoordinatePlane(origin.xzy, direction.xzy, guide[5], depth,
                              sceneDepth, radius, float3(x.w, z.w, grid.w));
    float4 yz = CoordinatePlane(origin.yzx, direction.yzx, guide[6], depth,
                              sceneDepth, radius, float3(y.w, z.w, grid.w));
    float4 masks = max(xy, max(xz.xzyw, yz.zxyw));

    /*
     * Max coverage avoids double darkening of shared axes. Only the
     * uncovered part of the lattice can contribute its neutral color.
     */
    float3 axes = masks.xyz * opacity.y;
    float axis = max(axes.x, max(axes.y, axes.z));
    float coverage = max(axis, masks.w * opacity.x);
    float3 tint = axes.x >= axes.y ? x.rgb : y.rgb;
    float3 color = (axes.z > max(axes.x, axes.y) ? z.rgb : tint) * axis;
    color += grid.rgb * (coverage - axis);
    return float4(color, coverage) + base * (1.0 - coverage);
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
