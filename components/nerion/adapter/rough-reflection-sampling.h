/**
 * @file rough-reflection-sampling.h
 * @brief Portable visible-GGX ray directions for screen-space reflection.
 */

#ifndef NXR_ADAPTER_ROUGH_REFLECTION_SAMPLING_H
#define NXR_ADAPTER_ROUGH_REFLECTION_SAMPLING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Generate deterministic ray directions for the rough reflection lobe.
 * @details Append after worldReflectionShading, which supplies the safe normalization helper.
 */
inline constexpr auto roughReflectionSampling = R"shader(
#define NXR_ROUGH_REFLECTION_SAMPLES 3

/**
 * @brief Tangent frame and stretched eye direction shared by all rough samples at one pixel.
 */
struct NxrRoughReflectionLobe {
    float3 tangent;      // First tangent of the world-space receiver frame.
    float3 bitangent;    // Second tangent of the world-space receiver frame.
    float3 normal;       // World-space shading normal.
    float3 stretchedEye; // Eye direction mapped to the unit-roughness hemisphere.
    float  alpha;        // GGX slope parameter, squared perceptual roughness.
};

/**
 * @brief Offset the azimuth and radial strata with a stable seed per trace cell.
 * @param x Column of the trace cell measured from the left.
 * @param y Row of the trace cell measured from the top.
 * @param phase Sample phase within a compatible stationary View, or zero during motion.
 * @return Azimuth rotation in radians and radial offset in [0, 1).
 */
float2 NxrRoughReflectionShift(uint x, uint y, uint phase) {
    // Shift the strata independently between tiles to avoid a screen-aligned grid.
    uint tile = (x >> 2u) * 0x9E3779B9u + (y >> 2u) * 0x85EBCA6Bu;
    tile = (tile ^ (tile >> 16u)) * 0x7FEB352Du;
    uint azimuth = (4u * (x & 3u) + 5u * (y & 3u) + (tile >> 28u)) & 15u;
    uint radial = (4u * (y & 3u) + 5u * (x & 3u) + (tile >> 20u)) & 15u;

    // Jitter inside each stratum while preserving coverage across a 4x4 tile.
    uint bits = x * 0x9E3779B9u + y * 0x85EBCA6Bu;
    bits = (bits ^ (bits >> 16u)) * 0x7FEB352Du;
    bits = (bits ^ (bits >> 15u)) * 0x846CA68Bu;
    bits ^= bits >> 16u;
    float2 jitter = (float2(float(bits & 65535u), float(bits >> 16u)) + 0.5) / 65536.0;
    float2 strata = (float2(float(azimuth), float(radial)) + jitter) / 16.0;
    // Rotate the entire stratum each frame with an additive low-discrepancy sequence.
    float2 sampling = fract(strata + float(phase) * float2(0.754877666, 0.569840296));
    return sampling * float2(6.28318530718, 1.0);
}

/**
 * @brief Prepare the isotropic GGX hemisphere for a visible surface.
 * @param towardEye Unit world direction from the receiver to the camera.
 * @param normal Unit surface normal.
 * @param roughness Receiver's perceptual roughness.
 * @return Sampling frame, reused for every stratum.
 */
NxrRoughReflectionLobe NxrPrepareRoughReflection(float3 towardEye, float3 normal, float roughness) {
    NxrRoughReflectionLobe result;
    // Choose a reference axis away from the surface normal to build a stable tangent.
    float3 axis = abs(normal.z) < 0.9 ? float3(0.0, 0.0, 1.0) : float3(0.0, 1.0, 0.0);
    result.tangent = NxrWorldUnit(cross(axis, normal));
    result.bitangent = cross(normal, result.tangent);
    result.normal = normal;
    result.alpha = roughness * roughness;
    result.stretchedEye = NxrWorldUnit(float3(dot(towardEye, result.tangent) * result.alpha,
        dot(towardEye, result.bitangent) * result.alpha, dot(towardEye, normal)));
    return result;
}

/**
 * @brief Trace a visible GGX microfacet normal using spherical cap sampling.
 * @param lobe Precomputed tangent frame and stretched view.
 * @param incident Unit world direction from the camera to the surface.
 * @param shift Azimuth and radial offsets for this trace cell.
 * @param sampleIndex Zero-based index of a deterministic angular stratum.
 * @return Unit reflected direction to test against the depth buffer.
 * @see Dupuy and Benyoub, Sampling Visible GGX Normals with Spherical Caps, HPG 2023.
 */
float3 NxrRoughReflectionRay(NxrRoughReflectionLobe lobe, float3 incident, float2 shift,
    int sampleIndex) {
    // Decorrelate neighboring lobes so individual emitter silhouettes do not form bands.
    // The fixed spatial sequence remains available to views without compatible history.
    float angle = float(sampleIndex) * 2.39996323 + shift.x;
    float fraction = (float(sampleIndex) + shift.y) / float(NXR_ROUGH_REFLECTION_SAMPLES);
    float height = mix(1.0, -lobe.stretchedEye.z, fraction);
    float radius = sqrt(max(0.0, 1.0 - height * height));
    float3 hemisphere = lobe.stretchedEye +
        float3(radius * cos(angle), radius * sin(angle), height);
    float3 microfacet = NxrWorldUnit(hemisphere.x * lobe.alpha * lobe.tangent +
        hemisphere.y * lobe.alpha * lobe.bitangent + max(hemisphere.z, 0.0) * lobe.normal);
    return reflect(incident, microfacet);
}

/**
 * @brief Return the coverage share reserved for neighboring reflection directions.
 * @param roughness Receiver's perceptual roughness.
 * @param towardNormal Cosine between the view and shading normal.
 * @param enabled Whether the View requests rough-reflection prefiltering.
 * @return Weight of all neighborhood samples, with zero retaining the exact mirror path.
 */
float NxrRoughReflectionShare(float roughness, float towardNormal, bool enabled) {
    return enabled && towardNormal > 1e-4 ? smoothstep(0.20, 0.40, roughness) : 0.0;
}
)shader";

}  // namespace XOS::Nerion::Detail
#endif
