/**
 * @file normal-shaders.h
 * @brief Metal color shaders for normal materials without normal, bump or displacement maps.
 */

#ifndef NXR_ADAPTER_BACKEND_METAL_SHADER_NORMAL_SHADERS_H
#define NXR_ADAPTER_BACKEND_METAL_SHADER_NORMAL_SHADERS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Encode the same clipping, flat or smooth view normal, and opacity as forward shading.
 * @details Appended after the existing lighting, clipping, and Morph declarations.
 */
inline constexpr auto metalNormalShaders = R"msl(
struct NormalColorVarying {
    float4 position [[position]];
    float3 worldPosition;
    float3 worldNormal;
};

// The position is still needed when a primitive has no authored normal or requests flat shading.
NormalColorVarying NxrNormalColorVertex(float3 p, float3 n, float4x4 transform,
                                       float4x4 model, float4x4 normalMatrix) {
    const float4 local = float4(p, 1.0);
    return {transform * local, (model * local).xyz,
            NxrUnit((normalMatrix * float4(n, 0.0)).xyz)};
}

vertex NormalColorVarying NormalColorVertex(uint index [[vertex_id]],
        device const Vertex* vertices [[buffer(0)]], constant float4x4& transform [[buffer(1)]],
        constant float4x4& model [[buffer(2)]], constant float4x4& normalMatrix [[buffer(3)]]) {
    const Vertex v = vertices[index];
    return NxrNormalColorVertex(float3(v.position), float3(v.normal), transform, model, normalMatrix);
}

vertex NormalColorVarying InstancedNormalColorVertex(uint index [[vertex_id]],
        uint instance [[instance_id]], device const Vertex* vertices [[buffer(0)]],
        constant uint4* entries [[buffer(9)]], device const float4* deltas [[buffer(10)]],
        device const float4* instances [[buffer(14)]],
        constant float4* instanceStream [[buffer(15)]]) {
    const Vertex v = vertices[index];
    const NxrRasterInstance placement = NxrLoadInstance(instances, instanceStream, instance);
    float3 p = float3(v.position), n = float3(v.normal);
    const uint2 morph = as_type<uint2>(placement.normal[3].xy);
    if (morph.y != 0) {
        float3 ignoredTangent(0.0);
        float4 ignoredColor(1.0);
        NxrApplyMorph(index, morph.y, entries + morph.x, deltas, p, n, ignoredTangent, ignoredColor);
    }
    return NxrNormalColorVertex(
        p, n, NxrInstanceClip(placement.transform, instanceStream[0].xy), placement.model, placement.normal);
}

#if __METAL_VERSION__ >= 230
struct NormalColorFragmentVarying {
    float4 position [[position]];
    interpolant<float3, interpolation::perspective> worldPosition;
    interpolant<float3, interpolation::perspective> worldNormal;
};
#else
using NormalColorFragmentVarying = NormalColorVarying;
#endif

// Share the exact derivative and facing rules with the studio viewport.
float3 NxrSolidNormal(NormalColorFragmentVarying input, bool front, bool flatNormal,
                      thread float3& worldPosition) {
    float3 normal;
#if __METAL_VERSION__ >= 230
    worldPosition = input.worldPosition.interpolate_at_center();
    const float3 worldNormal = input.worldNormal.interpolate_at_center();
    if (flatNormal) {
        // Match the forward path's samples on this primitive to keep hard edges stable.
        const float3 left = input.worldPosition.interpolate_at_offset(float2(0.0, 0.5));
        const float3 top = input.worldPosition.interpolate_at_offset(float2(0.5, 0.0));
        normal = NxrUnit(cross(worldPosition - left, top - worldPosition));
    } else
#else
    worldPosition = input.worldPosition;
    const float3 worldNormal = input.worldNormal;
#endif
    {
        normal = NxrNormal(flatNormal ? float3(0.0) : worldNormal, worldPosition, front ? 1.0 : -1.0);
    }
    return normal;
}

// Unmapped editor surfaces need just position and normal. Keep the existing four
// lights and opacity, with no coverage discard to inhibit hardware depth rejection.
fragment float4 InspectColorFragment(NormalColorFragmentVarying input [[stage_in]],
        bool front [[front_facing]], constant float4* controls [[buffer(0)]],
        constant Lighting& lighting [[buffer(1)]]) {
    float3 position;
    float3 normal = NxrSolidNormal(input, front, controls[1].w != 0.0, position);
    float3 rgb = NxrInspectColor(controls[0].rgb, position, normal, lighting.worldToView,
                                 lighting.eyeDirection.w > 0.0, controls[1].xyz);
    float alpha = controls[0].a;
    return NxrFogged(float4(rgb * alpha, alpha), lighting.raster.fog, 1.0);
}

fragment float4 NormalColorFragment(NormalColorFragmentVarying input [[stage_in]],
        bool front [[front_facing]], constant float2& controls [[buffer(0)]],
        constant Lighting& lighting [[buffer(1)]],
        constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    bool alphaToCoverage = rasterMaterial.coverage.x > 0.0;
    float clipCoverage = NxrCameraCoverage(
        input.position, lighting.raster.clipping, rasterMaterial.clipping, alphaToCoverage);
    if (clipCoverage == 0.0) {
        discard_fragment();
    }
    float3 worldPosition;
    float3 normal = NxrSolidNormal(input, front, controls.y != 0.0, worldPosition);
    float3 encoded = NxrUnit((lighting.worldToView * float4(normal, 0.0)).xyz) * 0.5 + 0.5;
    float opacity = controls.x;
    float alpha = alphaToCoverage ? opacity * clipCoverage : opacity;
    float rgbScale = alphaToCoverage && rasterMaterial.coverage.y <= 0.0 ? 1.0 : alpha;
    return float4(encoded * rgbScale, alpha);
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
