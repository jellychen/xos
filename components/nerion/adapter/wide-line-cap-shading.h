/**
 * @file wide-line-cap-shading.h
 * @brief Integrate geometric coverage for pixel-space strokes.
 */

#ifndef NXR_ADAPTER_WIDE_LINE_CAP_SHADING_H
#define NXR_ADAPTER_WIDE_LINE_CAP_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Portable fragment functions shared by the three native line shaders.
 */
inline constexpr auto kWideLineCapShading = R"shader(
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

// Find the Y interval inside the stroke body at a fixed X in pixel coordinates.
float2 NxrLineBodySlice(float x, float2 a, float2 b, float2 direction, float length, float radius) {
    float fromStart = x - a.x;
    float center = a.y + fromStart * direction.y / direction.x;
    float halfBand = radius / direction.x;
    float2 body = float2(center - halfBand, center + halfBand);
    if (abs(direction.y) > 1e-6) {
        float2 ends = a.y + (float2(0.0, length) - fromStart * direction.x) / direction.y;
        body = float2(max(body.x, min(ends.x, ends.y)), min(body.y, max(ends.x, ends.y)));
    } else if (x < a.x || x > b.x) {
        body = float2(1.0, -1.0);
    }
    return body.x < body.y ? body : float2(1.0, -1.0);
}

// The capsule is convex, so the rectangle and two circles form one interval on each slice.
float NxrCapsuleSlice(float x, float2 a, float2 b, float2 direction, float length, float radius) {
    float2 interval = NxrLineBodySlice(x, a, b, direction, length, radius);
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
    float first = max(-0.5, a.x - radius);
    float last = min(0.5, b.x + radius);
    float step = max(0.0, last - first) / 8.0;
    float area = 0.0;
    for (int slice = 0; slice < 8; ++slice) {
        area += NxrCapsuleSlice(first + (float(slice) + 0.5) * step,
            a, b, direction, segmentLength, radius);
    }
    return clamp(area * step, 0.0, 1.0);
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

// Intersect the flat-ended dash with the pixel square. When the footprint crosses a side
// and a cap together, multiplying separate coverages gives the wrong corner area.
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
    float2 a = direction * span.x - normal * side;
    float2 b = direction * span.y - normal * side;
    if (abs(direction.y) > abs(direction.x)) {
        a = a.yx;
        b = b.yx;
        direction = direction.yx;
    }
    if (direction.x < 0.0) {
        float2 swap = a;
        a = b;
        b = swap;
        direction = -direction;
    }
    // Clip the X range before integrating so narrow dashes are sampled even at subpixel widths.
    float spread = radius * abs(direction.y);
    float first = max(-0.5, a.x - spread);
    float last = min(0.5, b.x + spread);
    float step = max(0.0, last - first) / 8.0;
    float area = 0.0;
    for (int slice = 0; slice < 8; ++slice) {
        float2 interval = NxrLineBodySlice(first + (float(slice) + 0.5) * step,
            a, b, direction, span.y - span.x, radius);
        area += max(0.0, min(0.5, interval.y) - max(-0.5, interval.x));
    }
    return clamp(area * step, 0.0, 1.0);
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
)shader";

}  // namespace XOS::Nerion::Detail
#endif
