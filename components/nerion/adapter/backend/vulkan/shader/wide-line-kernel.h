/**
 * @file wide-line-kernel.h
 * @brief Vulkan wide line kernel.
 */

#ifndef NXR_ADAPTER_BACKEND_VULKAN_SHADER_WIDE_LINE_KERNEL_H
#define NXR_ADAPTER_BACKEND_VULKAN_SHADER_WIDE_LINE_KERNEL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Use identical uniforms in the GLSL vertex and fragment stages.
 */
inline constexpr auto kVulkanWideLineControls = R"glsl(
#define NXR_VARYING(slot) layout(location=slot)
layout(push_constant) uniform LineControls {
    mat4 lineTransform;
    vec4 lineTint;
    vec4 lineRaster;
    vec4 lineDash;
    vec4 lineProjection;
};

int LineFlags() {
    int flags = int(lineRaster.w);
    #ifdef NXR_WIDE_LINE_QUAD
    // Only authored opacity, camera, fog, and sample count vary in the independent solid path.
    return (flags & (8 | 16 | 64 | 512)) | (32 | 128 | 256);
    #else
    return flags;
    #endif
}
)glsl";

/**
 * @brief Expand one endpoint pair to a strip with a separate row at each rounded cap.
 */
inline constexpr auto kVulkanWideLineVertex = R"glsl(
layout(location=0) in vec3 startPosition;
layout(location=1) in vec3 endPosition;
layout(location=2) in vec4 startColor;
layout(location=3) in vec4 endColor;
layout(location=4) in vec2 endpointDistances;
layout(location=5) in vec4 previousPosition;
layout(location=6) in vec4 nextPosition;
NXR_VARYING(0) out vec2 shape;
NXR_VARYING(1) out float lineDistance;
NXR_VARYING(2) out vec4 vertexColor;
NXR_VARYING(3) out vec3 eyePosition;
NXR_VARYING(4) flat out vec3 strokeStart;
NXR_VARYING(5) flat out vec3 strokeEnd;

vec3 LineEyePosition(vec4 clip, bool ortho) {
    if (ortho) {
        return vec3(clip.xy / lineProjection.xy, clip.z * lineProjection.z);
    }
    return vec3((clip.xy - lineProjection.zw * clip.w) / lineProjection.xy, -clip.w);
}

// Generate the same miter and validity flag from either side of an internal join.
vec3 LineJoin(vec2 incoming, vec2 outgoing) {
    float shorter = min(length(incoming), length(outgoing));
    if (shorter <= 1e-5) {
        return vec3(0.0);
    }
    vec2 u = normalize(incoming);
    vec2 v = normalize(outgoing);
    float cosine = dot(u, v);
    if (cosine < 0.0) {
        return vec3(0.0);
    }
    vec2 miter = vec2(u.y + v.y, -u.x - v.x) / (1.0 + cosine);
    // Keep neighboring miter rows in order when two joins are close together.
    return shorter > 2.0 * (lineRaster.z + 2.0) * abs(dot(miter, u)) ?
        vec3(miter, 1.0) : vec3(0.0);
}

// Work in the tangent plane of the shared view ray so both 3D strips meet at the same row.
vec3 LineWorldJoin(vec3 incoming, vec3 outgoing, vec3 ray, float extent) {
    vec3 before = cross(incoming, ray);
    vec3 after = cross(outgoing, ray);
    vec2 lengths = vec2(length(before), length(after));
    float shorter = min(lengths.x, lengths.y);
    if (shorter <= 1e-7) {
        return vec3(0.0);
    }
    vec3 n = before / lengths.x;
    vec3 m = after / lengths.y;
    float cosine = dot(n, m);
    if (cosine < 0.0) {
        return vec3(0.0);
    }
    vec3 join = (n + m) / (1.0 + cosine);
    // Preserve row order when the curve turns nearly along the view ray.
    float advance = max(abs(dot(join, normalize(incoming))), abs(dot(join, normalize(outgoing))));
    return shorter > 2.0 * extent * advance ? join : vec3(0.0);
}

void main() {
    int id = gl_VertexIndex;
    int flags = LineFlags();
    // Flat, single-tint screen strokes interpolate coverage and dash phase across one quad.
    if ((flags & 128) != 0 && id >= 2) {
        id += 4;
    }
    int row = id / 2;
    bool start = row < 2;
    bool cap = row == 0 || row == 3;
    float side = (id & 1) == 0 ? -1.0 : 1.0;
    bool dashed = (flags & 1) != 0;
    bool world = (flags & 2) != 0;
    bool ortho = (flags & 16) != 0;
    bool antialias = (flags & 32) != 0;
    bool independent = (flags & 256) != 0;
    vec4 a = lineTransform * vec4(startPosition, 1.0);
    vec4 b = lineTransform * vec4(endPosition, 1.0);
    vec2 distances = endpointDistances;
    bool trimA = a.z < 0.0;
    bool trimB = b.z < 0.0;
    shape = vec2(side, start ? -(cap ? 2.0 : 1.0) : (cap ? 2.0 : 1.0));
    strokeStart = vec3(0.0);
    strokeEnd = vec3(0.0);
    eyePosition = vec3(0.0);
    vertexColor = lineTint;
    lineDistance = 0.0;
    if (trimA && trimB) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    if (world) {
        strokeStart = LineEyePosition(a, ortho);
        strokeEnd = LineEyePosition(b, ortho);
    }
    // Clip the centerline before dividing by W. Keep dash phase continuous across the near plane.
    if (trimA || trimB) {
        float t = a.z / (a.z - b.z);
        vec4 clipped = mix(a, b, t);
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
    vec4 clip = start ? a : b;
    float dashDistance = start ? distances.x : distances.y;
    float capSign = cap && !(start ? trimA : trimB) ? (start ? -1.0 : 1.0) : 0.0;
    if (world) {
        vec3 u = LineEyePosition(a, ortho);
        vec3 v = LineEyePosition(b, ortho);
        vec3 delta = v - u;
        float segmentLength = length(delta);
        if (!(segmentLength > 1e-7)) {
            gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
            return;
        }
        vec3 dir = delta / segmentLength;
        vec3 ray = ortho ? vec3(0, 0, -1) : normalize(u + v);
        vec3 normal = cross(dir, ray);
        float normalLength = length(normal);
        // An eye-aligned segment has no projected direction. Use a stable transverse basis.
        normal = normalLength > 1e-7 ? normal / normalLength : vec3(1, 0, 0);
        vec3 forward = cross(dir, normal);
        float halfWidth = 0.5 * lineRaster.z;
        // Expand in eye space by one projected pixel so the shader can shade the outer edge.
        float pixel = 2.0 * max(lineRaster.x / abs(lineProjection.x),
                               lineRaster.y / abs(lineProjection.y));
        float extent = halfWidth + (antialias ? pixel * (ortho ? 1.0 : clip.w) : 0.0);
        vec3 joinA = vec3(0.0);
        vec3 joinB = vec3(0.0);
        if (antialias && !independent && !trimA && !trimB) {
            if (previousPosition.w != 0.0) {
                vec4 prev = lineTransform * vec4(previousPosition.xyz, 1.0);
                if (prev.z >= 0.0) {
                    vec3 jointRay = ortho ? ray : normalize(u);
                    joinA = LineWorldJoin(u - LineEyePosition(prev, ortho), delta,
                                          jointRay, halfWidth + pixel * a.w);
                }
            }
            if (nextPosition.w != 0.0) {
                vec4 next = lineTransform * vec4(nextPosition.xyz, 1.0);
                if (next.z >= 0.0) {
                    vec3 jointRay = ortho ? ray : normalize(v);
                    joinB = LineWorldJoin(delta, LineEyePosition(next, ortho) - v,
                                          jointRay, halfWidth + pixel * b.w);
                }
            }
        }
        bool joinedA = dot(joinA, joinA) > 0.0;
        bool joinedB = dot(joinB, joinB) > 0.0;
        bool joined = start ? joinedA : joinedB;
        if (antialias) {
            // Every vertex of this primitive carries the same two internal endpoint bits.
            shape.y = float(int(joinedA) | (int(joinedB) << 1));
        }
        vec3 edge = joined ? (start ? joinA : joinB) : normal;
        eyePosition = (start ? u : v) - extent * side * edge;
        if (!dashed && !joined) {
            eyePosition += extent *
                ((start ? -1.0 : 1.0) * dir + (cap ? -1.0 : 1.0) * forward);
        } else if (antialias) {
            shape.x = side * extent;
        }
        float w = ortho ? 1.0 : -eyePosition.z;
        vec2 shift = ortho ? vec2(0.0) : lineProjection.zw * w;
        clip = vec4(eyePosition.xy * lineProjection.xy + shift, clip.z * w / clip.w, w);
    } else {
        vec2 delta = (b.xy / b.w - a.xy / a.w) / lineRaster.xy;
        float pixelLength = length(delta);
        if (!(pixelLength > 1e-6)) {
            gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
            return;
        }
        vec2 dir = delta / pixelLength;
        vec2 normal = vec2(dir.y, -dir.x);
        if (antialias) {
            // Keep the actual endpoints in pixels. Flat interpolation avoids perspective seams
            // between the two triangles when the endpoints have different depths.
            strokeStart.xy = (a.xy / a.w + 1.0) * 0.5 / lineRaster.xy;
            strokeEnd.xy = strokeStart.xy + 0.5 * delta;
            vec3 joinA = vec3(0.0);
            vec3 joinB = vec3(0.0);
            if (!independent && !trimA && !trimB) {
                if (previousPosition.w != 0.0) {
                    vec4 prev = lineTransform * vec4(previousPosition.xyz, 1.0);
                    if (prev.z >= 0.0) {
                        joinA = LineJoin((a.xy / a.w - prev.xy / prev.w) / lineRaster.xy, delta);
                    }
                }
                if (nextPosition.w != 0.0) {
                    vec4 next = lineTransform * vec4(nextPosition.xyz, 1.0);
                    if (next.z >= 0.0) {
                        joinB = LineJoin(delta, (next.xy / next.w - b.xy / b.w) / lineRaster.xy);
                    }
                }
            }
            strokeStart.z = joinA.z;
            strokeEnd.z = joinB.z;
            vec3 join = start ? joinA : joinB;
            // A center-sampled pixel needs only its projected half-width on each axis.
            // Keep one sixteenth of a pixel for raster snapping. Joins and MSAA keep the
            // shared one-pixel margin so neighboring strips still cover the same samples.
            float padding = independent && (flags & 512) != 0 ? abs(dir.x) + abs(dir.y) + 0.125 : 2.0;
            float sideWidth = lineRaster.z + padding;
            float capWidth = dashed ? padding : sideWidth;
            // An internal join shares its edge with the adjacent strip. Only exposed caps
            // extend past the anchor to shade the fractional pixels outside the shape.
            vec2 offset = join.z != 0.0 ? side * join.xy * sideWidth
                                        : side * normal * sideWidth + capSign * dir * capWidth;
            clip.xy += offset * lineRaster.xy * clip.w;
            if (dashed) {
                float otherW = start ? b.w : a.w;
                float advance = join.z != 0.0 ? dot(offset, dir) : capSign * capWidth;
                // Advance phase along the centerline, including the longitudinal offset of
                // the miter vertices, so adjacent sections keep the same dash timing.
                dashDistance += (distances.y - distances.x) * (advance / pixelLength) * (clip.w / otherW);
            }
        } else {
            clip.xy += (side * normal + capSign * dir) * lineRaster.xy * lineRaster.z * clip.w;
        }
    }
    if ((flags & 4) != 0) {
        vertexColor *= start ? startColor : endColor;
    }
    lineDistance = dashDistance;
    gl_Position = clip;
}
)glsl";

/**
 * @brief Project the two endpoints of an independent solid quad with constant per-segment depth.
 */
inline constexpr auto kVulkanWideLineQuadVertex = R"glsl(
layout(location=0) in vec3 startPosition;
layout(location=1) in vec3 endPosition;
NXR_VARYING(0) flat out vec3 strokeAxis;
NXR_VARYING(4) flat out vec3 strokeStart;
NXR_VARYING(5) flat out vec3 strokeEnd;

void main() {
    int id = gl_VertexIndex;
    vec4 a = lineTransform * vec4(startPosition, 1.0);
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
    strokeAxis = vec3(0.0);
    strokeStart = vec3(0.0);
    strokeEnd = vec3(0.0);
    // Editor cages use two triangles per edge. Preserve the projected depth slope
    // across the expanded end caps so a sloping edge still sits on its surface.
    if ((int(lineRaster.w) & 1024) != 0) {
        vec4 b = lineTransform * vec4(endPosition, 1.0);
        if (a.z < 0.0 && b.z < 0.0) {
            return;
        }
        if (a.z < 0.0 || b.z < 0.0) {
            vec4 cut = a + (b - a) * (a.z / (a.z - b.z));
            cut.z = 0.0;
            if (a.z < 0.0) a = cut;
            else b = cut;
        }
        if (min(a.w, b.w) <= 0.0) {
            return;
        }
        vec3 first = a.xyz / a.w;
        vec3 last = b.xyz / b.w;
        vec2 delta = (last.xy - first.xy) * 0.5 / lineRaster.xy;
        float squared = dot(delta, delta);
        if (squared < 1e-10) {
            return;
        }
        float inverse = inversesqrt(squared);
        vec2 axis = delta * inverse;
        float extent = lineRaster.z + 1.0;
        float side = (id & 1) == 0 ? -1.0 : 1.0;
        float cap = id < 2 ? -1.0 : 1.0;
        vec4 clip = id < 2 ? a : b;
        clip.xy += (axis * cap + vec2(axis.y, -axis.x) * side) * extent * lineRaster.xy * clip.w;
        float slope = (last.z - first.z) * inverse;
        clip.z = clamp(clip.z + cap * 0.5 * extent * slope * clip.w, 0.0, clip.w);
        gl_Position = clip;
        strokeAxis = vec3(axis, squared * inverse);
        strokeStart = vec3((first.xy * 0.5 + 0.5) / lineRaster.xy, 0.0);
        strokeEnd = vec3(0.0, 0.0, 0.0);
        return;
    }
    // The draw classifier guarantees constant clip Z and W along each source segment.
    if (a.z < 0.0) {
        return;
    }
    // Subtract before the shared perspective divide to avoid projecting both endpoints separately.
    vec2 b = (lineTransform * vec4(endPosition, 1.0)).xy;
    float halfInverseW = 0.5 / a.w;
    vec2 delta = (b - a.xy) * halfInverseW / lineRaster.xy;
    float lengthSquared = dot(delta, delta);
    if (!(lengthSquared > 2.5e-13)) {
        return;
    }
    float inverseLength = inversesqrt(lengthSquared);
    vec2 direction = delta * inverseLength;
    vec2 normal = vec2(direction.y, -direction.x);
    float padding = (int(lineRaster.w) & 512) != 0 ? abs(direction.x) + abs(direction.y) + 0.125 : 2.0;
    float width = lineRaster.z + padding;
    float side = (id & 1) == 0 ? -1.0 : 1.0;
    bool start = id < 2;
    float cap = start ? -1.0 : 1.0;
    vec2 offset = side * normal * width + cap * direction * width;
    vec4 clip = vec4(start ? a.xy : b, a.zw);
    clip.xy += offset * lineRaster.xy * clip.w;
    gl_Position = clip;

    // Use the dominant axis for cap integration. Store the swap in the sign of the length.
    vec2 first = (a.xy * halfInverseW + 0.5) / lineRaster.xy;
    vec2 last = first + delta;
    float signedLength = lengthSquared * inverseLength;
    if (abs(direction.y) > abs(direction.x)) {
        first = first.yx;
        last = last.yx;
        direction = direction.yx;
        signedLength = -signedLength;
    }
    // Keep the dominant axis increasing so the integrator can clamp to an ordered interval.
    if (direction.x < 0.0) {
        vec2 swap = first;
        first = last;
        last = swap;
        direction = -direction;
    }
    strokeAxis = vec3(direction, signedLength);
    strokeStart = vec3(first, 1.0 / direction.x);
    strokeEnd = vec3(last, 1.0 / max(abs(direction.y), 1e-6));
}
)glsl";

/**
 * @brief Apply cumulative dashes or round caps and output premultiplied linear color.
 */
inline constexpr auto kVulkanWideLineFragment = R"glsl(
#ifdef NXR_WIDE_LINE_QUAD
NXR_VARYING(0) flat in vec3 strokeAxis;
#else
NXR_VARYING(0) in vec2 shape;
NXR_VARYING(1) in float lineDistance;
NXR_VARYING(2) in vec4 vertexColor;
NXR_VARYING(3) in vec3 eyePosition;
#endif
NXR_VARYING(4) flat in vec3 strokeStart;
NXR_VARYING(5) flat in vec3 strokeEnd;
layout(location=0) out vec4 outputColor;

#ifndef NXR_WIDE_LINE_QUAD
float LineWorldDistance(bool ortho, int joined) {
    vec3 delta = strokeEnd - strokeStart;
    if (ortho) {
        float t = dot(eyePosition.xy - strokeStart.xy, delta.xy) /
                  max(dot(delta.xy, delta.xy), 1e-14);
        t = (joined & 1) == 0 ? max(0.0, t) : t;
        t = (joined & 2) == 0 ? min(1.0, t) : t;
        return length(eyePosition.xy - (strokeStart.xy + delta.xy * t));
    }
    vec3 ray = normalize(eyePosition);
    float along = dot(delta, ray);
    float plane = dot(delta, delta) - along * along;
    float t = (dot(strokeStart, ray) * along - dot(strokeStart, delta)) / max(plane, 1e-14);
    t = (joined & 1) == 0 ? max(0.0, t) : t;
    t = (joined & 2) == 0 ? min(1.0, t) : t;
    vec3 point = strokeStart + t * delta;
    return length(point - ray * max(0.0, dot(point, ray)));
}

// The prefix integral handles a footprint that crosses a gap or spans several small dashes.
float LineDashIntegral(float distance) {
    float period = lineDash.z + lineDash.w;
    float cycles = floor(distance / period);
    return cycles * lineDash.z + min(distance - cycles * period, lineDash.z);
}

// Sample the phase over the part of the footprint inside the stroke's longitudinal extent.
float LineDashCoverage(float phase, float footprint, vec2 span) {
    float period = lineDash.z + lineDash.w;
    if (lineDash.w == 0.0 || footprint <= period * 1e-5) {
        return phase <= lineDash.z ? span.y - span.x : 0.0;
    }
    vec2 bounds = phase + span * (lineDash.x < 0.0 ? -footprint : footprint);
    return clamp(abs(LineDashIntegral(bounds.y) - LineDashIntegral(bounds.x)) / footprint, 0.0, 1.0);
}

float LineAnalyticCoverage(int flags) {
    float halfWidth = 0.5 * lineRaster.z;
    bool dashed = (flags & 1) != 0;
    bool ortho = (flags & 16) != 0;
    float period = lineDash.z + lineDash.w;
    float phase = 0.0;
    float footprint = 0.0;
    vec2 phaseGradient = vec2(0.0);
    // Style flags are uniform across the draw. Solids need no varying phase or derivatives.
    if (dashed) {
        phase = lineDistance * lineDash.x + lineDash.y;
        phaseGradient = vec2(dFdx(phase), dFdy(phase));
        footprint = abs(phaseGradient.x) + abs(phaseGradient.y);
        phase = mod(phase, period);
    }
    if ((flags & 2) != 0) {
        int joined = int(shape.y + 0.5);
        if (ortho && !dashed) {
            // An isotropic orthographic projection preserves the cap's circle in pixel space.
            vec2 scale = abs(lineProjection.xy) * 0.5 / lineRaster.xy;
            if (abs(scale.x - scale.y) <= 1e-4 * scale.x) {
                return NxrSolidLineCoverage((strokeStart.xy - eyePosition.xy) * scale,
                                            (strokeEnd.xy - eyePosition.xy) * scale,
                                            halfWidth * scale.x, (joined & 1) != 0, (joined & 2) != 0);
            }
        }
        float distance = dashed ? shape.x : LineWorldDistance(ortho, joined);
        vec2 gradient = vec2(dFdx(distance), dFdy(distance));
        float body = NxrLineBandCoverage(distance, halfWidth, gradient);
        return body * (dashed ? LineDashCoverage(phase, footprint, vec2(-0.5, 0.5)) : 1.0);
    }
    vec2 pixel = gl_FragCoord.xy;
    pixel.y = 1.0 / lineRaster.y - pixel.y;
    phaseGradient.y = -phaseGradient.y;
    if (!dashed) {
        return NxrSolidLineCoverage(strokeStart.xy - pixel, strokeEnd.xy - pixel, halfWidth,
                                    strokeStart.z != 0.0, strokeEnd.z != 0.0);
    }
    vec2 fromStart = pixel - strokeStart.xy;
    vec2 delta = strokeEnd.xy - strokeStart.xy;
    float segmentLength = length(delta);
    vec2 direction = delta / segmentLength;
    vec2 normal = vec2(direction.y, -direction.x);
    float side = dot(fromStart, normal);
    float along = dot(fromStart, direction);
    float extent = abs(direction.x) + abs(direction.y);
    // Rasterization already assigns each internal miter to one segment. Shading it as two
    // fractional caps would blend the background back into a continuous dash.
    vec2 span = vec2(strokeStart.z != 0.0 ? -extent : -along,
                     strokeEnd.z != 0.0 ? extent : segmentLength - along);
    float slope = dot(phaseGradient, direction);
    if (lineDash.w == 0.0 || abs(slope) * extent < period) {
        return NxrScreenDashCoverage(direction, side, halfWidth, span,
                                    phase, slope, lineDash.z, lineDash.w);
    }
    // Many short dashes can fit into one pixel. Integrate their phase without a loop over repeats.
    vec2 normalizedSpan = clamp(span / extent, -0.5, 0.5);
    return NxrLineBandCoverage(side, halfWidth, normal) *
           LineDashCoverage(phase, footprint, normalizedSpan);
}
#endif

void main() {
    bool alphaToCoverage = rasterMaterial.coverage.x > 0.0;
    float clipCoverage = NxrCameraCoverage(
        gl_FragCoord, sceneRaster.clipping, rasterMaterial.clipping, alphaToCoverage);
    if (clipCoverage == 0.0) {
        discard;
    }
    int flags = LineFlags();
    #ifdef NXR_WIDE_LINE_QUAD
    vec2 pixel = gl_FragCoord.xy;
    pixel.y = 1.0 / lineRaster.y - pixel.y;
    float coverage;
    if ((int(lineRaster.w) & 1024) != 0) {
        vec2 relative = pixel - strokeStart.xy;
        float along = clamp(dot(relative, strokeAxis.xy), 0.0, strokeAxis.z);
        float radius = 0.5 * lineRaster.z;
        float distanceToEdge = length(relative - along * strokeAxis.xy);
        coverage = clamp(radius + 0.5 - distanceToEdge, 0.0, min(1.0, 2.0 * radius));
    } else {
        if (strokeAxis.z < 0.0) {
            pixel = pixel.yx;
        }
        coverage = NxrQuadLineCoverage(strokeStart.xy - pixel, strokeEnd.xy - pixel,
                                             0.5 * lineRaster.z, strokeAxis.xy, abs(strokeAxis.z),
                                             vec2(strokeStart.z, strokeEnd.z));
    }
    if (coverage <= 0.0) {
        discard;
    }
    #else
    float coverage = 1.0;
    if ((flags & 32) != 0) {
        coverage = LineAnalyticCoverage(flags);
        // Pixels outside the antialiasing band must leave depth untouched.
        if (coverage <= 0.0) {
            discard;
        }
    } else if ((flags & 1) != 0) {
        if (abs(shape.y) > 1.0 ||
            mod(lineDistance * lineDash.x + lineDash.y, lineDash.z + lineDash.w) > lineDash.z) {
            discard;
        }
    } else if ((flags & 2) != 0) {
        if (LineWorldDistance((flags & 16) != 0, 0) > 0.5 * lineRaster.z) {
            discard;
        }
    } else if (abs(shape.y) > 1.0) {
        vec2 fromCap = vec2(shape.x, abs(shape.y) - 1.0);
        if (dot(fromCap, fromCap) > 1.0) {
            discard;
        }
    }
    #endif
    #ifdef NXR_WIDE_LINE_QUAD
    vec4 tint = lineTint;
    #else
    vec4 tint = vertexColor;
    #endif
    float alpha = coverage * clipCoverage * (((flags & 8) != 0 || alphaToCoverage) ? clamp(tint.a, 0.0, 1.0) : 1.0);
    float visibility = NxrFogVisibility(gl_FragCoord, sceneRaster.fog, (flags & 64) != 0);
    outputColor = alphaToCoverage
        ? NxrCoverageColor(vec4(tint.rgb, alpha), sceneRaster.fog, visibility, rasterMaterial.coverage.y > 0.0)
        : NxrFogged(vec4(tint.rgb * alpha, alpha), sceneRaster.fog, visibility);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_ADAPTER_BACKEND_VULKAN_SHADER_WIDE_LINE_KERNEL_H
