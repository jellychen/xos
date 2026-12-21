/**
 * @file wide-line.h
 * @brief Instanced screen-space and world-space wide-line shaders.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_WIDE_LINE_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_WIDE_LINE_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Expand endpoint pairs with joined rows, independent caps and dash distance interpolation.
 */
inline constexpr char kWideLineShader[] = R"hlsl(
struct WideLineVarying {
    float4 position : SV_Position;
    float2 shape : TEXCOORD0;
    float lineDistance : TEXCOORD1;
    float4 color : COLOR0;
    float3 eyePosition : TEXCOORD2;
    nointerpolation float3 strokeStart : TEXCOORD3;
    nointerpolation float3 strokeEnd : TEXCOORD4;
};

float3 WideLineEyePosition(float4 projected, bool ortho) {
    if (ortho) {
        return float3(projected.xy / strokeProjection.xy, projected.z * strokeProjection.z);
    }
    return float3((projected.xy - strokeProjection.zw * projected.w) / strokeProjection.xy, -projected.w);
}

/*
 * Generate the same miter and validity flag from either side of an internal join.
 */
float3 WideLineJoin(float2 incoming, float2 outgoing, float width) {
    float shorter = min(length(incoming), length(outgoing));
    if (shorter <= 1e-5) {
        return float3(0.0, 0.0, 0.0);
    }
    float2 u = normalize(incoming);
    float2 v = normalize(outgoing);
    float cosine = dot(u, v);
    if (cosine < 0.0) {
        return float3(0.0, 0.0, 0.0);
    }
    float2 miter = float2(u.y + v.y, -u.x - v.x) / (1.0 + cosine);
    /*
     * Keep neighboring miter rows in order when two joins are close together.
     */
    return shorter > 2.0 * (width + 2.0) * abs(dot(miter, u)) ?
        float3(miter, 1.0) : float3(0.0, 0.0, 0.0);
}

/*
 * Work in the tangent plane of the shared view ray so both 3D strips meet at the same row.
 */
float3 WideLineWorldJoin(float3 incoming, float3 outgoing, float3 ray, float extent) {
    float3 before = cross(incoming, ray);
    float3 after = cross(outgoing, ray);
    float2 lengths = float2(length(before), length(after));
    float shorter = min(lengths.x, lengths.y);
    if (shorter <= 1e-7) {
        return float3(0.0, 0.0, 0.0);
    }
    float3 n = before / lengths.x;
    float3 m = after / lengths.y;
    float cosine = dot(n, m);
    if (cosine < 0.0) {
        return float3(0.0, 0.0, 0.0);
    }
    float3 join = (n + m) / (1.0 + cosine);
    /*
     * Preserve row order when the curve turns nearly along the view ray.
     */
    float advance = max(abs(dot(join, normalize(incoming))), abs(dot(join, normalize(outgoing))));
    return shorter > 2.0 * extent * advance ? join : float3(0.0, 0.0, 0.0);
}

WideLineVarying WideLineVertex(uint id : SV_VertexID, uint instance : SV_InstanceID) {
    int flags = int(lineRaster.w);
    /*
     * Flat, single-tint screen strokes interpolate coverage and dash phase across one quad.
     */
    uint corner = (flags & 128) != 0 && id >= 2 ? id + 4 : id;
    uint row = corner / 2;
    bool start = row < 2;
    bool cap = row == 0 || row == 3;
    float side = (corner & 1) == 0 ? -1.0 : 1.0;
    bool dashed = (flags & 1) != 0;
    bool world = (flags & 2) != 0;
    bool ortho = (flags & 16) != 0;
    bool antialias = (flags & 32) != 0;
    bool independent = (flags & 256) != 0;
    const uint segment = (asuint(coverage.x) + instance) * 96u;
    float4 a = mul(lineTransform, float4(asfloat(lineStream.Load3(segment)), 1.0));
    float4 b = mul(lineTransform, float4(asfloat(lineStream.Load3(segment + 12u)), 1.0));
    float2 distances = asfloat(lineStream.Load2(segment + 56u));
    bool trimA = a.z < 0.0;
    bool trimB = b.z < 0.0;
    WideLineVarying result = (WideLineVarying)0;
    result.position = float4(2, 2, 2, 1);
    result.shape = float2(side, start ? -(cap ? 2.0 : 1.0) : (cap ? 2.0 : 1.0));
    result.color = lineTint;
    if (trimA && trimB) {
        return result;
    }
    if (world) {
        result.strokeStart = WideLineEyePosition(a, ortho);
        result.strokeEnd = WideLineEyePosition(b, ortho);
    }
    /*
     * Clip the centerline before dividing by W, interpolating its local dash distance.
     */
    if (trimA || trimB) {
        float t = a.z / (a.z - b.z);
        float4 clipped = lerp(a, b, t);
        clipped.z = 0.0;
        float distance = lerp(distances.x, distances.y, t);
        if (trimA) {
            a = clipped;
            distances.x = distance;
        } else {
            b = clipped;
            distances.y = distance;
        }
    }
    float4 projected = start ? a : b;
    float dashDistance = start ? distances.x : distances.y;
    float capSign = cap && !(start ? trimA : trimB) ? (start ? -1.0 : 1.0) : 0.0;
    if (world) {
        float3 u = WideLineEyePosition(a, ortho);
        float3 v = WideLineEyePosition(b, ortho);
        float3 delta = v - u;
        float segmentLength = length(delta);
        if (!(segmentLength > 1e-7)) {
            return result;
        }
        float3 dir = delta / segmentLength;
        float3 ray = ortho ? float3(0, 0, -1) : normalize(u + v);
        float3 normal = cross(dir, ray);
        float normalLength = length(normal);
        normal = normalLength > 1e-7 ? normal / normalLength : float3(1, 0, 0);
        float3 forward = cross(dir, normal);
        float halfWidth = 0.5 * lineRaster.z;
        /*
         * Expand in eye space by one projected pixel so the shader can shade the outer edge.
         */
        float pixel = 2.0 * max(lineRaster.x / abs(strokeProjection.x),
                               lineRaster.y / abs(strokeProjection.y));
        float extent = halfWidth + (antialias ? pixel * (ortho ? 1.0 : projected.w) : 0.0);
        float3 joinA = 0.0;
        float3 joinB = 0.0;
        if (antialias && !independent && !trimA && !trimB) {
            float4 previousVertex = asfloat(lineStream.Load4(segment + 64u));
            if (previousVertex.w != 0.0) {
                float4 prev = mul(lineTransform, float4(previousVertex.xyz, 1.0));
                if (prev.z >= 0.0) {
                    float3 jointRay = ortho ? ray : normalize(u);
                    joinA = WideLineWorldJoin(u - WideLineEyePosition(prev, ortho), delta,
                                              jointRay, halfWidth + pixel * a.w);
                }
            }
            float4 nextVertex = asfloat(lineStream.Load4(segment + 80u));
            if (nextVertex.w != 0.0) {
                float4 next = mul(lineTransform, float4(nextVertex.xyz, 1.0));
                if (next.z >= 0.0) {
                    float3 jointRay = ortho ? ray : normalize(v);
                    joinB = WideLineWorldJoin(delta, WideLineEyePosition(next, ortho) - v,
                                              jointRay, halfWidth + pixel * b.w);
                }
            }
        }
        bool joinedA = dot(joinA, joinA) > 0.0;
        bool joinedB = dot(joinB, joinB) > 0.0;
        bool joined = start ? joinedA : joinedB;
        if (antialias) {
            /*
             * Every vertex of this primitive carries the same two internal endpoint bits.
             */
            result.shape.y = float(int(joinedA) | (int(joinedB) << 1));
        }
        float3 edge = joined ? (start ? joinA : joinB) : normal;
        result.eyePosition = (start ? u : v) - extent * side * edge;
        if (!dashed && !joined) {
            result.eyePosition += extent *
                ((start ? -1.0 : 1.0) * dir + (cap ? -1.0 : 1.0) * forward);
        } else if (antialias) {
            result.shape.x = side * extent;
        }
        float w = ortho ? 1.0 : -result.eyePosition.z;
        float2 shift = ortho ? float2(0.0, 0.0) : strokeProjection.zw * w;
        projected = float4(result.eyePosition.xy * strokeProjection.xy + shift, projected.z * w / projected.w, w);
    } else {
        float2 delta = (b.xy / b.w - a.xy / a.w) / lineRaster.xy;
        float pixelLength = length(delta);
        if (!(pixelLength > 1e-6)) {
            return result;
        }
        float2 dir = delta / pixelLength;
        float2 normal = float2(dir.y, -dir.x);
        if (antialias) {
            /*
             * Flat interpolation keeps the screen-space distance field continuous across triangles.
             */
            result.strokeStart.xy = (a.xy / a.w + 1.0) * 0.5 / lineRaster.xy;
            result.strokeEnd.xy = result.strokeStart.xy + 0.5 * delta;
            float3 joinA = 0.0;
            float3 joinB = 0.0;
            if (!independent && !trimA && !trimB) {
                float4 previousVertex = asfloat(lineStream.Load4(segment + 64u));
                if (previousVertex.w != 0.0) {
                    float4 prev = mul(lineTransform, float4(previousVertex.xyz, 1.0));
                    if (prev.z >= 0.0) {
                        joinA = WideLineJoin((a.xy / a.w - prev.xy / prev.w) / lineRaster.xy,
                                             delta, lineRaster.z);
                    }
                }
                float4 nextVertex = asfloat(lineStream.Load4(segment + 80u));
                if (nextVertex.w != 0.0) {
                    float4 next = mul(lineTransform, float4(nextVertex.xyz, 1.0));
                    if (next.z >= 0.0) {
                        joinB = WideLineJoin(delta, (next.xy / next.w - b.xy / b.w) / lineRaster.xy,
                                             lineRaster.z);
                    }
                }
            }
            result.strokeStart.z = joinA.z;
            result.strokeEnd.z = joinB.z;
            float3 join = start ? joinA : joinB;
            /*
             * Use the center pixel's projected extent, plus a conservative raster snap margin.
             * MSAA and connected strips retain the original shared border.
             */
            float padding = independent && (flags & 512) != 0 ? abs(dir.x) + abs(dir.y) + 0.125 : 2.0;
            float sideWidth = lineRaster.z + padding;
            float capWidth = dashed ? padding : sideWidth;
            /*
             * Adjacent strips share an interior miter. The flat caps keep their coverage margin.
             */
            float2 offset = join.z != 0.0 ? side * join.xy * sideWidth
                                          : side * normal * sideWidth + capSign * dir * capWidth;
            projected.xy += offset * lineRaster.xy * projected.w;
            if (dashed) {
                float otherW = start ? b.w : a.w;
                float advance = join.z != 0.0 ? dot(offset, dir) : capSign * capWidth;
                /*
                 * Preserve the centerline phase when a miter corner moves along the segment.
                 */
                dashDistance += (distances.y - distances.x) * (advance / pixelLength) * (projected.w / otherW);
            }
        } else {
            projected.xy += (side * normal + capSign * dir) * lineRaster.xy *
                       lineRaster.z * projected.w;
        }
    }
    if ((flags & 4) != 0) {
        result.color *= start ? asfloat(lineStream.Load4(segment + 24u)) : asfloat(lineStream.Load4(segment + 40u));
    }
    result.lineDistance = dashDistance;
    result.position = projected;
    return result;
}

float WideLineWorldDistance(WideLineVarying input, bool ortho, int joined) {
    float3 delta = input.strokeEnd - input.strokeStart;
    if (ortho) {
        float t = dot(input.eyePosition.xy - input.strokeStart.xy, delta.xy) /
                  max(dot(delta.xy, delta.xy), 1e-14);
        t = (joined & 1) == 0 ? max(0.0, t) : t;
        t = (joined & 2) == 0 ? min(1.0, t) : t;
        return length(input.eyePosition.xy - (input.strokeStart.xy + delta.xy * t));
    }
    float3 ray = normalize(input.eyePosition);
    float along = dot(delta, ray);
    float plane = dot(delta, delta) - along * along;
    float t = (dot(input.strokeStart, ray) * along - dot(input.strokeStart, delta)) / max(plane, 1e-14);
    t = (joined & 1) == 0 ? max(0.0, t) : t;
    t = (joined & 2) == 0 ? min(1.0, t) : t;
    float3 closest = input.strokeStart + t * delta;
    return length(closest - ray * max(0.0, dot(closest, ray)));
}

/*
 * The prefix integral handles a footprint that crosses a gap or spans several small dashes.
 */
float WideLineDashIntegral(float distance, float dash, float period) {
    float cycles = floor(distance / period);
    return cycles * dash + min(distance - cycles * period, dash);
}

/*
 * Sample the phase over the part of the footprint inside the stroke's longitudinal extent.
 */
float WideLineDashCoverage(float phase, float footprint, float4 dash, float2 span) {
    float period = dash.z + dash.w;
    if (dash.w == 0.0 || footprint <= period * 1e-5) {
        return phase <= dash.z ? span.y - span.x : 0.0;
    }
    float2 bounds = phase + span * (dash.x < 0.0 ? -footprint : footprint);
    return clamp(abs(WideLineDashIntegral(bounds.y, dash.z, period) -
                     WideLineDashIntegral(bounds.x, dash.z, period)) / footprint, 0.0, 1.0);
}

float WideLineAnalyticCoverage(WideLineVarying input, int flags) {
    float halfWidth = 0.5 * lineRaster.z;
    bool dashed = (flags & 1) != 0;
    bool ortho = (flags & 16) != 0;
    float period = lineDash.z + lineDash.w;
    float phase = 0.0;
    float footprint = 0.0;
    float2 phaseGradient = 0.0;
    /*
     * Style flags are uniform across the draw. Solids need no varying phase or derivatives.
     */
    if (dashed) {
        phase = input.lineDistance * lineDash.x + lineDash.y;
        phaseGradient = float2(ddx(phase), -ddy(phase));
        footprint = abs(phaseGradient.x) + abs(phaseGradient.y);
        phase -= period * floor(phase / period);
    }
    if ((flags & 2) != 0) {
        int joined = int(input.shape.y + 0.5);
        if (ortho && !dashed) {
            /*
             * An isotropic orthographic projection preserves the cap's circle in pixel space.
             */
            float2 scale = abs(strokeProjection.xy) * 0.5 / lineRaster.xy;
            if (abs(scale.x - scale.y) <= 1e-4 * scale.x) {
                return NxrSolidLineCoverage((input.strokeStart.xy - input.eyePosition.xy) * scale,
                                            (input.strokeEnd.xy - input.eyePosition.xy) * scale,
                                            halfWidth * scale.x, (joined & 1) != 0, (joined & 2) != 0);
            }
        }
        float distance = dashed ? input.shape.x : WideLineWorldDistance(input, ortho, joined);
        float2 gradient = float2(ddx(distance), ddy(distance));
        float body = NxrLineBandCoverage(distance, halfWidth, gradient);
        return body * (dashed ? WideLineDashCoverage(phase, footprint, lineDash, float2(-0.5, 0.5))
                              : 1.0);
    }
    /*
     * Convert the top-left fragment position to the centerline's bottom-left pixel space.
     */
    float2 pixel = float2(input.position.x, 1.0 / lineRaster.y - input.position.y);
    if (!dashed) {
        return NxrSolidLineCoverage(input.strokeStart.xy - pixel, input.strokeEnd.xy - pixel, halfWidth,
                                    input.strokeStart.z != 0.0, input.strokeEnd.z != 0.0);
    }
    float2 fromStart = pixel - input.strokeStart.xy;
    float2 delta = input.strokeEnd.xy - input.strokeStart.xy;
    float segmentLength = length(delta);
    float2 direction = delta / segmentLength;
    float2 normal = float2(direction.y, -direction.x);
    float side = dot(fromStart, normal);
    float along = dot(fromStart, direction);
    float extent = abs(direction.x) + abs(direction.y);
    /*
     * A miter is already owned by one strip. Only exposed ends need a fractional cap.
     */
    float2 span = float2(input.strokeStart.z != 0.0 ? -extent : -along,
                         input.strokeEnd.z != 0.0 ? extent : segmentLength - along);
    float slope = dot(phaseGradient, direction);
    if (lineDash.w == 0.0 || abs(slope) * extent < period) {
        return NxrScreenDashCoverage(direction, side, halfWidth, span,
                                    phase, slope, lineDash.z, lineDash.w);
    }
    /*
     * Many short dashes can fit into one pixel. Integrate their phase without a loop over repeats.
     */
    float2 normalizedSpan = clamp(span / extent, -0.5, 0.5);
    return NxrLineBandCoverage(side, halfWidth, normal) *
           WideLineDashCoverage(phase, footprint, lineDash, normalizedSpan);
}

NXR_RENDER_COLOR_RESULT WideLineFragment(WideLineVarying input) NXR_RENDER_COLOR_SEMANTIC {
    const float clipCoverage = SceneClipCoverage(input.position);
    const int flags = int(lineRaster.w);
    float edgeCoverage = 1.0;
    if ((flags & 32) != 0) {
        edgeCoverage = WideLineAnalyticCoverage(input, flags);
        /*
         * Fragments outside the fractional band leave depth unchanged.
         */
        clip(edgeCoverage > 0.0 ? 1.0 : -1.0);
    } else if ((flags & 1) != 0) {
        const float phase = input.lineDistance * lineDash.x + lineDash.y;
        const float period = lineDash.z + lineDash.w;
        clip(float2(1.0 - abs(input.shape.y), lineDash.z - (phase - period * floor(phase / period))));
    } else if ((flags & 2) != 0) {
        clip(0.5 * lineRaster.z - WideLineWorldDistance(input, (flags & 16) != 0, 0));
    } else if (abs(input.shape.y) > 1.0) {
        const float2 fromCap = float2(input.shape.x, abs(input.shape.y) - 1.0);
        clip(1.0 - dot(fromCap, fromCap));
    }
    return NXR_RENDER_COLOR_OUT(WideLineColor(input.position, input.color, edgeCoverage, clipCoverage));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
