/**
 * @file horizon-occlusion-shading.h
 * @brief Integrates the occluded part of the receiver hemisphere from opaque depth.
 */

#ifndef NXR_ADAPTER_HORIZON_OCCLUSION_SHADING_H
#define NXR_ADAPTER_HORIZON_OCCLUSION_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Shared two-slice horizon gather for Metal and GLSL.
 * @details The caller supplies top-left depth access and types via the backend shader prelude.
 * @see Therrien et al., Screen Space Indirect Lighting with Visibility Bitmask, 2023.
 */
inline constexpr auto horizonOcclusionShading = R"shader(
// Reconstruct at a pixel center using the backend-independent zero-to-one clip depth.
float3 NxrAoWorld(int2 pixel, float depth, int2 extent, float4x4 clipToWorld) {
    float2 uv = (float2(pixel) + 0.5) / float2(extent);
    float4 world = clipToWorld * float4(uv * float2(2, -2) + float2(-1, 1), depth, 1);
    return world.xyz / world.w;
}

// Construct an exclusive prefix mask. Handle the full word without a shift by 32,
// which is undefined in both shader languages.
uint NxrAoPrefix(float angle) {
    uint end = uint(clamp(angle * 10.18591636 + 16.5, 0.0, 32.0));
    return ((1u << (end & 31u)) - 1u) | (0u - (end >> 5u));
}

// Select the 32 sector centers between the two ends of a finite-thickness blocker.
uint NxrAoSectors(float a, float b) {
    return NxrAoPrefix(a) ^ NxrAoPrefix(b);
}

// Count covered sectors in each four-bit band. Their weights integrate cos(theta)
// over that band and sum to one across the hemisphere, including grazing angles.
float NxrAoCosineCoverage(uint sectors) {
    uint pairs = sectors - ((sectors >> 1u) & 0x55555555u);
    uint bands = (pairs & 0x33333333u) + ((pairs >> 2u) & 0x33333333u);
    float4 counts = float4(float((bands & 15u) + (bands >> 28u)),
        float(((bands >> 4u) & 15u) + ((bands >> 24u) & 15u)),
        float(((bands >> 8u) & 15u) + ((bands >> 20u) & 15u)),
        float(((bands >> 12u) & 15u) + ((bands >> 16u) & 15u)));
    return dot(counts, float4(0.00951506, 0.02709659, 0.04055292, 0.04783543));
}

// Integrate finite-thickness occluders along two screen-space axes. Repeated depth samples
// from the same object claim the same sectors and cannot count the same arc twice.
float NxrHorizonObscurance(int2 pixel, int2 cell, int2 extent, float3 center, float3 normal,
    float4x4 clipToWorld, float radius, float radiusPixels, float bias NXR_AO_DEPTH_INPUT) {
    float3 right = clipToWorld[0].xyz / float(extent.x);
    float3 up = clipToWorld[1].xyz / float(extent.y);
    float3 eyeVector = NxrAoWorld(pixel, 0.0, extent, clipToWorld) - center;
    float3 eye = dot(eyeVector, eyeVector) > 1e-10
        ? normalize(eyeVector) : normalize(cross(right, up));
    const float4 cosines = float4(0.98078528, 0.83146961, 0.55557023, 0.19509032);
    // Interleave azimuths and radial positions so the bilateral filter sees four strata.
    int phase = (cell.x & 1) + 2 * (cell.y & 1);
    float2 axis = float2(cosines[phase], cosines[3 - phase]);
    float sum = 0.0;
    float total = 0.0;
    float inverseRadiusSquared = 1.0 / (radius * radius);
    for (int slice = 0; slice < 2; ++slice) {
        float3 plane = axis.x * right - axis.y * up;
        float3 tangent = normalize(plane - eye * dot(plane, eye));
        float2 projected = float2(dot(normal, tangent), dot(normal, eye));
        float weight = length(projected);
        if (weight > 0.001) {
            float normalAngle = NXR_AO_ANGLE(projected.x, projected.y);
            uint sectors = 0u;
            for (int side = 0; side < 2; ++side) {
                float sign = side == 0 ? 1.0 : -1.0;
                for (int tap = 0; tap < 3; ++tap) {
                    float radial = (float(tap) + 0.55 + 0.12 * float(phase)) / 3.0;
                    int2 q = pixel + int2(round(axis * sign * (1.0 + radiusPixels * radial * radial)));
                    if (NXR_AO_OUTSIDE(q, extent) || NXR_AO_SAME(q, pixel)) {
                        continue;
                    }
                    float depth = NXR_AO_READ_DEPTH(q);
                    if (depth >= 1.0) {
                        continue;
                    }
                    float3 delta = NxrAoWorld(q, depth, extent, clipToWorld) - center;
                    float range = dot(delta, delta) * inverseRadiusSquared;
                    // Bias rejects quantization on the receiver plane. Taper the apparent blocker
                    // thickness at the end of the world-space search to soften its cutoff.
                    if (range >= 1.0 || dot(delta, normal) <= bias) {
                        continue;
                    }
                    float across = max(1e-5, sign * dot(delta, tangent));
                    float front = dot(delta, eye);
                    float thickness = radius * 0.24 * min(1.0, 2.0 * (1.0 - range));
                    float a = sign * NXR_AO_ANGLE(across, front) - normalAngle;
                    float b = sign * NXR_AO_ANGLE(across, front - thickness) - normalAngle;
                    sectors |= NxrAoSectors(a, b);
                }
            }
            sum += weight * NxrAoCosineCoverage(sectors);
            total += weight;
        }
        axis = float2(-axis.y, axis.x);
    }
    return sum / max(total, 0.001);
}
)shader";

}  // namespace XOS::Nerion::Detail
#endif
