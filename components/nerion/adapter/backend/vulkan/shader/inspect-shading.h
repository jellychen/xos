/**
 * @file inspect-shading.h
 * @brief Vulkan solid viewport lighting for Inspect materials.
 */

#ifndef NXR_ADAPTER_BACKEND_VULKAN_SHADER_INSPECT_SHADING_H
#define NXR_ADAPTER_BACKEND_VULKAN_SHADER_INSPECT_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Shade deformed normals with the four directions of Blender's Default studio.
 * @details Direction, color and wrap data correspond to BKE_studiolight_default in
 * Blender 5.1. Each vector lane represents one light, with no scene descriptors.
 */
inline constexpr char kVulkanInspectShading[] = R"glsl(
/*
 * Project onto the four camera-relative lighting directions in one operation.
 * The second lane carries the key light, with the other three filling the silhouette.
 */
vec4 NxrInspectProjection(vec3 v) {
    return v.x * vec4(-0.352546, -0.408163, 0.521739,  0.624519)
         + v.y * vec4( 0.170931,  0.346939, 0.826087, -0.562067)
         + v.z * vec4(-0.920051,  0.844415, 0.212999, -0.542269);
}

/*
 * Compute linear RGB from the camera basis and the mapped surface normal.
 * Studio X and Y are roughness and metalness. Z enables specular highlights.
 */
vec3 NxrInspectColor(vec3 base, vec3 position, vec3 normal, mat4 worldToView,
                       bool orthographic, vec3 studio) {
    /*
     * Fold the fixed wrap normalization into four constants. They include the
     * reciprocal approximation used by the Workbench solid viewport.
     */
    const vec4 wrap = vec4(0.526620, 0.0, 0.478261, 0.2);
    const vec4 gain = vec4(0.42589575, 0.93443364, 0.44405988, 0.71443361);
    vec3 n = NxrUnit((worldToView * vec4(normal, 0.0)).xyz);
    vec4 cosLight = NxrInspectProjection(n);
    vec4 weights = max(cosLight + wrap, vec4(0.0)) * gain;
    vec3 diffuse = base * vec3(
        dot(weights, vec4(0.033103, 0.521083, 0.038403, 0.090838)),
        dot(weights, vec4(0.033103, 0.538226, 0.034357, 0.082080)),
        dot(weights, vec4(0.033103, 0.538226, 0.049530, 0.072255)));
    if (studio.z == 0.0) {
        return diffuse;
    }

    /*
     * Parallel rays keep one eye vector across the image. In perspective, use
     * the actual surface point, so highlights follow the eye across wide views.
     */
    vec3 eye = orthographic ? vec3(0.0, 0.0, 1.0)
                              : NxrUnit(-(worldToView * vec4(position, 1.0)).xyz);
    float facing = dot(n, eye);
    vec4 cosEye = NxrInspectProjection(eye);

    /*
     * Compute all four half angles from dot products. Opposing directions have
     * no defined half vector, so bound its squared length before normalization.
     */
    vec4 norm = inversesqrt(max(2.0 + 2.0 * cosEye, vec4(1e-8)));
    vec4 halfCos = clamp((cosLight + facing) * norm, 0.0, 1.0);
    float smoothness = 1.0 - studio.x;
    vec4 exponent = exp2(1.0 + 10.0 * smoothness * (1.0 - wrap));
    vec4 direct = pow(halfCos, exponent) * max(cosLight, vec4(0.0)) * (1.0 + exponent * 0.125);

    /*
     * Broad emitters approach a reflection lobe. The reflected light cosine
     * follows from the two projections above without another matrix multiply.
     */
    vec4 spread = studio.x + smoothness * wrap;
    vec4 width = 1.0 + spread;

    /*
     * The Default studio is calibrated to the Drobot reciprocal approximation.
     * Width is always in [1, 2], so these are positive, normal IEEE-754 inputs.
     */
    vec4 inverseArea = uintBitsToFloat(uvec4(0x7eef370bu) - floatBitsToUint(width * width));
    vec4 reflected = max(2.0 * facing * cosLight - cosEye + spread, vec4(0.0));
    vec4 lobes = mix(direct, reflected * inverseArea, wrap * wrap);
    vec3 highlights = vec3(
        dot(lobes, vec4(0.266761, 0.599030, 0.106102, 0.106535)),
        dot(lobes, vec4(0.266761, 0.599030, 0.125981, 0.084771)),
        dot(lobes, vec4(0.266761, 0.599030, 0.158523, 0.066080)));

    /*
     * Preserve the diffuse hue when a colored reflection removes part of the energy.
     */
    float rim = smoothness * exp2(-8.35 * clamp(facing, 0.0, 1.0));
    vec3 f0 = mix(vec3(0.05), base, studio.y);
    vec3 response = f0 + (1.0 - f0) * rim;
    float remaining = (1.0 - studio.y) * (1.0 - dot(response, vec3(0.33333333)));
    return diffuse * remaining + highlights * response;
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif
