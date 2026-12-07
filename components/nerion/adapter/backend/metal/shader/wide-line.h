/**
 * @file wide-line.h
 * @brief Instanced wide-line expansion and fragment coverage for Metal.
 */

#ifndef NXR_ADAPTER_METAL_WIDE_LINE_H
#define NXR_ADAPTER_METAL_WIDE_LINE_H

namespace XOS::Nerion::Detail {

/**
 * @brief Rasterize one logical-pixel or world-unit stroke for each packed endpoint pair.
 */
inline constexpr auto metalWideLine = R"msl(
struct WideLineInstance {
    packed_float3 start;
    packed_float3 end;
    packed_float4 startColor;
    packed_float4 endColor;
    packed_float2 distances;
};

struct WideLineControls {
    float4x4 transform;
    float4 tint;
    float4 raster;
    float4 dash;
    float4 projection;
};

struct WideLineVarying {
    float4 position [[position]];
    float2 shape;
    float lineDistance;
    float4 color;
    float3 eyePosition;
    float3 strokeStart [[flat]];
    float3 strokeEnd [[flat]];
};

float3 WideLineEyePosition(float4 clip, bool ortho, constant WideLineControls& controls) {
    if (ortho) {
        return float3(clip.xy / controls.projection.xy, clip.z * controls.projection.z);
    }
    return float3((clip.xy - controls.projection.zw * clip.w) / controls.projection.xy, -clip.w);
}

vertex WideLineVarying WideLineVertex(
    uint id [[vertex_id]], uint instance [[instance_id]],
    device const WideLineInstance* lines [[buffer(0)]],
    constant WideLineControls& controls [[buffer(1)]]) {
    uint row = id / 2;
    bool start = row < 2;
    bool cap = row == 0 || row == 3;
    float side = (id & 1) == 0 ? -1.0 : 1.0;
    int flags = int(controls.raster.w);
    bool dashed = (flags & 1) != 0;
    bool world = (flags & 2) != 0;
    bool ortho = (flags & 16) != 0;
    bool antialias = (flags & 32) != 0;
    device const auto& segment = lines[instance];
    float4 a = controls.transform * float4(float3(segment.start), 1.0);
    float4 b = controls.transform * float4(float3(segment.end), 1.0);
    float2 distances = float2(segment.distances);
    bool trimA = a.z < 0.0;
    bool trimB = b.z < 0.0;
    WideLineVarying out{};
    out.position = float4(2, 2, 2, 1);
    out.shape = float2(side, start ? -(cap ? 2.0 : 1.0) : (cap ? 2.0 : 1.0));
    out.color = controls.tint;
    if (trimA && trimB) {
        return out;
    }
    if (world) {
        out.strokeStart = WideLineEyePosition(a, ortho, controls);
        out.strokeEnd = WideLineEyePosition(b, ortho, controls);
    }
    // Clip the centerline before dividing by W, interpolating its local dash distance.
    if (trimA || trimB) {
        float t = a.z / (a.z - b.z);
        float4 clipped = mix(a, b, t);
        clipped.z = 0.0;
        float distance = mix(distances.x, distances.y, t);
        if (trimA) {
            a = clipped;
            distances.x = distance;
        } else {
            b = clipped;
            distances.y = distance;
        }
    }
    float4 clip = start ? a : b;
    float dashDistance = start ? distances.x : distances.y;
    float capSign = cap && !(start ? trimA : trimB) ? (start ? -1.0 : 1.0) : 0.0;
    if (world) {
        float3 u = WideLineEyePosition(a, ortho, controls);
        float3 v = WideLineEyePosition(b, ortho, controls);
        float3 delta = v - u;
        float segmentLength = length(delta);
        if (!(segmentLength > 1e-7)) {
            return out;
        }
        float3 dir = delta / segmentLength;
        float3 ray = ortho ? float3(0, 0, -1) : normalize(u + v);
        float3 normal = cross(dir, ray);
        float normalLength = length(normal);
        normal = normalLength > 1e-7 ? normal / normalLength : float3(1, 0, 0);
        float3 forward = cross(dir, normal);
        float halfWidth = 0.5 * controls.raster.z;
        // Expand in eye space by one projected pixel so the shader can shade the outer edge.
        float pixel = 2.0 * max(controls.raster.x / abs(controls.projection.x),
                               controls.raster.y / abs(controls.projection.y));
        float extent = halfWidth + (antialias ? pixel * (ortho ? 1.0 : clip.w) : 0.0);
        out.eyePosition = (start ? u : v) - extent * side * normal;
        if (!dashed) {
            out.eyePosition += extent *
                ((start ? -1.0 : 1.0) * dir + (cap ? -1.0 : 1.0) * forward);
        } else if (antialias) {
            out.shape.x = side * extent;
        }
        float w = ortho ? 1.0 : -out.eyePosition.z;
        float2 shift = ortho ? float2(0.0) : controls.projection.zw * w;
        clip = float4(out.eyePosition.xy * controls.projection.xy + shift, clip.z * w / clip.w, w);
    } else {
        float2 delta = (b.xy / b.w - a.xy / a.w) / controls.raster.xy;
        float pixelLength = length(delta);
        if (!(pixelLength > 1e-6)) {
            return out;
        }
        float2 dir = delta / pixelLength;
        float2 normal = float2(dir.y, -dir.x);
        if (antialias) {
            // Flat interpolation keeps the screen-space distance field continuous across triangles.
            out.strokeStart.xy = (a.xy / a.w + 1.0) * 0.5 / controls.raster.xy;
            out.strokeEnd.xy = out.strokeStart.xy + 0.5 * delta;
            float sideWidth = controls.raster.z + 2.0;
            float capWidth = dashed ? 2.0 : sideWidth;
            clip.xy += (side * normal * sideWidth + capSign * dir * capWidth) *
                       controls.raster.xy * clip.w;
            // Extend the phase with its local screen slope across the end's antialiasing band.
            if (dashed && capSign != 0.0) {
                float otherW = start ? b.w : a.w;
                dashDistance += (distances.y - distances.x) * (capSign * capWidth / pixelLength) *
                                (clip.w / otherW);
            }
        } else {
            clip.xy += (side * normal + capSign * dir) * controls.raster.xy *
                       controls.raster.z * clip.w;
        }
    }
    if ((flags & 4) != 0) {
        out.color *= start ? float4(segment.startColor) : float4(segment.endColor);
    }
    out.lineDistance = dashDistance;
    out.position = clip;
    return out;
}

float WideLineWorldDistance(WideLineVarying in, bool ortho) {
    float3 delta = in.strokeEnd - in.strokeStart;
    if (ortho) {
        float t = clamp(dot(in.eyePosition.xy - in.strokeStart.xy, delta.xy) /
                        max(dot(delta.xy, delta.xy), 1e-14), 0.0, 1.0);
        return length(in.eyePosition.xy - (in.strokeStart.xy + delta.xy * t));
    }
    float3 ray = normalize(in.eyePosition);
    float along = dot(delta, ray);
    float plane = dot(delta, delta) - along * along;
    float t = clamp((dot(in.strokeStart, ray) * along - dot(in.strokeStart, delta)) /
                    max(plane, 1e-14), 0.0, 1.0);
    float3 point = in.strokeStart + t * delta;
    return length(point - ray * max(0.0, dot(point, ray)));
}

// The prefix integral handles a footprint that crosses a gap or spans several small dashes.
float WideLineDashIntegral(float distance, float dash, float period) {
    float cycles = floor(distance / period);
    return cycles * dash + min(distance - cycles * period, dash);
}

// Sample the phase over the part of the footprint inside the stroke's longitudinal extent.
float WideLineDashCoverage(float phase, float footprint, float4 dash, float2 span) {
    float period = dash.z + dash.w;
    if (dash.w == 0.0 || footprint <= period * 1e-5) {
        return phase <= dash.z ? span.y - span.x : 0.0;
    }
    float2 bounds = phase + span * (dash.x < 0.0 ? -footprint : footprint);
    return clamp(abs(WideLineDashIntegral(bounds.y, dash.z, period) -
                     WideLineDashIntegral(bounds.x, dash.z, period)) / footprint, 0.0, 1.0);
}

float WideLineAnalyticCoverage(WideLineVarying in, constant WideLineControls& controls, int flags) {
    float halfWidth = 0.5 * controls.raster.z;
    bool dashed = (flags & 1) != 0;
    bool ortho = (flags & 16) != 0;
    float phase = in.lineDistance * controls.dash.x + controls.dash.y;
    float2 phaseGradient = float2(dfdx(phase), -dfdy(phase));
    float period = controls.dash.z + controls.dash.w;
    float footprint = abs(phaseGradient.x) + abs(phaseGradient.y);
    phase = dashed ? phase - period * floor(phase / period) : 0.0;
    if ((flags & 2) != 0) {
        if (ortho && !dashed) {
            // An isotropic orthographic projection preserves the cap's circle in pixel space.
            float2 scale = abs(controls.projection.xy) * 0.5 / controls.raster.xy;
            if (abs(scale.x - scale.y) <= 1e-4 * scale.x) {
                return NxrSolidLineCoverage((in.strokeStart.xy - in.eyePosition.xy) * scale,
                                            (in.strokeEnd.xy - in.eyePosition.xy) * scale,
                                            halfWidth * scale.x);
            }
        }
        float distance = dashed ? in.shape.x : WideLineWorldDistance(in, ortho);
        float2 gradient = float2(dfdx(distance), dfdy(distance));
        float body = NxrLineBandCoverage(distance, halfWidth, gradient);
        return body * (dashed ? WideLineDashCoverage(phase, footprint, controls.dash, float2(-0.5, 0.5))
                              : 1.0);
    }
    // Convert Metal's top-left fragment position to the centerline's bottom-left pixel space.
    float2 pixel = float2(in.position.x, 1.0 / controls.raster.y - in.position.y);
    if (!dashed) {
        return NxrSolidLineCoverage(in.strokeStart.xy - pixel, in.strokeEnd.xy - pixel, halfWidth);
    }
    float2 fromStart = pixel - in.strokeStart.xy;
    float2 delta = in.strokeEnd.xy - in.strokeStart.xy;
    float segmentLength = length(delta);
    float2 direction = delta / segmentLength;
    float2 normal = float2(direction.y, -direction.x);
    float side = dot(fromStart, normal);
    float along = dot(fromStart, direction);
    float extent = abs(direction.x) + abs(direction.y);
    float2 span = float2(-along, segmentLength - along);
    float slope = dot(phaseGradient, direction);
    if (controls.dash.w == 0.0 || abs(slope) * extent < period) {
        return NxrScreenDashCoverage(direction, side, halfWidth, span,
                                    phase, slope, controls.dash.z, controls.dash.w);
    }
    // Many short dashes can fit into one pixel. Integrate their phase without a loop over repeats.
    float2 normalizedSpan = clamp(span / extent, -0.5, 0.5);
    return NxrLineBandCoverage(side, halfWidth, normal) *
           WideLineDashCoverage(phase, footprint, controls.dash, normalizedSpan);
}

float4 SampleWideLine(WideLineVarying in, constant WideLineControls& controls, NxrFogData sceneFog) {
    int flags = int(controls.raster.w);
    float coverage = 1.0;
    if ((flags & 32) != 0) {
        coverage = WideLineAnalyticCoverage(in, controls, flags);
        // Pixels outside the antialiasing band must leave depth untouched.
        if (coverage <= 0.0) {
            discard_fragment();
        }
    } else if ((flags & 1) != 0) {
        float phase = in.lineDistance * controls.dash.x + controls.dash.y;
        float period = controls.dash.z + controls.dash.w;
        if (abs(in.shape.y) > 1.0 || phase - period * floor(phase / period) > controls.dash.z) {
            discard_fragment();
        }
    } else if ((flags & 2) != 0) {
        if (WideLineWorldDistance(in, (flags & 16) != 0) > 0.5 * controls.raster.z) {
            discard_fragment();
        }
    } else if (abs(in.shape.y) > 1.0) {
        float2 fromCap = float2(in.shape.x, abs(in.shape.y) - 1.0);
        if (dot(fromCap, fromCap) > 1.0) {
            discard_fragment();
        }
    }
    float alpha = coverage * ((flags & 8) != 0 ? clamp(in.color.a, 0.0, 1.0) : 1.0);
    const float visibility = NxrFogVisibility(in.position, sceneFog, (flags & 64) != 0);
    return NxrFogged(float4(in.color.rgb * alpha, alpha), sceneFog, visibility);
}

fragment float4 WideLineFragment(
    WideLineVarying in [[stage_in]], constant WideLineControls& controls [[buffer(0)]],
    constant NxrFogData& sceneFog [[buffer(4)]]) {
    return SampleWideLine(in, controls, sceneFog);
}

// A wide line writes color and depth, without a shaded surface for screen-space lighting.
fragment ScreenSurfaceOutput1 ScreenWideLineFragment1(
    WideLineVarying in [[stage_in]], constant WideLineControls& controls [[buffer(0)]],
    constant NxrFogData& sceneFog [[buffer(4)]]) {
    return {SampleWideLine(in, controls, sceneFog), float4(0, 0, 0, 1), float4(0)};
}

fragment ScreenSurfaceOutput2 ScreenWideLineFragment2(
    WideLineVarying in [[stage_in]], constant WideLineControls& controls [[buffer(0)]],
    constant NxrFogData& sceneFog [[buffer(4)]]) {
    return {SampleWideLine(in, controls, sceneFog), float4(0, 0, 0, 1), float4(0), float4(0)};
}

fragment ScreenSurfaceOutput3 ScreenWideLineFragment3(
    WideLineVarying in [[stage_in]], constant WideLineControls& controls [[buffer(0)]],
    constant NxrFogData& sceneFog [[buffer(4)]]) {
    return {SampleWideLine(in, controls, sceneFog), float4(0, 0, 0, 1), float4(0), float4(0), float4(0)};
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
