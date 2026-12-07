/**
 * @file wide-line-cap-shading.h
 * @brief Integrate the geometric coverage of rounded screen-space line ends.
 */

#ifndef NXR_ADAPTER_WIDE_LINE_CAP_SHADING_H
#define NXR_ADAPTER_WIDE_LINE_CAP_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Portable fragment functions used by the three native line shaders near an endpoint.
 */
inline constexpr auto kWideLineCapShading = R"shader(
// The capsule is convex, so the rectangle and two circles form one interval on each slice.
float NxrCapsuleSlice(float x, float2 a, float2 b, float2 direction, float length, float radius) {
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
    float2 interval = body.x < body.y ? body : float2(1.0, -1.0);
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
float NxrCapsuleCoverage(float2 pixel, float2 start, float2 end, float radius) {
    float2 a = start - pixel;
    float2 b = end - pixel;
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
    float step = max(0.0, last - first) / 12.0;
    float area = 0.0;
    for (int slice = 0; slice < 12; ++slice) {
        area += NxrCapsuleSlice(first + (float(slice) + 0.5) * step,
            a, b, direction, segmentLength, radius);
    }
    return clamp(area * step, 0.0, 1.0);
}
)shader";

}  // namespace XOS::Nerion::Detail
#endif
