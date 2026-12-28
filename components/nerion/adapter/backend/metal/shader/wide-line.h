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
    packed_float4 previous;
    packed_float4 next;
};

struct WideLineEndpoints {
    packed_float3 start;
    packed_float3 end;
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

struct WideLineQuadVarying {
    float4 position [[position]];
    float3 strokeAxis [[flat]];
    float3 strokeStart [[flat]];
    float3 strokeEnd [[flat]];
};

float3 WideLineEyePosition(float4 clip, bool ortho, constant WideLineControls& controls) {
    if (ortho) {
        return float3(clip.xy / controls.projection.xy, clip.z * controls.projection.z);
    }
    return float3((clip.xy - controls.projection.zw * clip.w) / controls.projection.xy, -clip.w);
}

// Generate the same miter and validity flag from either side of an internal join.
float3 WideLineJoin(float2 incoming, float2 outgoing, float width) {
    float shorter = min(length(incoming), length(outgoing));
    if (shorter <= 1e-5) {
        return float3(0.0);
    }
    float2 u = normalize(incoming);
    float2 v = normalize(outgoing);
    float cosine = dot(u, v);
    if (cosine < 0.0) {
        return float3(0.0);
    }
    float2 miter = float2(u.y + v.y, -u.x - v.x) / (1.0 + cosine);
    // Keep neighboring miter rows in order when two joins are close together.
    return shorter > 2.0 * (width + 2.0) * abs(dot(miter, u)) ?
        float3(miter, 1.0) : float3(0.0);
}

// Work in the tangent plane of the shared view ray so both 3D strips meet at the same row.
float3 WideLineWorldJoin(float3 incoming, float3 outgoing, float3 ray, float extent) {
    float3 before = cross(incoming, ray);
    float3 after = cross(outgoing, ray);
    float2 lengths = float2(length(before), length(after));
    float shorter = min(lengths.x, lengths.y);
    if (shorter <= 1e-7) {
        return float3(0.0);
    }
    float3 n = before / lengths.x;
    float3 m = after / lengths.y;
    float cosine = dot(n, m);
    if (cosine < 0.0) {
        return float3(0.0);
    }
    float3 join = (n + m) / (1.0 + cosine);
    // Preserve row order when the curve turns nearly along the view ray.
    float advance = max(abs(dot(join, normalize(incoming))), abs(dot(join, normalize(outgoing))));
    return shorter > 2.0 * extent * advance ? join : float3(0.0);
}

vertex WideLineVarying WideLineVertex(
    uint id [[vertex_id]], uint instance [[instance_id]],
    device const WideLineInstance* lines [[buffer(0)]],
    constant WideLineControls& controls [[buffer(1)]]) {
    int flags = int(controls.raster.w);
    // Flat, single-tint screen strokes interpolate coverage and dash phase across one quad.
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
        float3 joinA(0.0);
        float3 joinB(0.0);
        if (antialias && !independent && !trimA && !trimB) {
            if (segment.previous.w != 0.0) {
                float4 prev = controls.transform * float4(float3(segment.previous.xyz), 1.0);
                if (prev.z >= 0.0) {
                    float3 jointRay = ortho ? ray : normalize(u);
                    joinA = WideLineWorldJoin(u - WideLineEyePosition(prev, ortho, controls), delta,
                                              jointRay, halfWidth + pixel * a.w);
                }
            }
            if (segment.next.w != 0.0) {
                float4 next = controls.transform * float4(float3(segment.next.xyz), 1.0);
                if (next.z >= 0.0) {
                    float3 jointRay = ortho ? ray : normalize(v);
                    joinB = WideLineWorldJoin(delta, WideLineEyePosition(next, ortho, controls) - v,
                                              jointRay, halfWidth + pixel * b.w);
                }
            }
        }
        bool joinedA = dot(joinA, joinA) > 0.0;
        bool joinedB = dot(joinB, joinB) > 0.0;
        bool joined = start ? joinedA : joinedB;
        if (antialias) {
            // Every vertex of this primitive carries the same two internal endpoint bits.
            out.shape.y = float(int(joinedA) | (int(joinedB) << 1));
        }
        float3 edge = joined ? (start ? joinA : joinB) : normal;
        out.eyePosition = (start ? u : v) - extent * side * edge;
        if (!dashed && !joined) {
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
            float3 joinA(0.0);
            float3 joinB(0.0);
            if (!independent && !trimA && !trimB) {
                if (segment.previous.w != 0.0) {
                    float4 prev = controls.transform * float4(float3(segment.previous.xyz), 1.0);
                    if (prev.z >= 0.0) {
                        joinA = WideLineJoin((a.xy / a.w - prev.xy / prev.w) / controls.raster.xy,
                                             delta, controls.raster.z);
                    }
                }
                if (segment.next.w != 0.0) {
                    float4 next = controls.transform * float4(float3(segment.next.xyz), 1.0);
                    if (next.z >= 0.0) {
                        joinB = WideLineJoin(delta, (next.xy / next.w - b.xy / b.w) / controls.raster.xy,
                                             controls.raster.z);
                    }
                }
            }
            out.strokeStart.z = joinA.z;
            out.strokeEnd.z = joinB.z;
            float3 join = start ? joinA : joinB;
            // Use the center pixel's projected extent, plus a conservative raster snap margin.
            // MSAA and connected strips retain the original shared border.
            float padding = independent && (flags & 512) != 0 ? abs(dir.x) + abs(dir.y) + 0.125 : 2.0;
            float sideWidth = controls.raster.z + padding;
            float capWidth = dashed ? padding : sideWidth;
            // Adjacent strips share an interior miter. The flat caps keep their coverage margin.
            float2 offset = join.z != 0.0 ? side * join.xy * sideWidth
                                          : side * normal * sideWidth + capSign * dir * capWidth;
            clip.xy += offset * controls.raster.xy * clip.w;
            if (dashed) {
                float otherW = start ? b.w : a.w;
                float advance = join.z != 0.0 ? dot(offset, dir) : capSign * capWidth;
                // Preserve the centerline phase when a miter corner moves along the segment.
                dashDistance += (distances.y - distances.x) * (advance / pixelLength) * (clip.w / otherW);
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

vertex WideLineQuadVarying WideLineQuadVertex(
    uint id [[vertex_id]], uint instance [[instance_id]],
    device const WideLineEndpoints* lines [[buffer(0)]],
    constant WideLineControls& controls [[buffer(1)]]) {
    device const auto& segment = lines[instance];
    float4 a = controls.transform * float4(float3(segment.start), 1.0);
    WideLineQuadVarying out{float4(2, 2, 2, 1), float3(0), float3(0), float3(0)};
    // Editor cages use two triangles per edge. Preserve the projected depth slope
    // across the expanded end caps so a sloping edge still sits on its surface.
    if ((int(controls.raster.w) & 1024) != 0) {
        float4 b = controls.transform * float4(float3(segment.end), 1.0);
        if (a.z < 0.0 && b.z < 0.0) {
            return out;
        }
        if (a.z < 0.0 || b.z < 0.0) {
            float4 cut = a + (b - a) * (a.z / (a.z - b.z));
            cut.z = 0.0;
            if (a.z < 0.0) a = cut;
            else b = cut;
        }
        if (min(a.w, b.w) <= 0.0) {
            return out;
        }
        float3 first = a.xyz / a.w;
        float3 last = b.xyz / b.w;
        float2 delta = (last.xy - first.xy) * 0.5 / controls.raster.xy;
        float squared = dot(delta, delta);
        if (squared < 1e-10) {
            return out;
        }
        float inverse = rsqrt(squared);
        float2 axis = delta * inverse;
        float extent = controls.raster.z + 1.0;
        float side = (id & 1) == 0 ? -1.0 : 1.0;
        float cap = id < 2 ? -1.0 : 1.0;
        float4 clip = id < 2 ? a : b;
        clip.xy += (axis * cap + float2(axis.y, -axis.x) * side) * extent * controls.raster.xy * clip.w;
        float slope = (last.z - first.z) * inverse;
        clip.z = clamp(clip.z + cap * 0.5 * extent * slope * clip.w, 0.0, clip.w);
        out.position = clip;
        out.strokeAxis = float3(axis, squared * inverse);
        out.strokeStart = float3((first.xy * 0.5 + 0.5) / controls.raster.xy, 0.0);
        out.strokeEnd = float3(0.0, 0.0, 0.0);
        return out;
    }
    // Constant clip Z and W mean both endpoints lie on the same side of the near plane.
    if (a.z < 0.0) {
        return out;
    }
    // Subtract before the shared perspective divide to avoid projecting both endpoints separately.
    float2 b = (controls.transform * float4(float3(segment.end), 1.0)).xy;
    float halfInverseW = 0.5 / a.w;
    float2 delta = (b - a.xy) * halfInverseW / controls.raster.xy;
    float lengthSquared = dot(delta, delta);
    if (!(lengthSquared > 2.5e-13)) {
        return out;
    }
    float inverseLength = rsqrt(lengthSquared);
    float2 direction = delta * inverseLength;
    float2 normal = float2(direction.y, -direction.x);
    float padding = (int(controls.raster.w) & 512) != 0 ? abs(direction.x) + abs(direction.y) + 0.125 : 2.0;
    float width = controls.raster.z + padding;
    float side = (id & 1) == 0 ? -1.0 : 1.0;
    bool start = id < 2;
    float cap = start ? -1.0 : 1.0;
    float2 offset = side * normal * width + cap * direction * width;
    float4 clip = float4(start ? a.xy : b, a.zw);
    clip.xy += offset * controls.raster.xy * clip.w;
    out.position = clip;

    // Use the dominant axis for cap integration. Store the swap in the sign of the length.
    float2 first = (a.xy * halfInverseW + 0.5) / controls.raster.xy;
    float2 last = first + delta;
    float signedLength = lengthSquared * inverseLength;
    if (abs(direction.y) > abs(direction.x)) {
        first = first.yx;
        last = last.yx;
        direction = direction.yx;
        signedLength = -signedLength;
    }
    // Keep the dominant axis increasing so the integrator can clamp to an ordered interval.
    if (direction.x < 0.0) {
        float2 swap = first;
        first = last;
        last = swap;
        direction = -direction;
    }
    out.strokeAxis = float3(direction, signedLength);
    out.strokeStart = float3(first, 1.0 / direction.x);
    out.strokeEnd = float3(last, 1.0 / max(abs(direction.y), 1e-6));
    return out;
}

float WideLineWorldDistance(WideLineVarying in, bool ortho, int joined) {
    float3 delta = in.strokeEnd - in.strokeStart;
    if (ortho) {
        float t = dot(in.eyePosition.xy - in.strokeStart.xy, delta.xy) /
                  max(dot(delta.xy, delta.xy), 1e-14);
        t = (joined & 1) == 0 ? max(0.0, t) : t;
        t = (joined & 2) == 0 ? min(1.0, t) : t;
        return length(in.eyePosition.xy - (in.strokeStart.xy + delta.xy * t));
    }
    float3 ray = normalize(in.eyePosition);
    float along = dot(delta, ray);
    float plane = dot(delta, delta) - along * along;
    float t = (dot(in.strokeStart, ray) * along - dot(in.strokeStart, delta)) / max(plane, 1e-14);
    t = (joined & 1) == 0 ? max(0.0, t) : t;
    t = (joined & 2) == 0 ? min(1.0, t) : t;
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
    float period = controls.dash.z + controls.dash.w;
    float phase = 0.0;
    float footprint = 0.0;
    float2 phaseGradient(0.0);
    // Style flags are uniform across the draw. Solids need no varying phase or derivatives.
    if (dashed) {
        phase = in.lineDistance * controls.dash.x + controls.dash.y;
        phaseGradient = float2(dfdx(phase), -dfdy(phase));
        footprint = abs(phaseGradient.x) + abs(phaseGradient.y);
        phase -= period * floor(phase / period);
    }
    if ((flags & 2) != 0) {
        int joined = int(in.shape.y + 0.5);
        if (ortho && !dashed) {
            // An isotropic orthographic projection preserves the cap's circle in pixel space.
            float2 scale = abs(controls.projection.xy) * 0.5 / controls.raster.xy;
            if (abs(scale.x - scale.y) <= 1e-4 * scale.x) {
                return NxrSolidLineCoverage((in.strokeStart.xy - in.eyePosition.xy) * scale,
                                            (in.strokeEnd.xy - in.eyePosition.xy) * scale,
                                            halfWidth * scale.x, (joined & 1) != 0, (joined & 2) != 0);
            }
        }
        float distance = dashed ? in.shape.x : WideLineWorldDistance(in, ortho, joined);
        float2 gradient = float2(dfdx(distance), dfdy(distance));
        float body = NxrLineBandCoverage(distance, halfWidth, gradient);
        return body * (dashed ? WideLineDashCoverage(phase, footprint, controls.dash, float2(-0.5, 0.5))
                              : 1.0);
    }
    // Convert Metal's top-left fragment position to the centerline's bottom-left pixel space.
    float2 pixel = float2(in.position.x, 1.0 / controls.raster.y - in.position.y);
    if (!dashed) {
        return NxrSolidLineCoverage(in.strokeStart.xy - pixel, in.strokeEnd.xy - pixel, halfWidth,
                                    in.strokeStart.z != 0.0, in.strokeEnd.z != 0.0);
    }
    float2 fromStart = pixel - in.strokeStart.xy;
    float2 delta = in.strokeEnd.xy - in.strokeStart.xy;
    float segmentLength = length(delta);
    float2 direction = delta / segmentLength;
    float2 normal = float2(direction.y, -direction.x);
    float side = dot(fromStart, normal);
    float along = dot(fromStart, direction);
    float extent = abs(direction.x) + abs(direction.y);
    // A miter is already owned by one strip. Only exposed ends need a fractional cap.
    float2 span = float2(in.strokeStart.z != 0.0 ? -extent : -along,
                         in.strokeEnd.z != 0.0 ? extent : segmentLength - along);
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

float4 SampleWideLine(WideLineVarying in, constant WideLineControls& controls,
                      constant NxrSceneRaster& sceneRaster, constant NxrRasterMaterial& rasterMaterial) {
    bool alphaToCoverage = rasterMaterial.coverage.x > 0.0;
    float clipCoverage = NxrCameraCoverage(
        in.position, sceneRaster.clipping, rasterMaterial.clipping, alphaToCoverage);
    if (clipCoverage == 0.0) {
        discard_fragment();
    }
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
        if (WideLineWorldDistance(in, (flags & 16) != 0, 0) > 0.5 * controls.raster.z) {
            discard_fragment();
        }
    } else if (abs(in.shape.y) > 1.0) {
        float2 fromCap = float2(in.shape.x, abs(in.shape.y) - 1.0);
        if (dot(fromCap, fromCap) > 1.0) {
            discard_fragment();
        }
    }
    float alpha = coverage * clipCoverage * (((flags & 8) != 0 || alphaToCoverage) ? clamp(in.color.a, 0.0, 1.0) : 1.0);
    const float visibility = NxrFogVisibility(in.position, sceneRaster.fog, (flags & 64) != 0);
    return alphaToCoverage
        ? NxrCoverageColor(float4(in.color.rgb, alpha), sceneRaster.fog, visibility, rasterMaterial.coverage.y > 0.0)
        : NxrFogged(float4(in.color.rgb * alpha, alpha), sceneRaster.fog, visibility);
}

fragment float4 WideLineFragment(
    WideLineVarying in [[stage_in]], constant WideLineControls& controls [[buffer(0)]],
    constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    return SampleWideLine(in, controls, sceneRaster, rasterMaterial);
}

fragment float4 WideLineQuadFragment(
    WideLineQuadVarying in [[stage_in]], constant WideLineControls& controls [[buffer(0)]],
    constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    bool alphaToCoverage = rasterMaterial.coverage.x > 0.0;
    float clipCoverage = NxrCameraCoverage(
        in.position, sceneRaster.clipping, rasterMaterial.clipping, alphaToCoverage);
    if (clipCoverage == 0.0) {
        discard_fragment();
    }
    // This path has neither per-end vertex colors nor dash, world-width, or join varyings.
    float2 pixel = float2(in.position.x, 1.0 / controls.raster.y - in.position.y);
    float coverage;
    if ((int(controls.raster.w) & 1024) != 0) {
        float2 relative = pixel - in.strokeStart.xy;
        float along = clamp(dot(relative, in.strokeAxis.xy), 0.0, in.strokeAxis.z);
        float radius = 0.5 * controls.raster.z;
        float distanceToEdge = length(relative - along * in.strokeAxis.xy);
        coverage = clamp(radius + 0.5 - distanceToEdge, 0.0, min(1.0, 2.0 * radius));
    } else {
        if (in.strokeAxis.z < 0.0) {
            pixel = pixel.yx;
        }
        coverage = NxrQuadLineCoverage(in.strokeStart.xy - pixel, in.strokeEnd.xy - pixel,
                                             0.5 * controls.raster.z, in.strokeAxis.xy, abs(in.strokeAxis.z),
                                             float2(in.strokeStart.z, in.strokeEnd.z));
    }
    if (coverage <= 0.0) {
        discard_fragment();
    }
    int flags = int(controls.raster.w);
    float alpha = coverage * clipCoverage * (((flags & 8) != 0 || alphaToCoverage) ? clamp(controls.tint.a, 0.0, 1.0) : 1.0);
    float visibility = NxrFogVisibility(in.position, sceneRaster.fog, (flags & 64) != 0);
    return alphaToCoverage
        ? NxrCoverageColor(float4(controls.tint.rgb, alpha), sceneRaster.fog, visibility, rasterMaterial.coverage.y > 0.0)
        : NxrFogged(float4(controls.tint.rgb * alpha, alpha), sceneRaster.fog, visibility);
}

// A wide line writes color and depth, without a shaded surface for screen-space lighting.
fragment ScreenSurfaceOutput1 ScreenWideLineFragment1(
    WideLineVarying in [[stage_in]], constant WideLineControls& controls [[buffer(0)]],
    constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    return {SampleWideLine(in, controls, sceneRaster, rasterMaterial), float4(0, 0, 0, 1), float4(0)};
}

fragment ScreenSurfaceOutput2 ScreenWideLineFragment2(
    WideLineVarying in [[stage_in]], constant WideLineControls& controls [[buffer(0)]],
    constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    return {SampleWideLine(in, controls, sceneRaster, rasterMaterial), float4(0, 0, 0, 1), float4(0), float4(0)};
}

fragment ScreenSurfaceOutput3 ScreenWideLineFragment3(
    WideLineVarying in [[stage_in]], constant WideLineControls& controls [[buffer(0)]],
    constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    return {SampleWideLine(in, controls, sceneRaster, rasterMaterial), float4(0, 0, 0, 1), float4(0), float4(0), float4(0)};
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
