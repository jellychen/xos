/**
 * @file inspect-shading.h
 * @brief Metal solid viewport lighting for Inspect materials.
 */

#ifndef NXR_ADAPTER_BACKEND_METAL_SHADER_INSPECT_SHADING_H
#define NXR_ADAPTER_BACKEND_METAL_SHADER_INSPECT_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Shade deformed normals with the four directions of Blender's Default studio.
 * @details Direction, color and wrap data correspond to BKE_studiolight_default in
 * Blender 5.1. Each vector lane represents one light, with no scene descriptors.
 */
inline constexpr char kMetalInspectShading[] = R"metal(
/*
 * Project onto the four camera-relative lighting directions in one operation.
 * The second lane carries the key light, with the other three filling the silhouette.
 */
float4 NxrInspectProjection(float3 v) {
    return v.x * float4(-0.352546, -0.408163, 0.521739,  0.624519)
         + v.y * float4( 0.170931,  0.346939, 0.826087, -0.562067)
         + v.z * float4(-0.920051,  0.844415, 0.212999, -0.542269);
}

/*
 * Compute linear RGB from the camera basis and the mapped surface normal.
 * Studio X and Y are roughness and metalness. Z enables specular highlights.
 */
float3 NxrInspectColor(float3 base, float3 position, float3 normal, float4x4 worldToView,
                       bool orthographic, float3 studio) {
    /*
     * Fold the fixed wrap normalization into four constants. They include the
     * reciprocal approximation used by the Workbench solid viewport.
     */
    const float4 wrap = float4(0.526620, 0.0, 0.478261, 0.2);
    const float4 gain = float4(0.42589575, 0.93443364, 0.44405988, 0.71443361);
    float3 n = NxrUnit((worldToView * float4(normal, 0.0)).xyz);
    float4 cosLight = NxrInspectProjection(n);
    float4 weights = max(cosLight + wrap, float4(0.0)) * gain;
    float3 diffuse = base * float3(
        dot(weights, float4(0.033103, 0.521083, 0.038403, 0.090838)),
        dot(weights, float4(0.033103, 0.538226, 0.034357, 0.082080)),
        dot(weights, float4(0.033103, 0.538226, 0.049530, 0.072255)));
    if (studio.z == 0.0) {
        return diffuse;
    }

    /*
     * Parallel rays keep one eye vector across the image. In perspective, use
     * the actual surface point, so highlights follow the eye across wide views.
     */
    float3 eye = orthographic ? float3(0.0, 0.0, 1.0)
                              : NxrUnit(-(worldToView * float4(position, 1.0)).xyz);
    float facing = dot(n, eye);
    float4 cosEye = NxrInspectProjection(eye);

    /*
     * Compute all four half angles from dot products. Opposing directions have
     * no defined half vector, so bound its squared length before normalization.
     */
    float4 norm = rsqrt(max(2.0 + 2.0 * cosEye, float4(1e-8)));
    float4 halfCos = clamp((cosLight + facing) * norm, 0.0, 1.0);
    float smoothness = 1.0 - studio.x;
    float4 exponent = exp2(1.0 + 10.0 * smoothness * (1.0 - wrap));
    float4 direct = pow(halfCos, exponent) * max(cosLight, float4(0.0)) * (1.0 + exponent * 0.125);

    /*
     * Broad emitters approach a reflection lobe. The reflected light cosine
     * follows from the two projections above without another matrix multiply.
     */
    float4 spread = studio.x + smoothness * wrap;
    float4 width = 1.0 + spread;

    /*
     * The Default studio is calibrated to the Drobot reciprocal approximation.
     * Width is always in [1, 2], so these are positive, normal IEEE-754 inputs.
     */
    float4 inverseArea = as_type<float4>(uint4(0x7eef370bu) - as_type<uint4>(width * width));
    float4 reflected = max(2.0 * facing * cosLight - cosEye + spread, float4(0.0));
    float4 lobes = mix(direct, reflected * inverseArea, wrap * wrap);
    float3 highlights = float3(
        dot(lobes, float4(0.266761, 0.599030, 0.106102, 0.106535)),
        dot(lobes, float4(0.266761, 0.599030, 0.125981, 0.084771)),
        dot(lobes, float4(0.266761, 0.599030, 0.158523, 0.066080)));

    /*
     * Preserve the diffuse hue when a colored reflection removes part of the energy.
     */
    float rim = smoothness * exp2(-8.35 * clamp(facing, 0.0, 1.0));
    float3 f0 = mix(float3(0.05), base, studio.y);
    float3 response = f0 + (1.0 - f0) * rim;
    float remaining = (1.0 - studio.y) * (1.0 - dot(response, float3(0.33333333)));
    return diffuse * remaining + highlights * response;
}
)metal";

}  // namespace XOS::Nerion::Detail

#endif
