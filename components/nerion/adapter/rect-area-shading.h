/**
 * @file rect-area-shading.h
 * @brief Integrates rectangular emitters with linearly transformed cosines.
 */

#ifndef NXR_ADAPTER_RECT_AREA_SHADING_H
#define NXR_ADAPTER_RECT_AREA_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Read the packed lookup through uniform blocks without consuming fragment samplers.
 */
inline constexpr auto glslRectAreaTables = R"shader(
NXR_AREA_BINDING(4) uniform NxrAreaTransformLowerBlock { uvec4 nxrAreaLower[1024]; };
NXR_AREA_BINDING(5) uniform NxrAreaTransformUpperBlock { uvec4 nxrAreaUpper[1024]; };
NXR_AREA_BINDING(6) uniform NxrAreaFresnelBlock { uvec4 nxrAreaFresnel[1024]; };

float4 NxrAreaMatrix(int index) {
    int vectorIndex = (index & 2047) >> 1;
    int word = (index & 1) * 2;
    uvec4 coefficients = index < 2048 ? nxrAreaLower[vectorIndex] : nxrAreaUpper[vectorIndex];
    return float4(unpackHalf2x16(coefficients[word]), unpackHalf2x16(coefficients[word + 1]));
}

float2 NxrAreaFresnel(int index) {
    return unpackHalf2x16(nxrAreaFresnel[index >> 2][index & 3]);
}
)shader";

/**
 * @brief Evaluate and sample the matrix fit shared by PBR and clearcoat.
 */
inline constexpr auto rectAreaShading = R"shader(
// Real-Time Polygonal-Light Shading with Linearly Transformed Cosines.
// Heitz, Dupuy, Hill and Neubelt, ACM Transactions on Graphics 35(4), 2016.
struct NxrAreaFit {
    float4 transform;
    float2 fresnel;
};

NxrAreaFit NxrSampleAreaFit(NXR_AREA_PARAMETERS float roughness, float cosineView) {
    // The fit is sampled at texel centers in roughness and sqrt(1 - n·v).
    float2 coordinate = float2(clamp(roughness, 0.0, 1.0),
                              sqrt(1.0 - clamp(cosineView, 0.0, 1.0))) * 63.0;
    int2 first = int2(coordinate);
    int2 last = min(first + int2(1), int2(63));
    float2 fraction = coordinate - float2(first);
    int a = first.y * 64 + first.x;
    int b = first.y * 64 + last.x;
    int c = last.y * 64 + first.x;
    int d = last.y * 64 + last.x;
    NxrAreaFit fit;
    fit.transform = mix(
        mix(NxrAreaMatrix(NXR_AREA_ARGUMENTS a), NxrAreaMatrix(NXR_AREA_ARGUMENTS b), fraction.x),
        mix(NxrAreaMatrix(NXR_AREA_ARGUMENTS c), NxrAreaMatrix(NXR_AREA_ARGUMENTS d), fraction.x),
        fraction.y);
    fit.fresnel = mix(
        mix(NxrAreaFresnel(NXR_AREA_ARGUMENTS a), NxrAreaFresnel(NXR_AREA_ARGUMENTS b), fraction.x),
        mix(NxrAreaFresnel(NXR_AREA_ARGUMENTS c), NxrAreaFresnel(NXR_AREA_ARGUMENTS d), fraction.x),
        fraction.y);
    return fit;
}

float3x3 NxrAreaFrame(float3 normal, float3 view) {
    float3 tangent = view - normal * dot(view, normal);
    if (dot(tangent, tangent) < 1e-12) {
        // A normal-incidence BRDF is rotationally symmetric around its normal.
        float3 axis = abs(normal.z) < 0.99 ? float3(0, 0, 1) : float3(0, 1, 0);
        tangent = cross(axis, normal);
    }
    tangent = NxrUnit(tangent);
    return transpose(float3x3(tangent, cross(tangent, normal), normal));
}

float3 NxrAreaEdge(float3 start, float3 end) {
    // Fit angle / sin(angle) / (2π), matching the polygon edge integral.
    float cosine = clamp(dot(start, end), -1.0, 1.0);
    float x = abs(cosine);
    float weight = (0.8543985 + x * (0.4965155 + 0.0145206 * x)) /
                   (3.4175940 + x * (4.1616724 + x));
    if (cosine < 0.0) {
        weight = 0.5 * rsqrt(max(1.0 - cosine * cosine, 1e-7)) - weight;
    }
    return cross(start, end) * weight;
}

float NxrAreaFormFactor(float3x3 frame, float3 center, float3 width, float3 height) {
    // Transform the four relative corners once, then project them onto the unit sphere.
    float3 origin = frame * center;
    float3 x = frame * width;
    float3 y = frame * height;
    float3 a = NxrUnit(origin + x - y);
    float3 b = NxrUnit(origin - x - y);
    float3 c = NxrUnit(origin - x + y);
    float3 d = NxrUnit(origin + x + y);
    float3 vectorArea = NxrAreaEdge(a, b) + NxrAreaEdge(b, c) +
                        NxrAreaEdge(c, d) + NxrAreaEdge(d, a);
    // Approximate the portion of the projected solid angle above the receiver horizon.
    float radius = length(vectorArea);
    return max((dot(vectorArea, vectorArea) + vectorArea.z) / (1.0 + radius), 0.0);
}

float3x3 NxrAreaSpecularFrame(float3x3 basis, float4 fit) {
    return float3x3(float3(fit.x, 0, fit.y), float3(0, 1, 0), float3(fit.z, 0, fit.w)) * basis;
}
)shader";

/**
 * @brief Add rectangles to the existing diffuse, specular and clearcoat accumulators.
 */
inline constexpr auto rectAreaContribution = R"shader(
void NxrAddAreaLights(
    NXR_AREA_PARAMETERS NXR_AREA_VIEW float3 worldPosition, float3 normal, float3 view,
    float roughness, float3 f0, float f90, float3 areaDiffuse,
#ifdef NXR_CLEARCOAT
    bool areaCoat, float3 coatNormal, float coatRoughness, NXR_AREA_ACCUMULATOR coatRadiance,
#endif
    NXR_AREA_ACCUMULATOR reflected) {
    float packedCount = lighting.environment.w;
    int rectangleCount = int(packedCount < 0.0 ? -packedCount - 1.0 : packedCount);
    if (rectangleCount > 0) {
        // The fit depends on the material and camera. Reuse it for all emitters at this pixel.
        float3x3 basis = NxrAreaFrame(normal, view);
        NxrAreaFit fit = NxrSampleAreaFit(NXR_AREA_ARGUMENTS roughness, dot(normal, view));
        float3x3 specularFrame = NxrAreaSpecularFrame(basis, fit.transform);
        float3 fresnel = f0 * fit.fresnel.x + (float3(f90) - f0) * fit.fresnel.y;
#ifdef NXR_CLEARCOAT
        float3x3 coatFrame;
        float coatFresnel = 0.0;
        if (areaCoat) {
            NxrAreaFit coatFit = NxrSampleAreaFit(
                NXR_AREA_ARGUMENTS coatRoughness, dot(coatNormal, view));
            coatFrame = NxrAreaSpecularFrame(NxrAreaFrame(coatNormal, view), coatFit.transform);
            coatFresnel = 0.04 * coatFit.fresnel.x + 0.96 * coatFit.fresnel.y;
        }
#endif
        for (int offset = 0; offset < rectangleCount; ++offset) {
            int index = NXR_MAX_LIGHTS - 1 - offset;
            float4 placement = lighting.lights[index];
            float4 luminance = lighting.energy[index];
            float4 orientation = lighting.cones[index];
            float3 center = placement.xyz - worldPosition;
            float3 width = float3(placement.w, luminance.w, orientation.w);
            float3 height = orientation.xyz;
            // The front of the emitter is local -Z. Coplanar points have no solid angle.
            if (dot(cross(width, height), center) <= 0.0) {
                continue;
            }
            float diffuseArea = NxrAreaFormFactor(basis, center, width, height);
            float specularArea = NxrAreaFormFactor(specularFrame, center, width, height);
            reflected += luminance.rgb * (areaDiffuse * diffuseArea + fresnel * specularArea);
#ifdef NXR_CLEARCOAT
            if (areaCoat) {
                coatRadiance += luminance.rgb *
                    (coatFresnel * NxrAreaFormFactor(coatFrame, center, width, height));
            }
#endif
        }
    }
}
)shader";

}  // namespace XOS::Nerion::Detail
#endif
