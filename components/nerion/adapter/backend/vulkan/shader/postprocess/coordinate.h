/**
 * @file coordinate.h
 * @brief Depth-tested construction planes for Vulkan.
 */

#ifndef NXR_ADAPTER_VULKAN_COORDINATE_SHADER_H
#define NXR_ADAPTER_VULKAN_COORDINATE_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate analytic stroke coverage in local coordinates at raster resolution.
 */
inline constexpr auto vulkanCoordinateFragment = R"glsl(#version 450
layout(set = 0, binding = 0) uniform sampler2D image;
layout(set = 0, binding = 1) uniform sampler2D depthImage;
layout(push_constant) uniform CoordinateControls { vec4 guide[8]; };
layout(location = 0) in vec2 texcoord;
layout(location = 0) out vec4 outputColor;

/*
 * Width occupies the high byte. The low bytes are authored sRGB, so
 * decode them once before blending into the View's linear attachment.
 */
vec4 CoordinateStroke(float packedStyle) {
    uint bits = floatBitsToUint(packedStyle);
    vec3 rgb = vec3(float((bits >> 16u) & 255u), float((bits >> 8u) & 255u),
                    float(bits & 255u)) / 255.0;
    vec3 color = mix(rgb / 12.92, pow((rgb + 0.055) / 1.055, vec3(2.4)),
                     step(vec3(0.04045), rgb));
    uint code = bits >> 24u;
    uint width = code >= 129u ? code - 2u : code;
    return vec4(color, width == 2u ? 0.0 : float(width) / 30.0);
}

/*
 * Intersect the stripe with the projected pixel footprint. Only the outer
 * pixel is softened, so broad strokes retain a solid center at every angle.
 */
vec2 CoordinateCoverage(vec2 distancePx, vec2 width, vec2 footprint) {
    vec2 edge = (0.5 * width - distancePx) / footprint + 0.5;
    vec2 area = clamp(min(width / footprint, edge), 0.0, 1.0);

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
vec4 CoordinateMetric(vec2 dx, vec2 dy) {
    vec2 inverseLength = inversesqrt(max(dx * dx + dy * dy, vec2(1e-24)));
    vec2 footprint = max((abs(dx) + abs(dy)) * inverseLength, vec2(1.0));
    return vec4(inverseLength, footprint);
}

/*
 * Select a cell in world units, then measure the two closest lines in
 * pixels. Hold the selected cell fixed when evaluating its normal.
 * When several cells fall into one pixel, converge on the mean ink
 * coverage before fading this level out. This avoids a dark band along
 * the horizon as the individual strokes become too close to resolve.
 */
float CoordinateLevel(vec2 point, vec3 projected, vec3 dx, vec3 dy,
                      float spacing, float width) {
    vec2 cell = floor(point / spacing + 0.5) * spacing;
    vec4 metric = CoordinateMetric(dx.xy - cell * dx.z, dy.xy - cell * dy.z);
    vec2 edge = abs(projected.xy - cell * projected.z) * metric.xy;
    vec2 period = metric.xy * (spacing * abs(projected.z));
    vec2 lines = CoordinateCoverage(edge, vec2(width), metric.zw);
    vec2 average = width / max(period, vec2(width));
    average *= smoothstep(vec2(0.0), vec2(width + 2.0), period);
    vec2 resolved = smoothstep(vec2(width + 2.0), vec2(width + 8.0), period);
    lines = mix(average, lines, resolved);
    return max(lines.x, lines.y);
}

/*
 * The caller permutes the plane normal into Z. Take derivatives before
 * testing visibility so neighboring fragments agree along occluder edges.
 */
vec4 CoordinatePlane(vec3 origin, vec3 direction, vec4 plane, vec2 depth,
                     float sceneDepth, float radius, vec3 widths) {
    if (plane.z == 0.0) {
        return vec4(0.0);
    }
    float denominator = abs(direction.z) > 1e-12 ? direction.z : 1e-12;
    float t = -origin.z / denominator;

    /*
     * For a local line x = c, its projected equation is Q.x - c * Q.z = 0.
     * Both camera types give an affine Q in screen space. Differentiate
     * before division to keep a fixed width even across a steep depth change.
     */
    vec3 projected = vec3(origin.xy * direction.z - origin.z * direction.xy, direction.z);
    vec3 dx = dFdx(projected);
    vec3 dy = dFdy(projected);
    vec2 point = projected.xy / denominator;
    float z = depth.x + depth.y * (depth.y > 0.0 ? t : 1.0 / max(t, 1e-12));
    float falloff = 1.0 - length(point - plane.xy) / radius;
    if (t < 0.0 || z < 0.0 || z > sceneDepth || falloff <= 0.0 ||
        abs(direction.z) <= 1e-12) {
        return vec4(0.0);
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
    vec4 axesMetric = CoordinateMetric(dx.yx, dy.yx);
    vec2 axes = CoordinateCoverage(abs(projected.yx) * axesMetric.xy, widths.xy, axesMetric.zw);

    /*
     * Ease grazing views and distant cells without a hard cut at the radius.
     */
    float grazing = 1.0 - abs(normalize(direction).z);
    float facing = 1.0 - grazing * grazing * grazing;
    float distanceFade = falloff * falloff * (3.0 - 2.0 * falloff);
    return vec4(axes, 0.0, lattice) * (distanceFade * facing);
}

void main() {
    vec2 uv = texcoord;
    vec4 base = texture(image, uv);
    float sceneDepth = texture(depthImage, uv).r;
    vec2 offset = uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
    vec3 delta = offset.x * guide[2].xyz + offset.y * guide[3].xyz;
    vec2 depth = vec2(guide[0].w, guide[1].w);
    vec3 origin = guide[0].xyz;
    vec3 direction = guide[1].xyz;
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
    vec2 opacity = vec2(float(alpha & 4095u), float(alpha >> 12u)) / 4095.0;
    vec4 grid = CoordinateStroke(guide[7].x);
    vec4 x = CoordinateStroke(guide[7].y);
    vec4 y = CoordinateStroke(guide[7].z);
    vec4 z = CoordinateStroke(guide[7].w);
    vec4 xy = CoordinatePlane(origin, direction, guide[4], depth,
                              sceneDepth, radius, vec3(x.w, y.w, grid.w));
    vec4 xz = CoordinatePlane(origin.xzy, direction.xzy, guide[5], depth,
                              sceneDepth, radius, vec3(x.w, z.w, grid.w));
    vec4 yz = CoordinatePlane(origin.yzx, direction.yzx, guide[6], depth,
                              sceneDepth, radius, vec3(y.w, z.w, grid.w));
    vec4 masks = max(xy, max(xz.xzyw, yz.zxyw));

    /*
     * Max coverage avoids double darkening of shared axes. Only the
     * uncovered part of the lattice can contribute its neutral color.
     */
    vec3 axes = masks.xyz * opacity.y;
    float axis = max(axes.x, max(axes.y, axes.z));
    float coverage = max(axis, masks.w * opacity.x);
    vec3 tint = axes.x >= axes.y ? x.rgb : y.rgb;
    vec3 color = (axes.z > max(axes.x, axes.y) ? z.rgb : tint) * axis;
    color += grid.rgb * (coverage - axis);
    outputColor = vec4(color, coverage) + base * (1.0 - coverage);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
