/**
 * @file wide-line-cap-shading.h
 * @brief Vulkan wide line cap shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_WIDE_LINE_CAP_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_WIDE_LINE_CAP_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Compute fragment coverage for the wide line caps.
 */
inline constexpr auto kVulkanWideLineCapShading = R"glsl(
// Area of the pixel square on one side of an edge. The two projected extents give a
// triangular distribution at a diagonal and a uniform one for an axis-aligned edge.
float NxrLinePixelArea(float offset, float major, float minor) {
    float halfSpan = 0.5 * (major + minor);
    float t = max(halfSpan - abs(offset), 0.0);
    float corner = min(t, minor);
    float area = (t - corner + 0.5 * corner * corner / max(minor, 1e-6)) / major;
    return offset < 0.0 ? area : 1.0 - area;
}

float NxrLineBandCoverage(float distance, float halfWidth, float2 gradient) {
    float2 extent = abs(gradient);
    float major = max(max(extent.x, extent.y), 1e-6);
    float minor = min(extent.x, extent.y);
    // A thin stroke can cross both sides of the same pixel. Subtract the clipped areas.
    return clamp(NxrLinePixelArea(halfWidth - distance, major, minor) -
                 NxrLinePixelArea(-halfWidth - distance, major, minor), 0.0, 1.0);
}

// Precompute the height and slopes that are invariant over all eight slices of a pixel.
float4 NxrLineSliceParameters(float2 direction, float length, float radius) {
    float inverseX = 1.0 / direction.x;
    float inverseY = abs(direction.y) > 1e-6 ? 1.0 / direction.y : 0.0;
    return float4(direction.y * inverseX, radius * inverseX,
                  direction.x * inverseY, length * inverseY);
}

// Find the Y interval inside the stroke body at a fixed X in pixel coordinates.
float2 NxrLineBodySlice(float x, float2 a, float2 b, float4 parameters) {
    float fromStart = x - a.x;
    float center = a.y + fromStart * parameters.x;
    float2 body = float2(center - parameters.y, center + parameters.y);
    if (parameters.w != 0.0) {
        float nearEnd = a.y - fromStart * parameters.z;
        float2 ends = float2(nearEnd, nearEnd + parameters.w);
        body = float2(max(body.x, min(ends.x, ends.y)), min(body.y, max(ends.x, ends.y)));
    } else if (x < a.x || x > b.x) {
        body = float2(1.0, -1.0);
    }
    return body.x < body.y ? body : float2(1.0, -1.0);
}

// The capsule is convex, so the rectangle and two circles form one interval on each slice.
float NxrCapsuleSlice(float x, float2 a, float2 b, float4 parameters, float radius) {
    float2 interval = NxrLineBodySlice(x, a, b, parameters);
    for (int endpoint = 0; endpoint < 2; ++endpoint) {
        float2 cap = endpoint == 0 ? a : b;
        float offset = x - cap.x;
        float chord = radius * radius - offset * offset;
        if (chord > 0.0) {
            float height = sqrt(chord);
            interval = float2(min(interval.x, cap.y - height), max(interval.y, cap.y + height));
        }
    }
    return max(0.0, min(0.5, interval.y) - max(-0.5, interval.x));
}

// Integrate only over the pixel and stroke's common extent. This preserves very thin caps
// whose visible chord could fall between evenly spaced samples across a whole pixel.
float NxrIntegrateCapsule(float2 a, float2 b, float radius, float4 parameters) {
    float first = max(-0.5, a.x - radius);
    float last = min(0.5, b.x + radius);
    float step = max(0.0, last - first) / 8.0;
    float area = 0.0;
    for (int slice = 0; slice < 8; ++slice) {
        area += NxrCapsuleSlice(first + (float(slice) + 0.5) * step, a, b, parameters, radius);
    }
    return clamp(area * step, 0.0, 1.0);
}

float NxrCapsuleCoverage(float2 a, float2 b, float radius) {
    float2 delta = b - a;
    if (abs(delta.y) > abs(delta.x)) {
        a = a.yx;
        b = b.yx;
    }
    if (a.x > b.x) {
        float2 swap = a;
        a = b;
        b = swap;
    }
    delta = b - a;
    float segmentLength = length(delta);
    float2 direction = segmentLength > 1e-6 ? delta / segmentLength : float2(1.0, 0.0);
    return NxrIntegrateCapsule(a, b, radius, NxrLineSliceParameters(direction, segmentLength, radius));
}

float NxrSolidLineCoverage(float2 a, float2 b, float radius, bool joinedStart, bool joinedEnd) {
    float2 axis = b - a;
    float segmentLength = length(axis);
    if (segmentLength > 1e-6) {
        float2 direction = axis / segmentLength;
        float along = dot(-a, direction);
        float extent = 0.5 * (abs(direction.x) + abs(direction.y));
        // The rasterizer owns an internal join. Only real endpoints use a circular distance.
        if ((joinedStart || along >= extent) && (joinedEnd || along <= segmentLength - extent)) {
            float2 normal = float2(direction.y, -direction.x);
            return NxrLineBandCoverage(dot(-a, normal), radius, normal);
        }
    }
    return NxrCapsuleCoverage(a, b, radius);
}

// A disk swept along the segment generates both straight sides and both round caps.
// Work in the ordered dominant axis so the intersection remains stable at steep angles.
float4 NxrQuadCapsuleEdge(float4 x, float tangent, float span, float slope,
                         float radiusSquared, float y, float side) {
    // Each lane samples a different slice. Clamp the tangent center to switch
    // seamlessly between the straight side of the stroke and either endpoint arc.
    float4 centers = clamp(x + tangent, 0.0, span);
    float4 offsets = x - centers;
    float4 heights = sqrt(max(radiusSquared - offsets * offsets, 0.0));
    return y + centers * slope + side * heights;
}

float NxrIntegrateQuadCapsule(float2 a, float2 b, float radius, float2 direction, float inverseX) {
    // Retain the original eight midpoint samples across the shared X range of the pixel and stroke.
    float first = max(-0.5, a.x - radius);
    float last = min(0.5, b.x + radius);
    if (last <= first) {
        return 0.0;
    }
    float step = (last - first) / 8.0;
    float span = b.x - a.x;
    float slope = direction.y * inverseX;
    float radiusSquared = radius * radius;
    float tangentOffset = radius * direction.y;
    float area = 0.0;
    for (int slice = 0; slice < 8; slice += 4) {
        // Evaluate four independent chords at a time to reduce loop control and
        // expose the square roots to the scheduler. Add their areas in sample order.
        float4 x = first + (float(slice) + float4(0.5, 1.5, 2.5, 3.5)) * step - a.x;
        float4 low = NxrQuadCapsuleEdge(x, -tangentOffset, span, slope, radiusSquared, a.y, -1.0);
        float4 high = NxrQuadCapsuleEdge(x, tangentOffset, span, slope, radiusSquared, a.y, 1.0);
        float4 widths = max(min(high, 0.5) - max(low, -0.5), 0.0);
        area = ((area + widths.x) + widths.y) + widths.z + widths.w;
    }
    return clamp(area * step, 0.0, 1.0);
}

// Area of one side of the band using the reciprocal extents prepared by the vertex stage.
float NxrQuadPixelArea(float offset, float halfSpan, float minor, float2 inverseExtent) {
    float t = max(halfSpan - abs(offset), 0.0);
    float corner = min(t, minor);
    float area = (t - corner + 0.5 * corner * corner * inverseExtent.y) * inverseExtent.x;
    return offset < 0.0 ? area : 1.0 - area;
}

// The vertex shader sorts the endpoints along their dominant axis and supplies the normalized
// direction and reciprocal extents, which are constant for the entire instance.
float NxrQuadLineCoverage(float2 a, float2 b, float radius, float2 direction, float segmentLength,
                          float2 inverseExtent) {
    if (segmentLength <= 1e-6) {
        return NxrCapsuleCoverage(a, b, radius);
    }
    float2 normal = float2(direction.y, -direction.x);
    float minor = abs(direction.y);
    float extent = 0.5 * (direction.x + minor);
    float side = dot(-a, normal);
    // A pixel outside the projected strip cannot overlap the capsule on this axis.
    if (abs(side) > radius + extent + 1e-6) {
        return 0.0;
    }
    float along = dot(-a, direction);
    // Use the exact strip area when the entire pixel projects between the endpoint planes.
    if (along >= extent && along <= segmentLength - extent) {
        if (abs(side) + extent <= radius) {
            return 1.0;
        }
        return clamp(NxrQuadPixelArea(radius - side, extent, minor, inverseExtent) -
                     NxrQuadPixelArea(-radius - side, extent, minor, inverseExtent), 0.0, 1.0);
    }
    // If the nearest point on the segment is beyond the pixel's circumscribed disk,
    // none of the pixel can contribute. Leave the eight-slice integral for the actual edge.
    float endDistance = max(max(-along, along - segmentLength), 0.0);
    float reach = radius + 0.707107 + 1e-6;
    if (side * side + endDistance * endDistance > reach * reach) {
        return 0.0;
    }
    return NxrIntegrateQuadCapsule(a, b, radius, direction, inverseExtent.x);
}

// Integrate two linear edges between the pixel's horizontal boundaries. The endpoint heights
// use [0, 1] coordinates and are ordered by height, even for a falling edge. Remove the width
// below zero, add the fully covered plateau, and integrate the remaining trapezoid.
float2 NxrDashEdgeArea(float2 low, float2 high, float2 width, float inverseSlope) {
    float2 emptyWidth = clamp(-low * inverseSlope, float2(0.0, 0.0), width);
    float2 fullWidth = clamp((high - 1.0) * inverseSlope, float2(0.0, 0.0), width);
    float2 heights = clamp(low, 0.0, 1.0) + clamp(high, 0.0, 1.0);
    return fullWidth + 0.5 * heights * max(width - emptyWidth - fullWidth, 0.0);
}

// Intersect a flat-ended dash with the pixel square. Its area is the integral between
// the clipped upper and lower edges, each of which consists of two straight sections.
float NxrFlatLineCoverage(float2 direction, float side, float radius, float2 span) {
    float2 normal = float2(direction.y, -direction.x);
    float extent = 0.5 * (abs(direction.x) + abs(direction.y));
    if (span.y <= -extent || span.x >= extent || span.y <= span.x || abs(side) >= radius + extent) {
        return 0.0;
    }
    if (span.x <= -extent && span.y >= extent) {
        return NxrLineBandCoverage(side, radius, normal);
    }
    if (abs(side) + extent <= radius) {
        return NxrLineBandCoverage(-0.5 * (span.x + span.y), 0.5 * (span.y - span.x), direction);
    }
    // The square is invariant under axis swaps and reflections. Canonicalize to
    // direction.x >= direction.y >= 0. A reflection flips the signed normal coordinate.
    if (abs(direction.y) > abs(direction.x)) {
        direction = direction.yx;
        side = -side;
    }
    if ((direction.x < 0.0) != (direction.y < 0.0)) {
        side = -side;
    }
    direction = abs(direction);
    normal = float2(direction.y, -direction.x);

    // No pixel point projects beyond these bounds along either stroke axis. Limiting both
    // intervals also keeps the corner arithmetic local for long dashes and very wide strokes.
    span = clamp(span, -extent, extent);
    float2 band = clamp(float2(-radius - side, radius - side), -extent, extent);
    float2 left = direction * span.x + normal * band.x;
    float2 upper = direction * span.y + normal * band.x;
    float2 lower = direction * span.x + normal * band.y;
    float2 right = direction * span.y + normal * band.y;
    float first = max(-0.5, left.x);
    float last = min(0.5, right.x);
    if (last <= first) {
        return 0.0;
    }

    // Keep upper and lower edges in the two lanes. The rising sections are parallel to
    // the stroke, and the falling sections follow its perpendicular ends.
    float2 hinge = float2(upper.x, lower.x);
    float2 height = float2(upper.y, lower.y) + 0.5;
    float2 cut = clamp(hinge, first, last);
    float rise = direction.y / direction.x;
    float fall = direction.x / max(direction.y, 1e-7);
    float2 risingStart = float2(first, cut.y);
    float2 risingEnd = float2(cut.x, last);
    float2 fallingStart = float2(cut.x, first);
    float2 fallingEnd = float2(last, cut.y);
    float2 risingArea = NxrDashEdgeArea(height + (risingStart - hinge) * rise,
                                       height + (risingEnd - hinge) * rise,
                                       risingEnd - risingStart, fall);
    // At an axis-aligned edge the falling sections have zero width.
    float2 fallingArea = NxrDashEdgeArea(height - (fallingEnd - hinge) * fall,
                                        height - (fallingStart - hinge) * fall,
                                        fallingEnd - fallingStart, rise);
    float2 area = risingArea + fallingArea;
    return clamp(area.x - area.y, 0.0, 1.0);
}

// Anchor the local phase at this pixel and clip each visible dash to the geometric segment.
// The caller uses a phase integral for dense patterns that can cross many repeats per pixel.
float NxrScreenDashCoverage(float2 direction, float side, float radius, float2 span,
                            float phase, float slope, float dashSize, float gapSize) {
    if (gapSize == 0.0 || abs(slope) < 1e-7) {
        return phase <= dashSize || gapSize == 0.0 ?
            NxrFlatLineCoverage(direction, side, radius, span) : 0.0;
    }
    float period = dashSize + gapSize;
    float extent = 0.5 * (abs(direction.x) + abs(direction.y));
    float first = max(span.x, -extent);
    float last = min(span.y, extent);
    if (first >= last) {
        return 0.0;
    }
    // Only the first two periods can contribute when the pixel phase range is below one period.
    float phaseMin = phase + min(first * slope, last * slope);
    float phaseMax = phase + max(first * slope, last * slope);
    float cycle = period * floor(phaseMin / period);
    if (phaseMax <= cycle + dashSize) {
        return NxrFlatLineCoverage(direction, side, radius, span);
    }
    float area = 0.0;
    for (int i = 0; i < 2 && cycle < phaseMax; ++i) {
        float2 ends = (float2(cycle, cycle + dashSize) - phase) / slope;
        float2 clipped = float2(max(span.x, min(ends.x, ends.y)),
                                min(span.y, max(ends.x, ends.y)));
        area += NxrFlatLineCoverage(direction, side, radius, clipped);
        cycle += period;
    }
    return clamp(area, 0.0, 1.0);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_WIDE_LINE_CAP_SHADING_H
